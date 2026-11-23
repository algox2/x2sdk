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
// Source: cpp/llt/eval.cpp
//
// -eval and -i: turns of a conversation, as steps over a graph of segments
// (segment.cpp keeps the segments, the refs and the revisions).  The
// expression, llt's positional argument, names the parent of the first turn,
// and the run stores each copy the expression makes, so the turn's parent is
// a stored segment.  Two turns with one parent fork.  -ref names the ref a run
// continues and moves.
// A turn walks the context of its parent into the messages of one streamed
// request, sends it with the key credd holds under -cred, and prints the reply
// text as it arrives.  When the response ends, the turn writes the new
// segment, moves -ref to it, and prints a report.llt_eval row.  A turn that
// fails writes no segment.  -eval runs one turn; -i then reads one turn per
// line of stdin, each continuing the last, until the input ends.  -run
// (run.cpp) runs a turn for each aieval of its procedure, on one chain, and
// keeps each reply as the answer it passes on.

#include "include/algo.h"
#include "include/llt.h"

#include "include/lib_cred.h"
#include "include/lib_curl.h"
#include "include/lib_json.h"
#include "include/lib_prefix.h"
#include "include/lib_rl.h"

// Return the text of the turn -eval gives: the value itself, or the contents
// of the file a leading @ names.  A leading @@ stands for a literal @.
static tempstr GetTurnText() {
    algo::strptr eval = llt::_db.cmdline.eval;
    tempstr ret;
    if (algo::StartsWithQ(eval, "@@")) {
        ret << algo::RestFrom(eval, 1);
    } else if (algo::StartsWithQ(eval, "@")) {
        ret << algo::FileToString(algo::RestFrom(eval, 1), algo::FileFlags());
    } else {
        ret << eval;
    }
    return ret;
}

// Append to OUT, each followed by a comma, a tool_result block for every
// tool_use block of the last message of the segment PARENT, when that message
// is the assistant's.  A fork of a session that waits on a tool call answers
// the call this way, since the api refuses a user message after an
// unanswered tool_use.  The result says the call is still running.
static void AppendOpenToolResult(strptr parent, cstring &out) {
    lib_json::FParser parser;
    if (parent != "" && !lib_prefix::NilQ(parent)) {
        lib_prefix::ReadSegment(parent, parser);
    }
    lib_json::FNode *messages = parser.root_node ? lib_json::node_GetArray(parser.root_node, "messages") : NULL;
    lib_json::FNode *last = NULL;
    if (messages) {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            last = &message;
        }ind_end;
    }
    lib_json::FNode *content = last && lib_json::strptr_Get(last, "role") == "assistant" ? lib_json::node_GetArray(last, "content") : NULL;
    if (content) {
        ind_beg(lib_json::node_c_child_curs, block, *content) {
            if (lib_json::strptr_Get(&block, "type") == "tool_use") {
                out << "{\"type\":\"tool_result\",\"tool_use_id\":";
                lib_json::JsonSerializeString(lib_json::strptr_Get(&block, "id"), out);
                out << ",\"content\":\"The call is still running.\"},";
            }
        }ind_end;
    }
}

// Fetch from -proxy the header lines and fork fields of the session -fork
// names, and keep them on that session's row, so every turn signs as the
// session.  The request shows the repo's secret.  A refusal ends the run with
// the proxy's reason.
static void FetchForkBase() {
    vrfy(llt::LoadSecretMaybe(false), "llt.fork: the repo holds no secret; start llt -proxy, which writes one");
    lib_curl::FRequest req;
    lib_curl::FResponse resp;
    req.url << "http://127.0.0.1:" << llt::_db.cmdline.port << "/llt/fork/" << llt::_db.cmdline.fork;
    lib_curl::headers_Alloc(req) = tempstr() << "x-llt-secret: " << llt::_db.secret;
    req.total_timeout_sec = 10;
    bool ok = lib_curl::Curl(req, resp);
    int sep = algo::FindStr(resp.body, "\r\n\r\n");
    vrfy(ok && resp.code == 200 && sep >= 0, tempstr() << "llt.fork" << Keyval("session", llt::_db.cmdline.fork)
         << Keyval("code", resp.code) << Keyval("comment", algo::Trimmed(resp.body)));
    llt::FSession &session = llt::GetSession(llt::_db.cmdline.fork);
    session.req_head = algo::FirstN(strptr(resp.body), sep + 2);
    session.req_fields = algo::RestFrom(strptr(resp.body), sep + 4);
}

