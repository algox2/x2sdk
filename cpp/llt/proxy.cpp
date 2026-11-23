// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: llt (exe) -- Large language tool
// Exceptions: yes
// Source: cpp/llt/proxy.cpp
//
// Journaling every api call Claude Code makes.
// Claude Code sends each api call to the server that ANTHROPIC_BASE_URL names,
// and -install points that variable at the loopback port llt -proxy
// listens on.  The proxy sends each call it receives on to the real server.
// The response goes back to the client as it arrives, so a streamed answer
// reaches it with no added delay.  When the response ends, llt writes one
// json file holding the request, the response, the times, the usage, and what
// the call cost.
// A call is an llt.FCall.  It is created when a connection has read a
// whole request, it rides lib_curl's zd_call_data while its response grows,
// and it is deleted once the done hook has written its journal file.  A
// connection answers one call at a time; the next request on it waits in its
// input buffer until the call ends.
// llt -replay serves the same connections from a journal file instead of
// the server, which is how a test drives -proxy without the network.

#include "include/algo.h"
#include "include/llt.h"
#include "include/lib_curl.h"
#include "include/lib_http.h"
#include "include/lib_json.h"
#include "include/lib_prefix.h"
#include "include/lib_netio.h"

#include <errno.h>
#include <fcntl.h>
#include "include/lib_crypto.h"
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

// Whether a header named NAME carries a credential, and so must stay out of
// the journal.  A request carries its key and its cookies; a response may set
// a session cookie.
static bool CredentialQ(strptr name) {
    return algo::StrEqual(name, "authorization", false)
        || algo::StrEqual(name, "proxy-authorization", false)
        || algo::StrEqual(name, "x-api-key", false)
        || algo::StrEqual(name, "cookie", false)
        || algo::StrEqual(name, "set-cookie", false);
}

// Whether a header named NAME describes one hop of the connection rather than
// the message, and so must not be forwarded.  The proxy frames each message
// itself: curl writes the request's length and encoding upstream, and the
// response goes back to the client chunked.  Accept-Encoding is dropped too,
// so the server answers uncompressed and the journal holds readable text.
static bool HopHeaderQ(strptr name) {
    return algo::StrEqual(name, "host", false)
        || algo::StrEqual(name, "connection", false)
        || algo::StrEqual(name, "keep-alive", false)
        || algo::StrEqual(name, "content-length", false)
        || algo::StrEqual(name, "transfer-encoding", false)
        || algo::StrEqual(name, "content-encoding", false)
        || algo::StrEqual(name, "accept-encoding", false)
        || algo::StrEqual(name, "expect", false);
}

// Return the header lines of HEAD, each `name: value` and ending in CRLF,
// that a proxy forwards: every line of HEAD but the hop headers.  HEAD holds
// one header per line, with CRLF or LF line ends.
static tempstr GetForwardHead(strptr head) {
    tempstr ret;
    ind_beg(algo::Line_curs, line, head) {
        strptr text = algo::TrimmedRight(line);
        strptr name = algo::Trimmed(Pathcomp(text, ":LL"));
        if (ch_N(name) > 0 && FindChar(text, ':') > 0 && !HopHeaderQ(name)) {
            ret << text << "\r\n";
        }
    }ind_end;
    return ret;
}

// Return the response headers CURL received, as GetForwardHead returns them.
// A response can carry more than one head -- an interim 100 Continue before
// the real one -- and only the head after the last status line describes the
// body.
static tempstr GetCurlHead(lib_curl::FCall &curl) {
    tempstr head;
    ind_beg(lib_curl::FResponse_headers_curs, header, curl.resp) {
        if (algo::StartsWithQ(header, "HTTP/")) {
            head = "";
        } else {
            head << header << "\n";
        }
    }ind_end;
    return GetForwardHead(head);
}

// Write as much of CONN's pending output as the socket takes now, and keep the
// rest for the next writable edge.  A write that fails for any reason but a
// full buffer means the client is gone, and marks CONN at end of file.
static void Flush(llt::FConn &conn) {
    bool more = ch_N(conn.out) > 0;
    while (more) {
        ssize_t nwrite = send(conn.iohook.fildes.value, conn.out.ch_elems, ch_N(conn.out), MSG_NOSIGNAL);
        if (nwrite > 0) {
            tempstr rest(algo::RestFrom(strptr(conn.out), int(nwrite)));
            conn.out = rest;
            more = ch_N(conn.out) > 0;
        } else {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                conn.eof = true;
                conn.out = "";
            }
            more = false;
        }
    }
}

// Send CALL's response to its client, as far as it has arrived: the status line
// CODE and the header lines HEAD once, then the bytes of BODY not yet sent, as
// one chunk.  COMPLETE ends the response.  A call whose client has left sends
// nothing, and its journal file is still written.
static void Forward(llt::FCall &call, u16 code, strptr head, strptr body, bool complete) {
    llt::FConn *conn = call.p_conn;
    if (conn) {
        if (!call.head_sent) {
            conn->out << "HTTP/1.1 " << code << " " << (code < 400 ? "OK" : "Error") << "\r\n";
            conn->out << head;
            conn->out << "Transfer-Encoding: chunked\r\n\r\n";
            call.head_sent = true;
        }
        if (u64(ch_N(body)) > call.nsent) {
            strptr chunk = RestFrom(body, call.nsent);
            u64_PrintHex(ch_N(chunk), conn->out, 0, false, false);
            conn->out << "\r\n" << chunk << "\r\n";
            call.nsent = ch_N(body);
        }
        if (complete) {
            conn->out << "0\r\n\r\n";
        }
        Flush(*conn);
    }
}

// Append to OUT the header lines of HEAD as one json object, `name` to
// `value`, leaving out every credential.
static void PrintHeadJson(strptr head, cstring &out) {
    out << "{";
    bool first = true;
    ind_beg(algo::Line_curs, line, head) {
        strptr text = algo::TrimmedRight(line);
        strptr name = algo::Trimmed(Pathcomp(text, ":LL"));
        if (ch_N(name) > 0 && !CredentialQ(name)) {
            out << (first ? "" : ",");
            lib_json::JsonSerializeString(name, out);
            out << ":";
            lib_json::JsonSerializeString(algo::Trimmed(Pathcomp(text, ":LR")), out);
            first = false;
        }
    }ind_end;
    out << "}";
}

// Append to OUT the value of the json field NAME of OBJECT, as json text.
static void PrintNodeJson(lib_json::FNode *object, strptr name, cstring &out) {
    lib_json::FNode *value = lib_json::node_Find(object, name);
    if (value) {
        lib_json::JsonSerialize(value, out);
    } else {
        out << "null";
    }
}

