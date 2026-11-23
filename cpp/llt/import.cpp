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
// Source: cpp/llt/import.cpp
//
// Claude Code's model calls as segments.  RecordCall turns one finished call
// into segments: -proxy runs it on each call it journals, and -import on each
// journal file under a path, in time order.  A call's request repeats the whole
// conversation, so the call adds one segment, holding the messages past the
// longest prefix the repo already stores, and the reply.  The segment's parent
// is the segment that ends that prefix, which the prefix index names.  The
// root of the chain holds the call's system prompt and tools, so sessions that
// share them share a root.  Ref cc/<session> follows each main call of a
// session; a side call, which a row of lltdb.sidecall picks out, moves a ref
// of its own kind.

#include "include/algo.h"
#include "include/llt.h"

#include "include/lib_json.h"
#include "include/lib_prefix.h"

#include <errno.h>

// Return the value of the header named NAME, in any case, of the journaled
// request headers HEADERS, a json object, or an empty string.
static strptr GetHeaderJson(lib_json::FNode *headers, strptr name) {
    strptr ret;
    if (headers && headers->type == lib_json_FNode_type_object) {
        ind_beg(lib_json::node_c_child_curs, field, *headers) {
            lib_json::FNode *value = lib_json::c_child_Find(field, 0);
            if (value && algo::StrEqual(field.value, name, false)) {
                ret = value->value;
            }
        }ind_end;
    }
    return ret;
}

// Return the text of the system prompt of the normalized request REQ, its
// text blocks joined by newlines, or an empty string when it has none.
static tempstr GetSystemText(lib_json::FNode *req) {
    tempstr ret;
    lib_json::FNode *system = lib_json::node_GetArray(req, "system");
    if (system) {
        ind_beg(lib_json::node_c_child_curs, block, *system) {
            if (lib_json::strptr_Get(&block, "type") == "text") {
                ret << (ret != "" ? "\n" : "") << lib_json::strptr_Get(&block, "text");
            }
        }ind_end;
    }
    return ret;
}

// Return the row of lltdb.sidecall that the call with request headers HEADERS
// and normalized request REQ matches, the first in the table's order, or NULL
// for a main call.  A row matches when the call carries the row's header, or
// the row names none, and the row's regx match the system text and the first
// text block of the last message.
static llt::FSidecall *FindSidecall(lib_json::FNode *headers, lib_json::FNode *req) {
    llt::FSidecall *ret = NULL;
    tempstr system(GetSystemText(req));
    lib_json::FNode *list = lib_json::node_GetArray(req, "messages");
    lib_json::FNode *last = list && list->c_child_n > 0 ? lib_json::c_child_Find(*list, list->c_child_n - 1) : NULL;
    strptr user = llt::GetFirstText(last ? lib_json::node_GetArray(last, "content") : NULL);
    ind_beg(llt::_db_sidecall_curs, sidecall, llt::_db) {
        bool header_ok = sidecall.header == "" || GetHeaderJson(headers, sidecall.header) != "";
        if (!ret && header_ok && algo_lib::Regx_Match(sidecall.regx_system, system) && algo_lib::Regx_Match(sidecall.regx_user, user)) {
            ret = &sidecall;
        }
    }ind_end;
    return ret;
}

// Return the ref that the call with request headers HEADERS and normalized
// request REQ moves: cc/<session> for a main call, <sidecall>/<session> for a
// side call, with /<header value> added when the lltdb.sidecall row names a
// header, so each subagent's chain has a ref of its own.  <session> is the
// call's X-Claude-Code-Session-Id; a call without one moves no ref, and the
// return is empty.
static tempstr GetCallRef(lib_json::FNode *headers, lib_json::FNode *req) {
    tempstr ret;
    strptr session = GetHeaderJson(headers, "x-claude-code-session-id");
    llt::FSidecall *sidecall = session != "" ? FindSidecall(headers, req) : NULL;
    if (session == "") {
        ret = "";
    } else if (!sidecall) {
        ret << "cc/" << session;
    } else if (sidecall->header == "") {
        ret << sidecall->sidecall << "/" << session;
    } else {
        ret << sidecall->sidecall << "/" << session << "/" << GetHeaderJson(headers, sidecall->header);
    }
    return ret;
}