// Start a turn whose user message is TEXT and whose parent is _db.parent:
// build the request from the parent's context and the new message, and send
// it.  A chain whose root holds a system prompt or tools, as the root of a
// Claude Code session does, sends them too.  Under -fork the request carries
// the session's header lines, key included, and its model and settings;
// otherwise the key credd holds under -cred and the model -model names.  A
// parent that ends in tool calls gets each answered before TEXT.  The key
// goes to the run's state, which -run checks each answer against.  The response
// ends in FinishEval.
static void StartTurn(strptr text) {
    llt::FSession *fork = llt::_db.cmdline.fork != "" ? llt::ind_session_Find(llt::_db.cmdline.fork) : NULL;
    tempstr turn;
    turn << "{\"role\":\"user\",\"content\":[";
    AppendOpenToolResult(llt::_db.parent, turn);
    turn << "{\"type\":\"text\",\"text\":";
    lib_json::JsonSerializeString(text, turn);
    turn << "}]}";
    llt::FCall &call = llt::call_Alloc();
    call.eval = true;
    call.parent = llt::_db.parent;
    call.method = "POST";
    call.uri = "/v1/messages";
    call.req_body << "{";
    if (fork) {
        call.req_head << fork->req_head;
        call.req_body << fork->req_fields;
    } else {
        cstring key;
        cstring err;
        vrfy(lib_cred::Fetch("llt", llt::_db.cmdline.cred, key, err), tempstr() << "llt.cred"
             << Keyval("cred", llt::_db.cmdline.cred) << Keyval("comment", err));
        llt::_db.run.key = algo::Trimmed(key);
        call.req_head << "x-api-key: " << algo::Trimmed(key) << "\n";
        call.req_head << "content-type: application/json\n";
        call.req_head << "anthropic-version: 2026-10-21\n";
        call.req_body << "\"model\":";
        lib_json::JsonSerializeString(llt::_db.cmdline.model, call.req_body);
    }
    tempstr root_field;
    tempstr context;
    lib_prefix::AppendContext(call.parent, call.root, root_field, context);
    call.req_body << ",\"max_tokens\":64000,\"stream\":true,\"cache_control\":{\"type\":\"ephemeral\"}";
    call.req_body << root_field << ",\"messages\":[" << context << turn << "]}";
    llt::_db.c_eval = &call;
    llt::StartCall(call);
}

// End the run when -ref names the ref of a Claude Code session: a turn moves
// -ref, and only llt -proxy moves a session's ref.
static void CheckTurnRef() {
    vrfy(!llt::SessionRefQ(llt::_db.cmdline.ref), tempstr() << "llt.session: a turn moves no ref of a Claude Code session"
         << Keyval("ref", llt::_db.cmdline.ref) << Keyval("comment", "name the session with -fork:<session> and a ref of your own with -ref"));
}

// The iohook of stdin under -i: arm the read step.
static void OnStdin(void*, algo_lib::FIohook&) {
    llt::_db.read_step = true;
}