// Return the usage of a response with body BODY, as json text, and set MODEL
// to the model that served it.  A streamed response states its usage in two
// events: message_start carries the input side, and message_delta carries the
// final count of every field it names.  So a field message_delta names takes
// its value from there, and every other field keeps message_start's.  An
// unstreamed response is one json object with the usage in it.
tempstr llt::GetUsageJson(strptr body, cstring &model) {
    tempstr ret;
    strptr start_text;
    strptr delta_text;
    ind_beg(algo::Line_curs, line, body) {
        strptr data = algo::StartsWithQ(line, "data:") ? algo::Trimmed(RestFrom(line, 5)) : strptr();
        if (algo::FindStr(data, "\"message_start\"") >= 0) {
            start_text = data;
        } else if (algo::FindStr(data, "\"message_delta\"") >= 0) {
            delta_text = data;
        }
    }ind_end;
    bool stream = ch_N(start_text) > 0;
    lib_json::FParser start;
    lib_json::JsonParse(start, stream ? start_text : body);
    lib_json::JsonParse(start, "");
    lib_json::FParser delta;
    lib_json::JsonParse(delta, delta_text);
    lib_json::JsonParse(delta, "");
    lib_json::FNode *start_usage = start.root_node ? lib_json::node_Find(start.root_node, stream ? strptr("message.usage") : strptr("usage")) : NULL;
    lib_json::FNode *delta_usage = delta.root_node ? lib_json::node_Find(delta.root_node, "usage") : NULL;
    model = start.root_node ? lib_json::strptr_Get(start.root_node, stream ? strptr("message.model") : strptr("model")) : strptr();
    ret << "{";
    bool first = true;
    if (start_usage) {
        ind_beg(lib_json::node_c_child_curs, field, *start_usage) {
            bool replaced = delta_usage && lib_json::node_Find(delta_usage, field.value);
            ret << (first ? "" : ",");
            lib_json::JsonSerializeString(field.value, ret);
            ret << ":";
            PrintNodeJson(replaced ? delta_usage : start_usage, field.value, ret);
            first = false;
        }ind_end;
    }
    if (delta_usage) {
        ind_beg(lib_json::node_c_child_curs, field, *delta_usage) {
            if (!start_usage || !lib_json::node_Find(start_usage, field.value)) {
                ret << (first ? "" : ",");
                lib_json::JsonSerializeString(field.value, ret);
                ret << ":";
                PrintNodeJson(delta_usage, field.value, ret);
                first = false;
            }
        }ind_end;
    }
    ret << "}";
    return ret;
}

// Append to OUT the moment AT as an ISO 8601 time in UTC, as a json string.
static void PrintTimeJson(algo::UnTime at, cstring &out) {
    tempstr text;
    algo::TimeStruct_Print(algo::GetGMTimeStruct(at), text, "%Y-%m-%dT%H:%M:%S.%.6XZ");
    lib_json::JsonSerializeString(text, out);
}

// Append to OUT the json field NAME with the dollar figure USD.
static void PrintUsdJson(strptr name, double usd, cstring &out) {
    out << ",";
    lib_json::JsonSerializeString(name, out);
    out << ":";
    double_PrintPrec(usd, out, 6, false, false);
}

// Return MODEL as a word that can stand in a file name: every byte other than
// a letter, a digit, a dot, a dash or an underscore becomes an underscore, and
// an empty MODEL reads "unknown".  The model comes from the response or, for an
// error response, from the request, so the client chooses it, and a slash in
// it would name a directory.
static tempstr GetFileWord(strptr model) {
    tempstr ret;
    for (int i = 0; i < elems_N(model); i++) {
        char c = model[i];
        ret << (algo_lib::IdentCharQ(c) || c == '.' || c == '-' ? c : '_');
    }
    if (ret == "") {
        ret << "unknown";
    }
    return ret;
}

// Return true when NAME is the name of a journal day folder, a UTC day
// written YYYY-MM-DD.
static bool DayFolderQ(strptr name) {
    algo::TimeStruct day;
    algo::StringIter iter(name);
    return ch_N(name) == 10 && algo::TimeStruct_Read(day, iter, "%Y-%m-%d") && iter.EofQ();
}

// Remove the journal's day folders older than opts.journal_days days before the
// UTC day of NOW, once per day: the first call on a new day prunes, and the
// rest of that day's calls return at once.  A folder whose name is no day is
// kept, and journal_days 0 keeps every day.  A folder that cannot be removed
// is reported, and the next day tries again.
static void PruneJournal(algo::UnTime now) {
    tempstr today;
    algo::TimeStruct_Print(algo::GetGMTimeStruct(now), today, "%Y-%m-%d");
    if (llt::_db.opts.journal_days > 0 && today != llt::_db.journal_day) {
        algo::UnTime oldest;
        oldest.value = now.value - i64(llt::_db.opts.journal_days) * algo::SECS_PER_DAY * algo::UNTIME_PER_SEC;
        tempstr cutoff;
        algo::TimeStruct_Print(algo::GetGMTimeStruct(oldest), cutoff, "%Y-%m-%d");
        algo::StringAry old;
        tempstr pattern;
        pattern << llt::_db.journal_dir << "/*";
        ind_beg(algo::Dir_curs, entry, pattern) {
            strptr name = algo::GetFileName(entry.pathname);
            if (entry.is_dir && DayFolderQ(name) && name < strptr(cutoff)) {
                algo::ary_Alloc(old) = entry.pathname;
            }
        }ind_end;
        ind_beg(algo::StringAry_ary_curs, path, old) {
            if (algo::RemDirRecurse(path, true)) {
                verblog("llt.prune" << Keyval("path", path));
            } else {
                prerr("llt.prune_fail" << Keyval("path", path) << Keyval("comment", algo::FromErrno(errno)));
            }
        }ind_end;
    }
    llt::_db.journal_day = today;
}