// Write the call whose request has method METHOD, uri URI, headers HEADERS (a
// json object) and parsed body REQ, and whose response has status STATUS and
// body BODY, as segments, and move the ref GetCallRef names to the new
// segment: cc/<session> for a main call, a side call's own ref otherwise, so a
// side call leaves its session's chain where it was.
// A POST to /v1/messages with status 200 and a reply that parses is written;
// any other call is counted in _db.tally.nskip and left alone.  The call's
// body, in the form NormalizeRequest gives it, makes a root of its system
// and tools; the longest prefix of its messages that the prefix index holds under that root
// names the parent; the new segment holds the messages past the prefix and the
// reply.  A file that is not written counts in nfail and is reported once,
// and costs this call's segments only.  REQ takes the form that
// NormalizeRequest gives it.  ROW receives the report row of a written call,
// with its ref, and stays empty otherwise.
void llt::RecordCall(strptr method, strptr uri, lib_json::FNode *headers, lib_json::FNode *req, u16 status, strptr body, report::llt_eval &row) {
    lib_json::FNode *list = lib_json::node_GetArray(req, "messages");
    tempstr content;
    tempstr stop_reason;
    bool handled = method == "POST" && Pathcomp(uri, "?LL") == "/v1/messages" && status == 200 && list;
    handled = handled && llt::ReadReplyMaybe(body, content, stop_reason);
    if (!handled) {
        llt::_db.tally.nskip++;
    } else {
        lib_prefix::NormalizeRequest(req);
        tempstr root_field;
        lib_prefix::AppendRootField(req, root_field);
        algo::StringAry none;
        tempstr root;
        bool ok = lib_prefix::WriteSegmentMaybe(lib_prefix_Segtype_root, "", root_field, root);
        ok = ok && lib_prefix::WritePrefixMaybe("", none, root);
        algo::StringAry message;
        algo::StringAry key;
        algo::ary_Alloc(key) = root;
        ind_beg(lib_json::node_c_child_curs, node, *list) {
            cstring &text = algo::ary_Alloc(message);
            lib_json::JsonSerialize(&node, text);
            tempstr next(lib_prefix::GetNextKey(algo::ary_qLast(key), text));
            algo::ary_Alloc(key) = next;
        }ind_end;
        tempstr parent;
        i64 nprefix = algo::ary_N(key);
        while (ok && parent == "" && nprefix > 0) {
            nprefix--;
            parent = lib_prefix::ReadPrefix(algo::ary_qFind(key, nprefix));
        }
        algo::StringAry own;
        for (i64 i = nprefix; i < algo::ary_N(message); i++) {
            algo::ary_Alloc(own) = algo::ary_qFind(message, i);
        }
        algo::ary_Alloc(own) << "{\"role\":\"assistant\",\"content\":[" << content << "]}";
        tempstr model;
        llt::GetUsageJson(body, model);
        tempstr id;
        ok = ok && parent != "";
        tempstr turn;
        lib_prefix::AppendTurnField(model, own, turn);
        ok = ok && lib_prefix::WriteSegmentMaybe(lib_prefix_Segtype_turn, parent, turn, id);
        ok = ok && lib_prefix::WritePrefixMaybe(algo::ary_qFind(key, nprefix), own, id);
        tempstr ref(GetCallRef(headers, req));
        bool ref_ok = ref == "" || lib_prefix::RefNameQ(ref);
        tempstr tip(ok && ref != "" && ref_ok ? lib_prefix::ReadRef(ref) : tempstr());
        if (ok && ref != "" && ref_ok) {
            ok = lib_prefix::WriteRefMaybe(ref, id);
        }
        if (!ok || !ref_ok) {
            tempstr comment;
            if (ref_ok) {
                comment << algo::FromErrno(errno);
            } else {
                comment << "the session id or header value makes no ref name";
            }
            llt::_db.tally.nfail++;
            prerr("llt.record_fail" << Keyval("ref", ref) << Keyval("segment", id) << Keyval("comment", comment));
        } else {
            llt::_db.tally.ncall++;
            llt::FillEvalRow(id, parent, stop_reason, body, row);
            row.ref = ref;
            llt::_db.tally.nfork += tip != "" && tip != parent && tip != id;
            verblog("llt.record" << Keyval("segment", id) << Keyval("parent", parent) << Keyval("ref", ref)
                    << Keyval("nmessage", algo::ary_N(own)));
        }
    }
}

// Add to bh_import the journal files under PATH: PATH itself when it is a
// file, and otherwise each json file in it and in each folder in it, so PATH
// is a journal file, a day folder or the journal folder.
static void AddImport(strptr path) {
    algo::StringAry found;
    if (!algo::DirectoryQ(path)) {
        algo::ary_Alloc(found) = path;
    } else {
        tempstr pattern;
        pattern << path << "/*";
        ind_beg(algo::Dir_curs, entry, pattern) {
            if (entry.is_dir) {
                tempstr day_pattern;
                day_pattern << entry.pathname << "/*.json";
                ind_beg(algo::Dir_curs, file, day_pattern) {
                    algo::ary_Alloc(found) = file.pathname;
                }ind_end;
            } else if (algo::EndsWithQ(entry.pathname, ".json")) {
                algo::ary_Alloc(found) = entry.pathname;
            }
        }ind_end;
    }
    ind_beg(algo::StringAry_ary_curs, file, found) {
        llt::FImport &import = llt::import_Alloc();
        import.path = file;
        llt::bh_import_Insert(import);
    }ind_end;
}

// Carry out -import: read each journal file under the path it names, in path
// order, which is the order the calls were sent, and write each call as
// segments with RecordCall.  Print a report.llt_import row of the counts.  A
// file that does not parse is counted as passed over.
void llt::Import() {
    AddImport(llt::_db.cmdline.import);
    while (llt::FImport *import = llt::bh_import_RemoveFirst()) {
        lib_json::FParser parser;
        lib_json::JsonParse(parser, algo::FileToString(import->path, algo::FileFlags()));
        lib_json::JsonParse(parser, "");
        lib_json::FNode *root = parser.root_node;
        u16 status = 0;
        u16_ReadStrptrMaybe(status, lib_json::strptr_Get(root, "status"));
        report::llt_eval row;
        llt::RecordCall(lib_json::strptr_Get(root, "request.method"), lib_json::strptr_Get(root, "request.uri"),
                        lib_json::node_Find(root, "request.headers"), lib_json::node_Find(root, "request.body"), status,
                        lib_json::strptr_Get(root, "response.body"), row);
    }
    prlog(llt::_db.tally);
}