// Begin the turns this run evaluates: the first turn's parent is the segment
// the expression names, stored with each copy the expression makes.  With no
// expression it is the segment that the session's ref cc/<session> holds
// under -fork, and a missing ref ends the run; else the segment ref -ref
// holds when it exists, or else the segment HEAD holds when it exists, or
// else none.  An expression or a ref
// that names nil gives the first turn no parent, so it starts a new chain with
// no system prompt or tools.  A turn reaches a Claude Code session's chain only
// when the run names it, by -fork or the expression: a -ref that names a
// session's ref, or a fall back to a HEAD attached to one, ends the run before
// any request goes out.  Under -i start reading
// stdin; then start the -eval turn, or arm the read step for the first line.
void llt::StartEval() {
    CheckTurnRef();
    llt::_db.expr = command::expr_N(llt::_db.cmdline) > 0 ? strptr(command::expr_qFind(llt::_db.cmdline, 0)) : strptr();
    llt::_db.parent = lib_prefix::ResolveExpr(llt::_db.expr, true);
    if (llt::_db.expr == "" && llt::_db.cmdline.fork != "") {
        tempstr session_ref;
        session_ref << "cc/" << llt::_db.cmdline.fork;
        llt::_db.parent = lib_prefix::ReadRef(session_ref);
        vrfy(llt::_db.parent != "", tempstr() << "llt.fork: the repo holds no ref of the session"
             << Keyval("ref", session_ref) << Keyval("comment", "run the session through llt -proxy, or name the parent"));
    }
    if (llt::_db.expr == "" && llt::_db.parent == "" && llt::_db.cmdline.ref != "") {
        llt::_db.parent = lib_prefix::ReadRef(llt::_db.cmdline.ref);
    }
    if (llt::_db.expr == "" && llt::_db.parent == "") {
        tempstr target(lib_prefix::GetHeadTarget());
        vrfy(!llt::SessionRefQ(target), tempstr() << "llt.session: HEAD is attached to the ref of a Claude Code session"
             << Keyval("ref", target) << Keyval("comment", "continue the session with -fork:<session>, or start a new chain with expression nil"));
        llt::_db.parent = lib_prefix::ReadRef("HEAD");
    }
    if (llt::_db.cmdline.fork != "") {
        FetchForkBase();
    }
    if (llt::_db.cmdline.i) {
        lib_rl::BeginReadline(dmmeta_Ns_ns_llt, "> ");
        lib_rl::_db.iohook.callback = OnStdin;
    }
    if (llt::_db.cmdline.eval != "") {
        StartTurn(GetTurnText());
    } else {
        llt::_db.read_step = true;
    }
}

// Set up the chain that every aieval of a -run continues, before its first
// turn.  The run moves the ref -ref, else run/<seconds>-<pid>, in place of
// HEAD.  The first turn's parent is the segment the expression names; with
// none, the session's ref cc/<session> under -fork, where a missing ref ends
// the step; else the segment -ref holds when it exists; else none, so the
// chain starts empty.  Under -fork the run fetches the session's header
// lines, so each turn signs as the session.
void llt::BeginRunChain() {
    llt::Run &run = llt::_db.run;
    if (llt::_db.cmdline.ref == "") {
        llt::_db.cmdline.ref << "run/" << u64(time(NULL)) << "-" << u64(getpid());
    }
    CheckTurnRef();
    run.ref = llt::_db.cmdline.ref;
    llt::_db.expr = command::expr_N(llt::_db.cmdline) > 0 ? strptr(command::expr_qFind(llt::_db.cmdline, 0)) : strptr();
    llt::_db.parent = lib_prefix::ResolveExpr(llt::_db.expr, true);
    if (llt::_db.expr == "" && llt::_db.cmdline.fork != "") {
        tempstr session_ref;
        session_ref << "cc/" << llt::_db.cmdline.fork;
        llt::_db.parent = lib_prefix::ReadRef(session_ref);
        vrfy(llt::_db.parent != "", tempstr() << "llt.fork: the repo holds no ref of the session"
             << Keyval("ref", session_ref) << Keyval("comment", "run the session through llt -proxy, or name the parent"));
    }
    if (llt::_db.expr == "" && llt::_db.parent == "") {
        llt::_db.parent = lib_prefix::ReadRef(run.ref);
    }
    if (llt::_db.cmdline.fork != "") {
        FetchForkBase();
        llt::FSession &session = llt::GetSession(llt::_db.cmdline.fork);
        ind_beg(algo::Line_curs, line, session.req_head) {
            strptr name = algo::Trimmed(algo::Pathcomp(line, ":LL"));
            strptr value = algo::Trimmed(algo::Pathcomp(line, ":LR"));
            if (algo::StrEqual(name, "x-api-key", false) || algo::StrEqual(name, "authorization", false)) {
                run.key = algo::StartsWithQ(value, "Bearer ") ? algo::RestFrom(value, 7) : value;
            }
        }ind_end;
    }
    run.chain = true;
}