// Write CALL's journal file, given the response's status CODE, its header
// lines HEAD, its body BODY and the transport's error ERR.  The file is one
// json object:
// - send_time, end_time, model, status, and error, which is empty unless the
//   exchange with the server failed, as it may after the response began;
// - usage, merged from the response as GetUsageJson describes;
// - charge, what llt prices the call at, and priced;
// - cache, the TTL the request asked for, when the entry expires, and what the
//   next call pays for this prompt before and after that;
// - request: method, uri, headers without credentials, and the body as sent;
// - response: headers, and the body as the server sent it, as a string.
// The file goes under the journal directory, in a folder per UTC day, named
// for the moment the request arrived and the model.  A file that cannot be
// written is reported and costs that call's record alone, since the proxy
// keeps serving every other call.
static void WriteJournal(llt::FCall &call, u16 code, strptr err, strptr head, strptr body) {
    tempstr model;
    tempstr usage_text = llt::GetUsageJson(body, model);
    if (model == "") {
        model = call.model;
    }
    lib_json::FParser usage_parser;
    lib_json::JsonParse(usage_parser, usage_text);
    lib_json::JsonParse(usage_parser, "");
    llt::FModel &model_row = llt::GetModel(model);
    llt::Charge charge = llt::GetCharge(usage_parser.root_node, model_row);
    bool ttl_1h = algo::FindStr(call.req_body, "\"ttl\":\"1h\"") >= 0;
    algo::UnTime expire = call.end_time + algo::UnDiff(algo::UNTIME_PER_SEC * (ttl_1h ? 3600 : 300));
    cstring out;
    out << "{\"send_time\":";
    PrintTimeJson(call.send_time, out);
    out << ",\"end_time\":";
    PrintTimeJson(call.end_time, out);
    out << ",\"model\":";
    lib_json::JsonSerializeString(model, out);
    out << ",\"status\":" << code;
    out << ",\"error\":";
    lib_json::JsonSerializeString(err, out);
    out << ",\"usage\":" << usage_text;
    out << ",\"charge\":{\"priced\":" << (charge.priced ? "true" : "false");
    PrintUsdJson("usd", charge.usd_input + charge.usd_output + charge.usd_cache_read + charge.usd_cache_write + charge.usd_tool, out);
    PrintUsdJson("usd_input", charge.usd_input, out);
    PrintUsdJson("usd_output", charge.usd_output, out);
    PrintUsdJson("usd_cache_read", charge.usd_cache_read, out);
    PrintUsdJson("usd_cache_write", charge.usd_cache_write, out);
    PrintUsdJson("usd_tool", charge.usd_tool, out);
    out << "},\"cache\":{\"ttl\":" << (ttl_1h ? "\"1h\"" : "\"5m\"") << ",\"expire_time\":";
    PrintTimeJson(expire, out);
    PrintUsdJson("usd_next_read", charge.usd_next_read, out);
    PrintUsdJson("usd_next_write_5m", charge.usd_next_write_5m, out);
    PrintUsdJson("usd_next_write_1h", charge.usd_next_write_1h, out);
    out << "},\"request\":{\"method\":";
    lib_json::JsonSerializeString(call.method, out);
    out << ",\"uri\":";
    lib_json::JsonSerializeString(call.uri, out);
    out << ",\"headers\":";
    PrintHeadJson(call.req_head, out);
    out << ",\"body\":";
    if (call.req_json) {
        out << call.req_body;
    } else {
        lib_json::JsonSerializeString(call.req_body, out);
    }
    out << "},\"response\":{\"headers\":";
    PrintHeadJson(head, out);
    out << ",\"body\":";
    lib_json::JsonSerializeString(body, out);
    out << "}}\n";
    tempstr day;
    algo::TimeStruct_Print(algo::GetGMTimeStruct(call.send_time), day, "%Y-%m-%d");
    tempstr dir = algo::DirFileJoin(llt::_db.journal_dir, day);
    PruneJournal(call.send_time);
    algo::CreateDirRecurse(dir, false, 0700);
    tempstr name;
    algo::TimeStruct_Print(algo::GetGMTimeStruct(call.send_time), name, "%H%M%S.%.6X");
    name << "-" << GetFileWord(model) << ".json";
    tempstr path = algo::DirFileJoin(dir, name);
    if (algo::SafeStringToFile(out, path, 0600, false)) {
        verblog("llt.journal" << Keyval("path", path) << Keyval("usd", charge.usd_input + charge.usd_output + charge.usd_cache_read + charge.usd_cache_write + charge.usd_tool));
    } else {
        algo::PrerrFileFail("llt.journal_fail", path, "this call is not journaled");
    }
}

// Close CONN and delete it, which closes its socket.  A call it was waiting for keeps going: the
// response is still read to its end and journaled, and goes nowhere.
static void CloseConn(llt::FConn &conn) {
    if (conn.call) {
        conn.call->p_conn = NULL;
    }
    llt::conn_Delete(conn);
}

// Close CONN once nothing is left for it to do: the client closed its end, no
// call is in flight, and the output went out.
static void CloseConnMaybe(llt::FConn &conn) {
    if (conn.eof && !conn.call && ch_N(conn.out) == 0) {
        CloseConn(conn);
    }
}

// Finish CALL once its response has ended: free the upstream exchange, and
// put its connection back on cd_conn_io, whose step reads the next request
// already waiting there.
static void FinishCall(llt::FCall &call) {
    llt::FConn *conn = call.p_conn;
    if (conn) {
        conn->call = NULL;
        llt::cd_conn_io_Insert(*conn);
    }
    if (call.curl) {
        lib_curl::call_Delete(*call.curl);
    }
    llt::call_Delete(call);
}

// Return the value of the header NAME in HEAD, or an empty string.
static strptr GetHeader(strptr head, strptr name) {
    strptr ret;
    ind_beg(algo::Line_curs, line, head) {
        if (algo::StrEqual(algo::Trimmed(Pathcomp(line, ":LL")), name, false)) {
            ret = algo::Trimmed(Pathcomp(line, ":LR"));
        }
    }ind_end;
    return ret;
}

// Return the body members of the request REQ that a fork of its session
// copies, as json members joined by commas: the model, and the thinking,
// output_config and context_management settings that REQ has.  The settings
// are part of the cached prompt, so a fork without them misses the session's
// cache.
static tempstr GetForkFields(lib_json::FNode *req) {
    tempstr ret;
    if (req && req->type == lib_json_FNode_type_object) {
        ind_beg(lib_json::node_c_child_curs, field, *req) {
            strptr name = field.value;
            if (name == "model" || name == "thinking" || name == "output_config" || name == "context_management") {
                ret << (ch_N(ret) > 0 ? "," : "");
                lib_json::JsonSerialize(&field, ret);
            }
        }ind_end;
    }
    return ret;
}

// Return the header lines of HEAD without X-Claude-Code-Session-Id, so a
// call sent with them moves no ref of the session they came from.
static tempstr GetForkHead(strptr head) {
    tempstr ret;
    ind_beg(algo::Line_curs, line, head) {
        if (!algo::StrEqual(algo::Trimmed(Pathcomp(line, ":LL")), "x-claude-code-session-id", false)) {
            ret << algo::TrimmedRight(line) << "\r\n";
        }
    }ind_end;
    return ret;
}

// Set FDb.secret to the repo's secret, the text a client shows -proxy to fetch
// a session's key, and return whether the repo holds one.  CREATE first
// writes a secret when the repo holds none: 32 random bytes in hex, in a file
// only the user can read.  An empty secret file, as a failed write leaves,
// counts as none, and CREATE replaces it.  A secret file that another user
// owns, or that a group or other users may read or write, ends the run, since
// whoever reads the secret can fetch a session's key.
bool llt::LoadSecretMaybe(bool create) {
    tempstr path(algo::DirFileJoin(lib_prefix::_db.repo_dir, "secret"));
    bool empty = algo::FileQ(path) && algo::Trimmed(algo::FileToString(path, algo::FileFlags())) == "";
    if (create && empty) {
        unlink(Zeroterm(path));
    }
    if (create && !algo::FileQ(path)) {
        u8 buf[32];
        int in = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
        bool ok = in >= 0 && read(in, buf, sizeof(buf)) == ssize_t(sizeof(buf));
        if (in >= 0) {
            close(in);
        }
        tempstr hex;
        for (int i = 0; i < int(sizeof(buf)); i++) {
            u64_PrintHex(buf[i], hex, 2, false, false);
        }
        int out = ok ? open(Zeroterm(path), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600) : -1;
        ok = out >= 0 && write(out, hex.ch_elems, ch_N(hex)) == ssize_t(ch_N(hex));
        if (out >= 0) {
            close(out);
        }
        vrfy(ok, tempstr() << "llt.secret: cannot write" << Keyval("path", path) << Keyval("comment", algo::FromErrno(errno)));
    }
    struct stat st;
    bool present = stat(Zeroterm(path), &st) == 0;
    vrfy(!present || (st.st_uid == getuid() && (st.st_mode & 077) == 0), tempstr() << "llt.secret: the secret file is open to other users"
         << Keyval("path", path) << Keyval("comment", "chmod 600 it, or remove it and start llt -proxy again"));
    llt::_db.secret = present ? tempstr(algo::Trimmed(algo::FileToString(path, algo::FileFlags()))) : tempstr();
    return llt::_db.secret != "";
}

// True when the secret SHOWN, which a client sent, equals the repo's secret.
// The compare (lib_crypto::SameQ) reads every byte, so the time of the answer does
// not tell a client how many leading bytes it had right.  An empty repo secret
// matches nothing.
static bool SecretEqQ(strptr shown) {
    strptr secret(llt::_db.secret);
    return (secret.n_elems > 0) & lib_crypto::SameQ(shown, secret);
}

// Keep on SESSION's row the header lines and fork fields of CALL, a main call
// of the session that succeeded, whose parsed body is REQ.  The newest call
// wins, so a key that Claude Code refreshes reaches the next fork.
static void KeepForkBase(strptr session, llt::FCall &call, lib_json::FNode *req) {
    llt::FSession &row = llt::GetSession(session);
    row.req_head = call.req_head;
    row.req_fields = GetForkFields(req);
}

// Answer on CONN a request for the key and settings of a session.  URI is
// /llt/fork/<session>, and HEAD holds the request's header lines, whose
// X-Llt-Secret must equal the repo's secret.  The answer is 200 with the
// header lines of the session's newest main call, a blank line and its fork
// fields; 403 for a wrong secret; or 404 when no main call of the session has
// passed this proxy since it started.  The connection closes after the answer.
static void AnswerFork(llt::FConn &conn, strptr head, strptr uri) {
    llt::FSession *row = llt::ind_session_Find(algo::RestFrom(uri, ch_N(strptr("/llt/fork/"))));
    bool secret_ok = SecretEqQ(GetHeader(head, "x-llt-secret"));
    tempstr status;
    tempstr body;
    if (!secret_ok) {
        status = "403 Forbidden";
        body = "llt.fork: the X-Llt-Secret header does not match the repo's secret\n";
    } else if (!row || row->req_head == "") {
        status = "404 Not Found";
        body = "llt.fork: no main call of this session passed -proxy since it started; send the session a prompt\n";
    } else {
        status = "200 OK";
        body << GetForkHead(row->req_head) << "\r\n" << row->req_fields;
    }
    conn.out << "HTTP/1.1 " << status << "\r\nContent-Type: text/plain\r\nContent-Length: " << ch_N(body)
             << "\r\nConnection: close\r\n\r\n" << body;
    conn.in = "";
    conn.eof = true;
}

// The done hook of CALL's upstream exchange CURL: write the journal file,
// write a client's call as segments, then send the rest of the response, and
// finish the call.  So a client that reads the end of a response finds the
// call's journal file and segments already written.  An exchange the transport gave up on before any response
// reached the client is answered 502, with curl's reason as the body.
// An exchange that fails after the response began must not reach the client as
// a whole response, or a cut-off answer would read as a complete one.  So the
// client gets the bytes that arrived, then its connection closes without the
// final chunk, and the client sees the transfer fail.  The journal records
// curl's reason as the error either way.
static void OnCallDone(llt::FCall &call, lib_curl::FCall &curl) {
    call.end_time = algo::CurrUnTime();
    bool failed = curl.err != "";
    bool refused = failed && !call.head_sent;
    u16 code = refused ? u16(502) : curl.resp.code;
    tempstr head = refused ? tempstr("Content-Type: text/plain\r\n") : GetCurlHead(curl);
    tempstr body(refused ? strptr(curl.err) : strptr(curl.resp.body));
    WriteJournal(call, code, curl.err, head, body);
    if (call.eval) {
        llt::FinishEval(call, code, curl.err, body);
    } else {
        lib_json::FParser request;
        lib_json::JsonParse(request, call.req_body);
        lib_json::JsonParse(request, "");
        tempstr head_json;
        PrintHeadJson(call.req_head, head_json);
        lib_json::FParser headers;
        lib_json::JsonParse(headers, head_json);
        lib_json::JsonParse(headers, "");
        report::llt_eval row;
        tempstr session(GetHeader(call.req_head, "x-claude-code-session-id"));
        llt::RecordCall(call.method, call.uri, headers.root_node, request.root_node, failed ? u16(0) : code, body, row);
        if (row.segment != "") {
            llt::AppendEvallog(row);
        }
        llt::BindSnapshot(session, row);
        if (!failed && code == 200 && llt::SessionRefQ(row.ref)) {
            KeepForkBase(session, call, request.root_node);
        }
    }
    Forward(call, code, head, body, !failed || refused);
    if (failed && !refused && call.p_conn) {
        call.p_conn->eof = true;
        call.p_conn->in = "";
    }
    FinishCall(call);
}