// Run TEXT as a turn of the run's chain and wait for its reply, up to -timeout
// seconds.  The turn's parent is the segment the last turn wrote, or the
// first parent BeginRunChain found.  FinishEval leaves the reply in the run's
// state.  Return false when no reply arrived in time.
bool llt::RunTurnMaybe(strptr text) {
    if (!llt::_db.run.chain) {
        llt::BeginRunChain();
    }
    llt::_db.run.eval_ok = false;
    algo_lib::_db.limit = algo::CurrSchedTime() + algo::ToSchedTime(llt::_db.cmdline.timeout);
    StartTurn(text);
    llt::MainLoop();
    return llt::_db.c_eval == NULL;
}

// Read the next line of stdin under -i, unless a turn is in flight, and start
// a turn with it.  The end of input leaves the main loop.  A turn in flight
// leaves the line unread, and its end arms this step again.
void llt::read_step_Step() {
    llt::_db.read_step = false;
    if (!llt::_db.c_eval) {
        tempstr line(lib_rl::GetLine());
        if (lib_rl::LineValidQ()) {
            lib_rl::SkipLine();
            StartTurn(line);
        } else if (lib_rl::EofQ()) {
            algo_lib::ReqExitMainLoop();
        }
    }
}

// Print the reply text that the response BODY of CALL carries past the part
// already scanned, as it arrives: the text deltas of every complete event
// line.  COMPLETE scans to the end of BODY, last line included.  Under -run the
// reply is an answer the run passes on, so the scan prints nothing.
void llt::PrintReply(llt::FCall &call, strptr body, bool complete) {
    strptr rest = algo::RestFrom(body, call.nscan);
    int end = complete ? ch_N(rest) : algo::ch_FindLast(rest, '\n').end;
    strptr scan = algo::FirstN(rest, end);
    tempstr text;
    ind_beg(algo::Line_curs, line, scan) {
        strptr data = algo::StartsWithQ(line, "data:") ? algo::Trimmed(algo::RestFrom(line, 5)) : strptr();
        lib_json::FParser event;
        lib_json::JsonParse(event, data);
        lib_json::JsonParse(event, "");
        if (event.root_node && lib_json::strptr_Get(event.root_node, "type") == "content_block_delta") {
            text << lib_json::strptr_Get(event.root_node, "delta.text");
        }
    }ind_end;
    call.nscan += end;
    if (ch_N(text) > 0 && llt::_db.cmdline.run == "") {
        algo::WriteFile(algo::Fildes(1), (u8*)text.ch_elems, ch_N(text));
    }
}

// Append to CONTENT, after a comma unless it is the first, the content block
// the stream described, and return true; return false when START, the block
// of the start event, is no object, or INPUT does not parse.  The block keeps
// every field of START in its order, so it reads as the client sends it back.
// The text, thinking and signature fields take what the deltas carried, TEXT
// or SIGNATURE, and the input field takes INPUT, the tool input the deltas
// carried, as json; a field the deltas left empty keeps the start's value.  So
// a block of a type with no deltas, such as redacted_thinking, is the start
// event's block as sent.
static bool AppendBlockMaybe(lib_json::FNode *start, strptr text, strptr signature, strptr input, cstring &content) {
    lib_json::FParser parser;
    lib_json::JsonParse(parser, input);
    lib_json::JsonParse(parser, "");
    bool ret = start && start->type == lib_json_FNode_type_object && (input == "" || parser.root_node);
    if (ret) {
        content << (ch_N(content) > 0 ? "," : "") << "{";
        ind_beg(lib_json::node_c_child_curs, field, *start) {
            strptr name = field.value;
            strptr value = name == "signature" ? signature : name == "text" || name == "thinking" ? text : strptr();
            content << (ind_curs(field).index > 0 ? "," : "");
            if (value != "") {
                lib_json::JsonSerializeString(name, content);
                content << ":";
                lib_json::JsonSerializeString(value, content);
            } else if (name == "input" && input != "") {
                lib_json::JsonSerializeString(name, content);
                content << ":";
                lib_json::JsonSerialize(parser.root_node, content);
            } else {
                lib_json::JsonSerialize(&field, content);
            }
        }ind_end;
        content << "}";
    }
    return ret;
}