// Start CALL, a request a client sent or an -eval turn: read the model its
// body names; under -replay, answer it at once with the response the replay
// file holds; otherwise send it to the server of that model, with no limit on
// how long the response may take, and return.  The response then arrives
// through zd_call_data_Step and ends in OnCallDone.
// The server is the url of the model's lltdb.model row, or of an alias's
// model.  A call that names no model, or one with no row or no url, goes to
// the server of -model.  The first call that names a model with no row prints one llt.model
// line and adds an unpriced row for it, so a later call goes there silently.
void llt::StartCall(llt::FCall &call) {
    call.send_time = algo::CurrUnTime();
    lib_json::FParser parser;
    lib_json::JsonParse(parser, call.req_body);
    lib_json::JsonParse(parser, "");
    call.req_json = parser.root_node != NULL;
    call.model = parser.root_node ? lib_json::strptr_Get(parser.root_node, "model") : strptr();
    if (llt::_db.cmdline.replay != "") {
        llt::Answer &answer = llt::_db.replay;
        Forward(call, answer.code, answer.head, answer.body, true);
        FinishCall(call);
    } else {
        llt::FModel *model = llt::FindModel(call.model);
        llt::FModel *dflt = llt::FindModel(llt::_db.cmdline.model);
        strptr server = model && model->url != "" ? strptr(model->url) : strptr(dflt->url);
        if (!model && call.model != "") {
            prlog("llt.model" << Keyval("model", call.model) << Keyval("url", server)
                  << Keyval("comment", "no lltdb.model row names this model; it goes to the server of -model"));
            (void)llt::GetModel(call.model);
        }
        lib_curl::FCall &curl = lib_curl::call_Alloc();
        curl.req.method = call.method;
        curl.req.url << server << call.uri;
        ind_beg(algo::Line_curs, line, call.req_head) {
            if (ch_N(line) > 0) {
                lib_curl::headers_Alloc(curl.req) = algo::TrimmedRight(line);
            }
        }ind_end;
        curl.req.body = call.req_body;
        curl.req.connect_timeout_sec = 10;
        curl.req.total_timeout_sec = 0;
        lib_curl::done_Set2(curl, call, OnCallDone);
        call.curl = &curl;
        lib_curl::CurlBegin(curl);
    }
}

// Turn the first request waiting in CONN's input into a call and start it,
// when no call is in flight on CONN and the request has arrived whole.  A
// request is a head, which ends at its blank line, and a body of the length
// its Content-Length states.  A request the proxy cannot forward is answered
// with an error status on its own connection, which then closes, and the proxy
// goes on serving every other connection: 400 for a head that does not parse
// or a body sent chunked, 405 for a method lib_curl does not send, 413 for a
// body over 1 GiB, and 431 for a head over 64 KiB, whole or still arriving.
static void ProcessIn(llt::FConn &conn) {
    i32 scan(0);
    i32 headlen = conn.call ? 0 : lib_http::GetMsgLen(conn.in, scan);
    strptr head = algo::FirstN(strptr(conn.in), headlen);
    strptr rest = head;
    strptr reqline;
    bool ok = headlen > 0 && lib_http::DecodeLine(rest, reqline);
    u64 bodylen = 0;
    strptr content_length = GetHeader(rest, "content-length");
    ok = ok && (content_length == "" || u64_ReadStrptrMaybe(bodylen, content_length));
    ok = ok && GetHeader(rest, "transfer-encoding") == "";
    strptr method = Pathcomp(reqline, " LL");
    strptr refusal;
    bool head_long = !conn.call && (headlen > 0 ? headlen : ch_N(conn.in)) > (1 << 16);
    if (head_long) {
        refusal = "431 Request Header Fields Too Large";
    } else if (headlen <= 0) {
        // the head has not arrived whole
    } else if (!ok) {
        refusal = "400 Bad Request";
    } else if (!lib_curl::KnownMethodQ(method)) {
        refusal = "405 Method Not Allowed";
    } else if (bodylen > (u64(1) << 30)) {
        refusal = "413 Content Too Large";
    }
    strptr uri = Pathcomp(reqline, " LR LL");
    bool whole = headlen > 0 && u64(ch_N(conn.in)) >= u64(headlen) + bodylen;
    if (refusal != "") {
        conn.out << "HTTP/1.1 " << refusal << "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        conn.in = "";
        conn.eof = true;
    } else if (whole && method == "GET" && algo::StartsWithQ(uri, "/llt/fork/")) {
        AnswerFork(conn, rest, uri);
    } else if (whole) {
        llt::FCall &call = llt::call_Alloc();
        call.method = method;
        call.uri = uri;
        call.req_head = GetForwardHead(rest);
        call.req_body = algo::FirstN(algo::RestFrom(strptr(conn.in), headlen), int(bodylen));
        call.p_conn = &conn;
        conn.call = &call;
        tempstr remain(algo::RestFrom(strptr(conn.in), int(headlen + bodylen)));
        conn.in = remain;
        llt::StartCall(call);
    }
}

// Read what CONN's socket holds, start the request that completes, and write
// what the answer has ready.  The socket is edge-triggered, so the read goes
// on until the kernel has nothing more; a read of zero bytes is the client
// closing its end.
void llt::cd_conn_io_Step() {
    llt::FConn &conn = *llt::cd_conn_io_RemoveFirst();
    char buf[65536];
    bool more = !conn.eof;
    while (more) {
        ssize_t nread = read(conn.iohook.fildes.value, buf, sizeof(buf));
        if (nread > 0) {
            conn.in << strptr(buf, nread);
        } else {
            conn.eof = conn.eof || nread == 0 || (errno != EAGAIN && errno != EWOULDBLOCK);
            more = false;
        }
    }
    ProcessIn(conn);
    Flush(conn);
    CloseConnMaybe(conn);
}

// Send on the bytes that have arrived for each call on zd_call_data, and print
// the reply text an -eval turn has received.
void llt::zd_call_data_Step() {
    while (lib_curl::FCall *curl = lib_curl::zd_call_data_RemoveFirst()) {
        llt::FCall &call = *(llt::FCall*)curl->done_ctx;
        Forward(call, curl->resp.code, GetCurlHead(*curl), curl->resp.body, false);
        if (call.eval) {
            llt::PrintReply(call, curl->resp.body, false);
        }
    }
}

// Accept every connection waiting on the listening socket.  Each one is put
// in non-blocking mode and watched for both directions; an event on it puts
// it on cd_conn_io.
static void AcceptConn() {
    bool more = true;
    while (more) {
        ietf::Ipport peer;
        algo::Fildes fd = lib_netio::Accept(llt::_db.listen.fildes, peer);
        more = ValidQ(fd);
        if (more) {
            algo::SetBlockingMode(fd, false);
            (void)fcntl(fd.value, F_SETFD, FD_CLOEXEC);
            llt::FConn &conn = llt::conn_Alloc();
            conn.iohook.fildes = fd;
            callback_Set1(conn.iohook, conn, llt::cd_conn_io_Insert);
            algo::IOEvtFlags flags;
            read_Set(flags, true);
            write_Set(flags, true);
            algo_lib::IohookAdd(conn.iohook, flags);
        }
    }
}

// Listen on 127.0.0.1 at PORT, or at a port the system picks when PORT is 0,
// and return the port.
static u16 Listen(u16 port) {
    algo::Fildes fd = lib_netio::CreateTcpSocket();
    vrfy(ValidQ(fd), "llt.listen: no socket");
    lib_netio::SetReuseAddress(fd);
    ietf::Ipv4 loopback;
    ietf::Ipv4_ReadStrptrMaybe(loopback, "127.0.0.1");
    vrfy(lib_netio::Bind(fd, ietf::Ipport(loopback, port)), tempstr() << "llt.listen: cannot bind" << Keyval("port", port));
    vrfy(lib_netio::Listen(fd, 64), "llt.listen: cannot listen");
    algo::SetBlockingMode(fd, false);
    (void)fcntl(fd.value, F_SETFD, FD_CLOEXEC);
    ietf::Ipport local;
    lib_netio::GetIpportLocal(fd, local);
    llt::_db.listen.fildes = fd;
    callback_Set0(llt::_db.listen, AcceptConn);
    algo::IOEvtFlags flags;
    read_Set(flags, true);
    algo_lib::IohookAdd(llt::_db.listen, flags);
    return local.port;
}

// Read the response -replay serves from the journal file at PATH: its status,
// the headers a proxy forwards, and the body.
static void LoadReplay(strptr path) {
    lib_json::FParser parser;
    lib_json::JsonParse(parser, algo::FileToString(path, algo::FileFlags()));
    lib_json::JsonParse(parser, "");
    vrfy(parser.root_node, tempstr() << "llt.replay: cannot parse" << Keyval("path", path));
    llt::Answer &answer = llt::_db.replay;
    u16_ReadStrptrMaybe(answer.code, lib_json::strptr_Get(parser.root_node, "status"));
    lib_json::FNode *headers = lib_json::node_Find(parser.root_node, "response.headers");
    tempstr head;
    if (headers) {
        ind_beg(lib_json::node_c_child_curs, field, *headers) {
            lib_json::FNode *value = lib_json::c_child_Find(field, 0);
            head << field.value << ": " << (value ? strptr(value->value) : strptr()) << "\n";
        }ind_end;
    }
    answer.head = GetForwardHead(head);
    answer.body = lib_json::strptr_Get(parser.root_node, "response.body");
}

// Carry out -proxy or -replay: listen on -port, load the recorded response for
// -replay, and serve until killed.  The journal directory is created private to
// the user, since every file in it holds a whole conversation, and its day
// folders older than the repo's journal_days option are removed.
void llt::Serve() {
    if (_db.cmdline.replay != "") {
        LoadReplay(_db.cmdline.replay);
    }
    if (_db.cmdline.replay == "") {
        algo::CreateDirRecurse(_db.journal_dir, true, 0700);
        PruneJournal(algo::CurrUnTime());
    }
    if (_db.cmdline.replay == "") {
        (void)llt::LoadSecretMaybe(true);
    }
    u16 port = Listen(u16(_db.cmdline.port));
    verblog("llt.listen" << Keyval("port", port) << Keyval("journal", _db.journal_dir));
    llt::MainLoop();
}

// Return the offset of the one occurrence of TOKEN in TEXT, or -1 when TOKEN
// occurs nowhere or more than once.
static int FindOnce(strptr text, strptr token) {
    int at = algo::FindStr(text, token);
    int again = at < 0 ? -1 : algo::FindStr(algo::RestFrom(text, at + 1), token);
    return again < 0 ? at : -1;
}

// Return the offset in TEXT of the first byte at or after AT that is not
// json whitespace, or a colon when COLON is set.
static int SkipSpace(strptr text, int at, bool colon) {
    int i = at;
    while (i < elems_N(text) && (algo_lib::WhiteCharQ(text[i]) || (colon && text[i] == ':'))) {
        i++;
    }
    return i;
}

// Return the offset just past the json string whose opening quote is at AT in
// TEXT.  A backslash takes the byte after it along, so an escaped quote stays
// inside the string.
static int SkipJsonString(strptr text, int at) {
    int i = at + 1;
    while (i < elems_N(text) && text[i] != '"') {
        i += text[i] == '\\' ? 2 : 1;
    }
    return i + 1;
}

// Return TEXT with the N bytes at AT replaced by WITH.
static tempstr SpliceText(strptr text, int at, int n, strptr with) {
    tempstr out;
    out << algo::FirstN(text, at) << with << algo::RestFrom(text, at + n);
    return out;
}

// Parse TEXT as json into PARSER, and return the root node, or NULL when the
// text is not one complete json value.
static lib_json::FNode *ParseWhole(lib_json::FParser &parser, strptr text) {
    lib_json::JsonParse(parser, text);
    lib_json::JsonParse(parser, "");
    return lib_json::JsonParseOkQ(parser) ? parser.root_node : NULL;
}

// Return PATH as a full path: PATH itself when it starts with a slash, and
// otherwise PATH under the current directory.  A link on the way stays a link,
// so a path through bin/ names the build that bin/ names later.
static tempstr GetAbsPath(strptr path) {
    tempstr ret(algo::AbsolutePathQ(path) ? tempstr(path) : algo::DirFileJoin(algo::GetCurDir(), path));
    return ret;
}

// Return the full path of this llt, as the command line named it: bin/llt
// stays bin/llt, so a hook that runs it runs each later build.  A name with no
// slash, found on PATH, gives the path of the running file.
static tempstr GetLltPath() {
    strptr name(algo_lib::_db.argc > 0 ? strptr(algo_lib::_db.argv[0]) : strptr());
    tempstr ret(algo::FindChar(name, '/') == -1 ? algo::GetExePath() : GetAbsPath(name));
    return ret;
}