// Read the reply of a response BODY: set CONTENT to its content blocks, as the
// json text of an array's elements, and STOP_REASON to the reason the reply
// stopped, and return true.  A streamed reply sends each block as a start
// event, its deltas and a stop event, and message_delta gives the reason; an
// unstreamed reply is one message object.  Return false when a block does not
// parse or the reply states no stop reason, as a cut stream does.
bool llt::ReadReplyMaybe(strptr body, cstring &content, cstring &stop_reason) {
    tempstr start;
    tempstr text;
    tempstr signature;
    tempstr input;
    bool ret = true;
    bool stream = false;
    content = "";
    stop_reason = "";
    ind_beg(algo::Line_curs, line, body) {
        strptr data = algo::StartsWithQ(line, "data:") ? algo::Trimmed(algo::RestFrom(line, 5)) : strptr();
        lib_json::FParser event;
        lib_json::JsonParse(event, data);
        lib_json::JsonParse(event, "");
        algo::strptr type = event.root_node ? lib_json::strptr_Get(event.root_node, "type") : strptr();
        stream = stream || data != "";
        if (type == "content_block_start") {
            start = data;
            text = "";
            signature = "";
            input = "";
        } else if (type == "content_block_delta") {
            text << lib_json::strptr_Get(event.root_node, "delta.text") << lib_json::strptr_Get(event.root_node, "delta.thinking");
            signature << lib_json::strptr_Get(event.root_node, "delta.signature");
            input << lib_json::strptr_Get(event.root_node, "delta.partial_json");
        } else if (type == "content_block_stop") {
            lib_json::FParser block;
            lib_json::JsonParse(block, start);
            lib_json::JsonParse(block, "");
            ret = ret && AppendBlockMaybe(lib_json::node_Find(block.root_node, "content_block"), text, signature, input, content);
        } else if (type == "message_delta") {
            stop_reason = lib_json::strptr_Get(event.root_node, "delta.stop_reason");
        }
    }ind_end;
    if (!stream) {
        lib_json::FParser message;
        lib_json::JsonParse(message, body);
        lib_json::JsonParse(message, "");
        lib_json::FNode *blocks = lib_json::node_GetArray(message.root_node, "content");
        if (blocks) {
            ind_beg(lib_json::node_c_child_curs, block, *blocks) {
                ret = ret && AppendBlockMaybe(&block, "", "", "", content);
            }ind_end;
        }
        stop_reason = lib_json::strptr_Get(message.root_node, "stop_reason");
    }
    return ret && stop_reason != "";
}

// Return the text of the text blocks of CONTENT, the json text of a reply's
// content blocks without the brackets of their array, joined in order.  A
// thinking or tool_use block holds no text of the reply.
static tempstr GetReplyText(strptr content) {
    lib_json::FParser parser;
    lib_json::JsonParse(parser, tempstr() << "[" << content << "]");
    lib_json::JsonParse(parser, "");
    tempstr ret;
    if (parser.root_node) {
        ind_beg(lib_json::node_c_child_curs, block, *parser.root_node) {
            if (lib_json::strptr_Get(&block, "type") == "text") {
                ret << lib_json::strptr_Get(&block, "text");
            }
        }ind_end;
    }
    return ret;
}