// Return the full path of the repo that -repo names, for a command that runs
// from any directory: the default .llt resolves to the directory its link
// names, or to ~/llt, which it links to on first use, when it is missing.
static tempstr GetRepoPath() {
    strptr repo(llt::_db.cmdline.repo);
    tempstr ret;
    if (repo == ".llt" && !algo::DirectoryQ(repo)) {
        ret << getenv(algo_lib::dev_envvar_HOME) << "/llt";
    } else if (algo::DirectoryQ(repo)) {
        ret = algo::GetFullPath(repo);
    } else {
        ret = GetAbsPath(repo);
    }
    return ret;
}

// Return the offset in TEXT, one json object, of the key KEY, a quoted json
// string, where it is a key of the outer object, or -1 when the outer object
// has no such key.  The walk counts the nesting of objects and arrays and
// passes over strings, so a key of the same name deeper inside is passed over.
static int FindTopKey(strptr text, strptr key) {
    int depth = 0;
    int ret = -1;
    int i = 0;
    while (i < elems_N(text) && ret == -1) {
        char c = text[i];
        if (c == '"') {
            int end = SkipJsonString(text, i);
            bool match = depth == 1 && algo::FirstN(algo::RestFrom(text, i), elems_N(key)) == key;
            match = match && end == i + elems_N(key) && SkipSpace(text, end, false) < elems_N(text) && text[SkipSpace(text, end, false)] == ':';
            if (match) {
                ret = i;
            }
            i = end;
        } else {
            depth += (c == '{' || c == '[') ? 1 : (c == '}' || c == ']') ? -1 : 0;
            i++;
        }
    }
    return ret;
}

// Return the command of the hook in hooks.UserPromptSubmit of the parsed
// settings ROOT that runs llt with -snapshot on a repo, or an empty string when
// no hook does.  That hook is the one -install -proxy writes, whatever llt
// path and repo it names.
static strptr GetSnapshotHook(lib_json::FNode *root) {
    lib_json::FNode *hooks = lib_json::node_Find(root, "hooks");
    lib_json::FNode *event = hooks ? lib_json::node_Find(hooks, "UserPromptSubmit") : NULL;
    strptr ret;
    if (event && event->type == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, group, *event) {
            lib_json::FNode *list = lib_json::node_GetArray(&group, "hooks");
            if (list) {
                ind_beg(lib_json::node_c_child_curs, hook, *list) {
                    strptr command = lib_json::strptr_Get(&hook, "command");
                    if (ret == "" && algo::FindStr(command, " -snapshot -repo:") >= 0) {
                        ret = command;
                    }
                }ind_end;
            }
        }ind_end;
    }
    return ret;
}

// Return TEXT, the settings file at PATH, with a hook that runs COMMAND on
// Claude Code's UserPromptSubmit event, spliced in the way the env edit is: the
// group goes first in hooks.UserPromptSubmit, which is made when missing, as
// is hooks.  A -snapshot hook that names another llt path or repo gets COMMAND
// in place of its own, so the file keeps one such hook.  Every other byte
// stays.  TEXT that has the hook already is returned as it is; an edit that
// does not parse back with the hook ends the run, leaving the file unchanged.
static tempstr AddPromptHook(strptr text, strptr path, strptr command) {
    lib_json::FParser parser;
    lib_json::FNode *root = ParseWhole(parser, text);
    vrfy(root && root->type == lib_json_FNode_type_object, tempstr() << "llt.install: not a json object, left unchanged" << Keyval("path", path));
    lib_json::FNode *hooks = lib_json::node_Find(root, "hooks");
    lib_json::FNode *event = hooks ? lib_json::node_Find(hooks, "UserPromptSubmit") : NULL;
    vrfy(!hooks || hooks->type == lib_json_FNode_type_object, tempstr() << "llt.install: hooks is not a json object" << Keyval("path", path));
    vrfy(!event || event->type == lib_json_FNode_type_array, tempstr() << "llt.install: hooks.UserPromptSubmit is not a json array" << Keyval("path", path));
    tempstr ret(text);
    strptr prior = GetSnapshotHook(root);
    tempstr value;
    lib_json::JsonSerializeString(command, value);
    if (prior != "" && prior != command) {
        tempstr prior_value;
        lib_json::JsonSerializeString(prior, prior_value);
        int at = FindOnce(text, prior_value);
        vrfy(at >= 0, tempstr() << "llt.install: the -snapshot hook is not one string in the text, left unchanged" << Keyval("path", path));
        ret = SpliceText(text, at, ch_N(prior_value), value);
    } else if (prior == "") {
        tempstr group;
        group << "{\"hooks\": [{\"type\": \"command\", \"command\": " << value << "}]}";
        strptr hooks_key("\"hooks\"");
        strptr event_key("\"UserPromptSubmit\"");
        int at = -1;
        tempstr insert;
        if (event) {
            int key = FindOnce(text, event_key);
            vrfy(key >= 0, tempstr() << "llt.install: UserPromptSubmit is not one key in the text, left unchanged" << Keyval("path", path));
            at = SkipSpace(text, key + elems_N(event_key), true) + 1;
            insert << group << (lib_json::c_child_N(*event) ? "," : "");
        } else if (hooks) {
            int key = FindTopKey(text, hooks_key);
            vrfy(key >= 0, tempstr() << "llt.install: hooks is not a key in the text, left unchanged" << Keyval("path", path));
            at = SkipSpace(text, key + elems_N(hooks_key), true) + 1;
            insert << "\n    " << event_key << ": [" << group << "]" << (lib_json::c_child_N(*hooks) ? "," : "\n  ");
        } else {
            at = SkipSpace(text, 0, false) + 1;
            insert << "\n  " << hooks_key << ": {" << event_key << ": [" << group << "]}" << (lib_json::c_child_N(*root) ? "," : "\n");
        }
        ret = SpliceText(text, at, 0, insert);
    }
    lib_json::FParser check;
    lib_json::FNode *result = ParseWhole(check, ret);
    vrfy(result && GetSnapshotHook(result) == command, tempstr() << "llt.install: cannot place the hook, left unchanged" << Keyval("path", path));
    return ret;
}