// Finish the turn of CALL, whose response ended with status CODE, transport
// error ERR and body BODY: print the rest of the reply, write the new segment
// and its prefix index entry, make it the parent of the next turn, move
// -ref to it when -ref is given, else HEAD, and print the report row, which names the expression the
// turn was typed with.  A turn under -fork or -run, or one whose HEAD is attached to a session's ref,
// leaves HEAD, since only llt -proxy moves the ref of a Claude Code session.  Under -run the reply, its stop reason and its cost go to
// the run's state in place of the reply and the row on stdout, since the
// reply is an answer that -run passes on.  The segment holds the request's last
// message, in the form NormalizeRequest gives it, and the reply.  A failed
// response, or a reply that does not parse, writes nothing, prints the error, and sets exit code 1, and
// the next turn keeps the parent.  Then -i arms the read step for the next
// line, and a run without -i leaves the main loop.
void llt::FinishEval(llt::FCall &call, u16 code, strptr err, strptr body) {
    bool run = llt::_db.cmdline.run != "";
    llt::_db.c_eval = NULL;
    llt::_db.run.eval_ok = false;
    llt::PrintReply(call, body, true);
    tempstr content;
    tempstr stop_reason;
    bool ok = err == "" && code == 200;
    ok = ok && llt::ReadReplyMaybe(body, content, stop_reason);
    if (!ok) {
        prerr("llt.eval_fail" << Keyval("status", code) << Keyval("err", err) << Keyval("body", algo::FirstN(body, 2000)));
        algo_lib::_db.exit_code = 1;
    } else {
        tempstr model;
        llt::GetUsageJson(body, model);
        lib_json::FParser request;
        lib_json::JsonParse(request, call.req_body);
        lib_json::JsonParse(request, "");
        lib_prefix::NormalizeRequest(request.root_node);
        lib_json::FNode *list = lib_json::node_GetArray(request.root_node, "messages");
        tempstr base(call.root);
        algo::StringAry message;
        if (list) {
            ind_beg(lib_json::node_c_child_curs, node, *list) {
                tempstr text;
                lib_json::JsonSerialize(&node, text);
                if (ind_curs(node).index + 1 < u32(lib_json::c_child_N(*list))) {
                    tempstr next(lib_prefix::GetNextKey(base, text));
                    base = next;
                } else {
                    algo::ary_Alloc(message) = text;
                }
            }ind_end;
        }
        algo::ary_Alloc(message) << "{\"role\":\"assistant\",\"content\":[" << content << "]}";
        tempstr id;
        tempstr turn;
        lib_prefix::AppendTurnField(model, message, turn);
        bool ok_write = lib_prefix::WriteSegmentMaybe(lib_prefix_Segtype_turn, call.parent, turn, id);
        ok_write = ok_write && lib_prefix::WritePrefixMaybe(base, message, id);
        vrfy(ok_write, tempstr() << "llt.segment: cannot write"
             << Keyval("segment", id) << Keyval("comment", algo::FromErrno(errno)));
        llt::_db.parent = id;
        report::llt_eval row;
        llt::FillEvalRow(id, call.parent, stop_reason, body, row);
        row.dir = llt::_db.top;
        row.expr = llt::_db.expr;
        llt::_db.expr = "";
        bool move_head = lib_prefix::_db.head_path != "" && llt::_db.cmdline.fork == "" && !run
            && llt::_db.cmdline.ref == "" && !llt::SessionRefQ(lib_prefix::GetHeadTarget());
        if (move_head) {
            vrfy(lib_prefix::WriteRefMaybe("HEAD", id), tempstr() << "llt.ref: cannot write"
                 << Keyval("ref", "HEAD") << Keyval("comment", algo::FromErrno(errno)));
            row.ref << "HEAD";
        }
        if (llt::_db.cmdline.ref != "") {
            vrfy(lib_prefix::WriteRefMaybe(llt::_db.cmdline.ref, id), tempstr() << "llt.ref: cannot write"
                 << Keyval("ref", llt::_db.cmdline.ref) << Keyval("comment", algo::FromErrno(errno)));
            row.ref << (row.ref != "" ? "," : "") << llt::_db.cmdline.ref;
        }
        llt::AppendEvallog(row);
        row.parent = llt::ShowId(row.parent);
        if (run) {
            llt::_db.run.eval_ok = true;
            llt::_db.run.reply = GetReplyText(content);
            llt::_db.run.stop_reason = stop_reason;
            llt::_db.run.usd += row.usd;
        } else {
            prlog("");
            prlog(row);
        }
    }
    if (llt::_db.cmdline.i) {
        llt::_db.read_step = true;
    } else {
        algo_lib::ReqExitMainLoop();
    }
}