// Point Claude Code at llt -proxy: set env.ANTHROPIC_BASE_URL in
// ~/.claude/settings.json to 127.0.0.1 at -port.  Claude Code reads the file
// at the start of each session, the sessions of its daemon included, so every
// session started afterwards sends its api calls to the proxy, and fails them
// while the proxy is down.
// The first run that changes the file keeps the value from before, or an empty
// string for no value, as ANTHROPIC_BASE_URL_orig, and a later run leaves that
// copy alone.  Undoing the change is therefore an edit of those two lines,
// which every run prints.
// The run edits those two lines in the text and keeps every other byte, so the
// user's layout and the keys it does not touch survive exactly.  It refuses a
// file that is not one complete json object, and checks its edit by parsing
// the result before it writes.  A file that already names another server is
// changed too, and the run prints that server, which -proxy reaches once the
// url of each model's lltdb.model row in the repo config names it.
// The run also adds a UserPromptSubmit hook that runs this llt with -snapshot
// on the repo -repo names, by full paths, so each prompt commits its worktree;
// a -snapshot hook that names another llt or repo is rewritten to this one.
static void InstallProxy() {
    vrfy(llt::_db.cmdline.port != 0, "llt.install: -install -proxy needs a fixed -port");
    tempstr path;
    path << getenv(algo_lib::dev_envvar_HOME) << "/.claude/settings.json";
    tempstr url;
    url << "http://127.0.0.1:" << llt::_db.cmdline.port;
    cstring text("{}\n");
    if (algo::FileQ(path)) {
        text = algo::FileToString(path, algo::FileFlags());
    }
    lib_json::FParser parser;
    lib_json::FNode *root = ParseWhole(parser, text);
    vrfy(root && root->type == lib_json_FNode_type_object, tempstr() << "llt.install: not a json object, left unchanged" << Keyval("path", path) << Keyval("error", parser.err_info) << Keyval("offset", parser.err_offset));
    lib_json::FNode *env = lib_json::node_Find(root, "env");
    lib_json::FNode *base = env ? lib_json::node_Find(env, "ANTHROPIC_BASE_URL") : NULL;
    lib_json::FNode *orig = env ? lib_json::node_Find(env, "ANTHROPIC_BASE_URL_orig") : NULL;
    vrfy(!env || env->type == lib_json_FNode_type_object, tempstr() << "llt.install: env is not a json object" << Keyval("path", path));
    vrfy(!base || base->type == lib_json_FNode_type_string, tempstr() << "llt.install: env.ANTHROPIC_BASE_URL is not a string" << Keyval("path", path));
    vrfy(!orig || orig->type == lib_json_FNode_type_string, tempstr() << "llt.install: env.ANTHROPIC_BASE_URL_orig is not a string" << Keyval("path", path));
    bool change = !base || base->value != url;
    cstring prior(orig ? strptr(orig->value) : base && change ? strptr(base->value) : strptr());
    if (change) {
        tempstr value;
        lib_json::JsonSerializeString(url, value);
        tempstr keep;
        keep << "\"ANTHROPIC_BASE_URL_orig\": ";
        lib_json::JsonSerializeString(base ? strptr(base->value) : strptr(), keep);
        strptr base_key("\"ANTHROPIC_BASE_URL\"");
        strptr env_key("\"env\"");
        cstring out;
        if (base) {
            int key = FindOnce(text, base_key);
            vrfy(key >= 0, tempstr() << "llt.install: ANTHROPIC_BASE_URL is not one key in the text, left unchanged" << Keyval("path", path));
            int at = SkipSpace(text, key + elems_N(base_key), true);
            out = SpliceText(text, at, SkipJsonString(text, at) - at, value);
            if (!orig) {
                out = SpliceText(out, key, 0, tempstr() << keep << ", ");
            }
        } else {
            tempstr entry;
            entry << base_key << ": " << value;
            if (!orig) {
                entry << ", " << keep;
            }
            tempstr insert;
            int at = -1;
            if (env) {
                int key = FindOnce(text, env_key);
                vrfy(key >= 0, tempstr() << "llt.install: env is not one key in the text, left unchanged" << Keyval("path", path));
                at = SkipSpace(text, key + elems_N(env_key), true) + 1;
                insert << "\n    " << entry;
            } else {
                at = SkipSpace(text, 0, false) + 1;
                insert << "\n  " << env_key << ": {" << entry << "}";
            }
            insert << (lib_json::c_child_N(env ? *env : *root) ? "," : "\n");
            out = SpliceText(text, at, 0, insert);
        }
        lib_json::FParser check;
        lib_json::FNode *result = ParseWhole(check, out);
        bool placed = result && lib_json::strptr_Get(result, "env.ANTHROPIC_BASE_URL") == strptr(url);
        placed = placed && lib_json::node_Find(result, "env.ANTHROPIC_BASE_URL_orig") != NULL;
        vrfy(placed, tempstr() << "llt.install: cannot place the edit, left unchanged" << Keyval("path", path));
        text = out;
    }
    // Claude Code runs a hook command with /bin/sh, which reads no bash quoting
    tempstr command;
    algo::strptr_PrintSh(GetLltPath(), command);
    command << " -snapshot -repo:";
    algo::strptr_PrintSh(GetRepoPath(), command);
    tempstr hooked(AddPromptHook(text, path, command));
    bool hook_change = hooked != strptr(text);
    if (change || hook_change) {
        vrfy(algo::SafeStringToFile(hooked, path, 0600), tempstr() << "llt.install: cannot write" << Keyval("path", path) << Keyval("comment", algo::FromErrno(errno)));
    }
    if (prior != "") {
        prlog("llt.prior" << Keyval("url", prior) << Keyval("comment", "-proxy reaches this server once llt -config -e gives each model this url"));
    }
    prlog("llt.settings" << Keyval("path", path) << Keyval("url", url) << Keyval("changed", change));
    prlog("llt.hook" << Keyval("event", "UserPromptSubmit") << Keyval("command", command) << Keyval("changed", hook_change));
    prlog("llt.uninstall" << Keyval("comment", tempstr() << "in " << path << ", set env.ANTHROPIC_BASE_URL back to env.ANTHROPIC_BASE_URL_orig, or delete it when _orig is empty, delete the _orig line and the -snapshot hook"));
}

// Carry out -install: the run has linked .llt and made the repo's folders, so
// a second -install repairs a link that names no directory.  With -proxy, also
// point Claude Code at the proxy and add the -snapshot prompt hook
// (InstallProxy); the run then ends, and the proxy starts with llt -proxy.
// Print the repo and the next step.
void llt::Install() {
    if (_db.cmdline.proxy) {
        InstallProxy();
    }
    strptr next(_db.cmdline.proxy
                ? "start the proxy with llt -proxy; each Claude Code session started afterwards sends its calls to it"
                : "llt -install -proxy also points Claude Code at llt -proxy");
    prlog("llt.install" << Keyval("repo", GetRepoPath()) << Keyval("comment", next));
}
