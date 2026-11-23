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
// Source: cpp/llt/run.cpp
//
// -run: carry out an llp procedure (txt/protocol/llp/README.md) with no model
// session.  The run starts the command -run names, reads what it prints, and
// answers its one request: an aieval with a turn on the run's chain
// (eval.cpp), an agent with claude -p, an invoke with the hook Claude Code
// would run, an ask at the terminal.  Then it runs the request's
// continuation with the answer on stdin, and repeats until a run prints no
// request, a continuation is empty, or a step fails.  -answer takes the
// answers of aieval, agent and ask from a file of llt.run_answer rows, so a
// test drives a procedure with no model call.
// Each step leaves its result in llt.Run: the request, the answer, the
// continuation, or the error that failed the step, which ends the run.  Each
// command runs under timeout with -timeout seconds, and -maxstep caps the
// requests of one run.

#include "include/algo.h"
#include "include/llt.h"
#include "include/lib_json.h"

#include <poll.h>
#include <signal.h>

// The most bytes one run of a command, a hook or an agent may print
static const int MAX_OUTPUT = 1 << 26;

// The deepest nesting of a schema the check walks
static const int MAX_SCHEMA_DEPTH = 32;

// Pass the signal SIG to the command running now, whose timeout process
// passes it to the whole command, then die of it.  timeout runs the command
// in a process group of its own, so the terminal's interrupt reaches only llt.
static void OnSignal(int sig) {
    if (llt::_db.run.pid > 0) {
        kill(llt::_db.run.pid, sig);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

// End the step: record ERR, an error tuple, as the run's failure.  The first
// failure stays.
static void Fail(strptr err) {
    if (llt::_db.run.fail == "") {
        llt::_db.run.fail = err;
    }
}

// True when a step of the run failed
static bool FailedQ() {
    return llt::_db.run.fail != "";
}

// Write TEXT to a new file in the temp directory, and set PATH to it.
static void WriteTempFile(strptr text, cstring &path) {
    const char *dir = getenv(algo_lib::dev_envvar_TMPDIR);
    path = "";
    path << (dir && *dir ? dir : "/tmp") << "/llt-run.XXXXXX";
    int fd = mkstemp((char*)Zeroterm(path));
    errno_vrfy(fd >= 0, tempstr() << "llt.run_temp" << Keyval("path", path));
    algo::WriteFile(algo::Fildes(fd), (u8*)text.elems, text.n_elems);
    (void)close(fd);
}

// Run the shell command CMD in the directory DIR under timeout with -timeout
// seconds, with IN on stdin, and return its exit code; OUT receives its
// stdout, and its stderr too when MERGE, as a session reads a command.
// Under ECHO each line of output that does not begin with llp. prints as it
// arrives.  timeout kills the whole command, and a signal llt receives passes
// to it.  A command that prints more than MAX_OUTPUT bytes is killed, and a
// command that runs out of time fails the step.
static int RunChild(strptr dir, strptr cmd, strptr in, bool merge, bool echo, cstring &out) {
    tempstr inpath;
    WriteTempFile(in, inpath);
    command::bash_proc bash;
    bash.cmd.c << "cd " << algo::strptr_ToBash(dir) << " || exit 126\n"
               << "exec timeout " << llt::_db.cmdline.timeout << " bash -c " << algo::strptr_ToBash(cmd);
    bash.fstdin = tempstr() << "<" << inpath;
    bash.fstdout = "|";
    bash.fstderr = merge ? ">&1" : "";
    out = "";
    bool ok = command::bash_Start(bash) == 0;
    llt::_db.run.pid = bash.pid;
    int nprint = 0;
    bool eof = !ok;
    char buf[4096];
    while (!eof) {
        ssize_t nread = read(bash.from_stdout.value, buf, sizeof(buf));
        if (nread > 0) {
            out << strptr(buf, i32(nread));
        }
        bool over = ch_N(out) > MAX_OUTPUT;
        eof = over || nread == 0 || (nread < 0 && errno != EINTR);
        strptr text(out);
        int end = eof ? ch_N(out) : algo::ch_FindLast(text, '\n').end;
        strptr fresh = algo::RestFrom(algo::FirstN(text, end), nprint);
        ind_beg(algo::Line_curs, line, fresh) if (echo && !algo::StartsWithQ(line, "llp.")) {
            prlog(line);
        }ind_end;
        nprint = i32_Max(nprint, end);
        if (over) {
            command::bash_Kill(bash);
            Fail(tempstr() << "llt.run_output" << Keyval("max_byte", MAX_OUTPUT) << Keyval("cmd", cmd));
        }
    }
    command::bash_Wait(bash);
    llt::_db.run.pid = 0;
    (void)unlink(Zeroterm(inpath));
    int ret = ok ? algo::WaitStatusToExitCode(bash.status) : 127;
    if (ret == 124) {
        Fail(tempstr() << "llt.run_timeout" << Keyval("timeout", llt::_db.cmdline.timeout) << Keyval("cmd", cmd));
    }
    return ret;
}

// Answer the request from the next scripted answer, which must answer a
// request of its kind.  A request with no row left, or a row of another kind,
// fails the step.
static void TakeScriptAnswer() {
    llt::Run &run = llt::_db.run;
    llt::run_answer *row = llt::script_Find(run, run.i_script);
    if (!row) {
        Fail(tempstr() << "llt.run_noanswer" << Keyval("kind", run.kind) << Keyval("file", llt::_db.cmdline.answer)
             << Keyval("comment", "add a row for this request to the answer file"));
    } else if (row->kind != run.kind) {
        Fail(tempstr() << "llt.run_answerkind" << Keyval("kind", run.kind) << Keyval("row", row->kind)
             << Keyval("index", run.i_script) << Keyval("file", llt::_db.cmdline.answer));
    } else {
        run.answer = row->answer;
        run.i_script++;
    }
}

// Return TEXT with a sentence asking for JSON that follows SCHEMA after it,
// or TEXT itself when SCHEMA is empty.
static tempstr AddSchema(strptr text, strptr schema) {
    tempstr ret(text);
    if (schema != "") {
        ret << "\n\nAnswer with one JSON value that follows this JSON schema, and nothing else:\n" << schema;
    }
    return ret;
}

// Answer the llp.aieval QUESTION, with SCHEMA, by a turn on the run's chain.
// A reply that stops for a tool call fails the step with llt.run_tooluse,
// since a question that needs tools is an llp.agent; a reply that stops for
// another reason than end_turn, or no reply, fails it too.
static void AnswerAieval(strptr question, strptr schema) {
    llt::Run &run = llt::_db.run;
    bool replied = llt::RunTurnMaybe(AddSchema(question, schema));
    if (!replied) {
        Fail(tempstr() << "llt.run_timeout" << Keyval("timeout", llt::_db.cmdline.timeout) << Keyval("kind", run.kind));
    } else if (!run.eval_ok) {
        Fail(tempstr() << "llt.run_eval" << Keyval("comment", "the turn got no whole reply; llt.eval_fail above says why"));
    } else if (run.stop_reason == "tool_use") {
        Fail(tempstr() << "llt.run_tooluse" << Keyval("ref", run.ref)
             << Keyval("comment", "the reply stopped for a tool call; a question that needs tools is an llp.agent"));
    } else if (run.stop_reason != "end_turn") {
        Fail(tempstr() << "llt.run_eval" << Keyval("stop_reason", run.stop_reason) << Keyval("ref", run.ref));
    } else {
        run.answer = run.reply;
    }
}

// Answer the llp.agent BRIEF, with SCHEMA, by claude -p in the run's
// directory, with the brief on stdin.  Claude Code reads the checkout's
// settings, and refuses in print mode a call they leave to the user's
// approval.  The report on stdout is the answer.
static void AnswerAgent(strptr brief, strptr schema) {
    llt::Run &run = llt::_db.run;
    int rc = RunChild(run.dir, "claude -p", AddSchema(brief, schema), false, false, run.answer);
    if (rc == 127) {
        Fail(tempstr() << "llt.run_agent" << Keyval("rc", rc) << Keyval("comment", "install Claude Code: claude -p answers llp.agent"));
    } else if (rc != 0) {
        Fail(tempstr() << "llt.run_agent" << Keyval("rc", rc) << Keyval("comment", "claude -p failed; its stderr above says why"));
    }
}

// Answer the llp.ask QUESTION at the terminal: write it to /dev/tty, and read
// one line, up to -timeout seconds.  A run with no terminal fails the step.
static void AnswerAsk(strptr question) {
    llt::Run &run = llt::_db.run;
    int fd = open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (fd < 0) {
        Fail(tempstr() << "llt.run_noterminal" << Keyval("comment", "llp.ask reads the user's answer at a terminal; run llt there, or give -answer"));
    } else {
        tempstr prompt;
        prompt << question << "\n> ";
        algo::WriteFile(algo::Fildes(fd), (u8*)prompt.ch_elems, ch_N(prompt));
        bool done = false;
        algo::UnTime deadline = algo::CurrUnTime() + algo::UnDiffSecs(i64(llt::_db.cmdline.timeout));
        while (!done && !FailedQ()) {
            pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            i64 wait_ms = (deadline - algo::CurrUnTime()).value / 1000000;
            int nready = wait_ms > 0 ? poll(&pfd, 1, int(wait_ms)) : 0;
            char c = 0;
            if (nready < 0 && errno == EINTR) {
                // a signal ends the wait only through its handler
            } else if (nready <= 0) {
                Fail(tempstr() << "llt.run_timeout" << Keyval("timeout", llt::_db.cmdline.timeout) << Keyval("kind", run.kind));
            } else if (read(fd, &c, 1) != 1) {
                Fail(tempstr() << "llt.run_ask" << Keyval("comment", "the terminal closed before the answer"));
            } else if (c == '\n') {
                done = true;
            } else {
                run.answer << c;
            }
        }
        (void)close(fd);
    }
}

// Return the command of the first command hook of event EVENT in the
// settings of the checkout the run started in, or an empty string.
static tempstr GetHookCmd(strptr event) {
    tempstr path(algo::DirFileJoin(llt::_db.top, ".claude/settings.json"));
    lib_json::FParser parser;
    tempstr text(algo::FileQ(path) ? algo::FileToString(path, algo::FileFlags()) : tempstr());
    lib_json::JsonParse(parser, text);
    lib_json::JsonParse(parser, "");
    lib_json::FNode *groups = parser.root_node ? lib_json::node_GetArray(parser.root_node, tempstr() << "hooks." << event) : NULL;
    tempstr ret;
    if (groups) {
        ind_beg(lib_json::node_c_child_curs, group, *groups) {
            lib_json::FNode *hooks = lib_json::node_GetArray(&group, "hooks");
            if (hooks) {
                ind_beg(lib_json::node_c_child_curs, hook, *hooks) {
                    if (ret == "" && lib_json::strptr_Get(&hook, "type") == "command") {
                        ret = lib_json::strptr_Get(&hook, "command");
                    }
                }ind_end;
            }
        }ind_end;
    }
    return ret;
}

// Run the command hook of EVENT in the run's directory, with the event JSON
// Claude Code sends, built from FIELDS (json fields with no braces), and set
// LAST to the last line of its stdout.  CLAUDE_PROJECT_DIR names the checkout
// the run started in, as Claude Code names the project.  Settings with no
// such hook, and a hook that exits nonzero, fail the step.
static void RunHook(strptr event, strptr fields, cstring &last) {
    tempstr hookcmd(GetHookCmd(event));
    last = "";
    if (hookcmd == "") {
        Fail(tempstr() << "llt.run_hook" << Keyval("event", event) << Keyval("settings", algo::DirFileJoin(llt::_db.top, ".claude/settings.json"))
             << Keyval("comment", "the settings name no command hook for this event"));
    } else {
        tempstr json;
        json << "{\"hook_event_name\":";
        lib_json::JsonSerializeString(event, json);
        json << ",\"session_id\":\"\",\"cwd\":";
        lib_json::JsonSerializeString(llt::_db.run.dir, json);
        json << "," << fields << "}";
        tempstr cmd;
        cmd << "export CLAUDE_PROJECT_DIR=" << algo::strptr_ToBash(llt::_db.top) << "\n" << hookcmd;
        cstring out;
        int rc = RunChild(llt::_db.run.dir, cmd, json, false, false, out);
        ind_beg(algo::Line_curs, line, out) if (algo::Trimmed(line) != "") {
            last = algo::Trimmed(line);
        }ind_end;
        if (rc != 0) {
            Fail(tempstr() << "llt.run_hook" << Keyval("event", event) << Keyval("rc", rc) << Keyval("cmd", hookcmd));
        }
    }
}

// Answer the llp.invoke of harness tool TOOL with ARGS, ssim attributes, the
// way Claude Code calls it.  EnterWorktree name:<name> runs the
// WorktreeCreate hook and moves the run into the directory the hook's last
// line names, which is the answer.  ExitWorktree action:keep moves the run
// back to its start directory, which is the answer; action:remove first runs
// the WorktreeRemove hook on the directory it leaves.  SendMessage reaches no
// session, so it fails the step, and so does a tool of another name.
static void AnswerInvoke(strptr tool, strptr args) {
    llt::Run &run = llt::_db.run;
    algo::Tuple tuple;
    (void)algo::Tuple_ReadStrptrMaybe(tuple, tempstr() << "args " << args);
    algo::Attr *name = algo::attr_Find(tuple, "name");
    algo::Attr *action = algo::attr_Find(tuple, "action");
    bool enter = tool == llp_invoke_tool_EnterWorktree && name && name->value != "";
    bool keep = tool == llp_invoke_tool_ExitWorktree && action && action->value == "keep";
    bool remove = tool == llp_invoke_tool_ExitWorktree && action && action->value == "remove";
    tempstr fields;
    tempstr dir;
    if (enter) {
        fields << "\"name\":";
        lib_json::JsonSerializeString(name->value, fields);
        RunHook("WorktreeCreate", fields, dir);
    } else if (remove && run.dir == run.start_dir) {
        Fail(tempstr() << "llt.run_tool" << Keyval("tool", tool) << Keyval("args", args)
             << Keyval("comment", "the run stands in its start directory, which no worktree of the run holds"));
    } else if (remove) {
        fields << "\"worktree_path\":";
        lib_json::JsonSerializeString(run.dir, fields);
        RunHook("WorktreeRemove", fields, dir);
    } else if (!keep) {
        Fail(tempstr() << "llt.run_tool" << Keyval("tool", tool) << Keyval("args", args)
             << Keyval("comment", "a run with no session calls EnterWorktree name:<name> and ExitWorktree action:keep|remove"));
    }
    if (enter && !FailedQ() && !algo::DirectoryQ(dir)) {
        Fail(tempstr() << "llt.run_hook" << Keyval("event", "WorktreeCreate") << Keyval("dir", dir)
             << Keyval("comment", "the hook's last line names no directory"));
    }
    if (!FailedQ()) {
        run.dir = enter ? strptr(dir) : strptr(run.start_dir);
        run.answer = run.dir;
    }
}

// Check that the JSON value NODE follows the JSON schema SCHEMA, at nesting
// DEPTH: its type, the keys an object requires, the schema of each property
// and each item, and the values an enum lists.  Return true when it does;
// else append to ERR where it does not, WHERE naming the value.  A keyword of
// another name constrains nothing here.  A schema nested deeper than
// MAX_SCHEMA_DEPTH fails, so the walk's depth has that bound.
static bool MatchSchemaMaybe(lib_json::FNode *node, lib_json::FNode *schema, strptr where, int depth, cstring &err) {
    bool ret = depth <= MAX_SCHEMA_DEPTH;
    if (!ret) {
        err << Keyval("at", where) << Keyval("comment", "the schema nests too deep");
    }
    strptr type = lib_json::strptr_Get(schema, "type");
    lib_json_FNode_type_Enum have = lib_json::type_GetEnum(*node);
    bool is_bool = have == lib_json_FNode_type_true || have == lib_json_FNode_type_false;
    if (ret && type != "") {
        ret = (type == "object" && have == lib_json_FNode_type_object)
            || (type == "array" && have == lib_json_FNode_type_array)
            || (type == "string" && have == lib_json_FNode_type_string)
            || ((type == "number" || type == "integer") && have == lib_json_FNode_type_number)
            || (type == "boolean" && is_bool)
            || (type == "null" && have == lib_json_FNode_type_null);
        if (!ret) {
            err << Keyval("at", where) << Keyval("expect", type);
        }
    }
    lib_json::FNode *required = lib_json::node_GetArray(schema, "required");
    if (ret && required && have == lib_json_FNode_type_object) {
        ind_beg(lib_json::node_c_child_curs, key, *required) if (ret && !lib_json::FindMapValue(node, key.value)) {
            ret = false;
            err << Keyval("at", where) << Keyval("missing", key.value);
        }ind_end;
    }
    lib_json::FNode *properties = lib_json::node_Find(schema, "properties");
    if (ret && properties && have == lib_json_FNode_type_object) {
        ind_beg(lib_json::node_c_child_curs, field, *properties) {
            lib_json::FNode *value = lib_json::FindMapValue(node, field.value);
            lib_json::FNode *sub = lib_json::c_child_Find(field, 0);
            if (ret && value && sub) {
                ret = MatchSchemaMaybe(value, sub, tempstr() << where << "." << field.value, depth + 1, err);
            }
        }ind_end;
    }
    lib_json::FNode *items = lib_json::node_Find(schema, "items");
    if (ret && items && have == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, item, *node) if (ret) {
            ret = MatchSchemaMaybe(&item, items, tempstr() << where << "[" << ind_curs(item).index << "]", depth + 1, err);
        }ind_end;
    }
    lib_json::FNode *values = lib_json::node_GetArray(schema, "enum");
    if (ret && values) {
        bool found = false;
        ind_beg(lib_json::node_c_child_curs, value, *values) {
            found = found || (value.value == node->value && lib_json::type_GetEnum(value) == have);
        }ind_end;
        ret = found;
        if (!ret) {
            err << Keyval("at", where) << Keyval("comment", "a value the enum does not list");
        }
    }
    return ret;
}

// Check the answer of a request with SCHEMA against the schema, and make it
// the JSON text alone: a reply that fences its JSON in ``` lines loses the
// fence.  An answer that does not parse, or does not follow the schema,
// fails the step.
static void CheckSchema(strptr schema) {
    llt::Run &run = llt::_db.run;
    tempstr text(algo::Trimmed(run.answer));
    strptr json = text;
    if (algo::StartsWithQ(text, "```") && algo::EndsWithQ(text, "```") && algo::FindChar(text, '\n') >= 0) {
        strptr inner = algo::RestFrom(json, algo::FindChar(text, '\n') + 1);
        json = algo::Trimmed(algo::FirstN(inner, ch_N(inner) - 3));
    }
    lib_json::FParser want;
    lib_json::JsonParse(want, schema);
    lib_json::JsonParse(want, "");
    lib_json::FParser have;
    lib_json::JsonParse(have, json);
    lib_json::JsonParse(have, "");
    tempstr err("llt.run_schema");
    if (!want.root_node) {
        Fail(tempstr() << "llt.run_schema" << Keyval("schema", schema) << Keyval("comment", "the request's schema does not parse"));
    } else if (!have.root_node) {
        Fail(tempstr() << "llt.run_schema" << Keyval("comment", "the answer does not parse as JSON"));
    } else if (!MatchSchemaMaybe(have.root_node, want.root_node, "$", 0, err)) {
        Fail(err);
    } else {
        run.answer = json;
    }
}

// Fail the step when the answer holds a secret: the value of the variable
// a dev.cred row names, or the key the run's model calls send.  The error
// names the variable, never the value.
static void CheckSecret() {
    llt::Run &run = llt::_db.run;
    ind_beg(llt::_db_cred_curs, cred, llt::_db) {
        const char *value = getenv(Zeroterm(tempstr() << cred.envvar));
        if (value && *value && algo::FindStr(run.answer, value) >= 0) {
            Fail(tempstr() << "llt.run_secret" << Keyval("envvar", cred.envvar)
                 << Keyval("comment", "the answer holds the value of this variable"));
        }
    }ind_end;
    if (run.key != "" && algo::FindStr(run.answer, run.key) >= 0) {
        Fail(tempstr() << "llt.run_secret" << Keyval("cred", llt::_db.cmdline.cred)
             << Keyval("comment", "the answer holds the key llt sends"));
    }
}

// Read the -answer file into the run's scripted answers.  A line other than a
// blank one or an llt.run_answer row ends the run.
static void ReadAnswerFile() {
    vrfy(algo::FileQ(llt::_db.cmdline.answer), tempstr() << "llt.run_answer"
         << Keyval("file", llt::_db.cmdline.answer) << Keyval("comment", "name an existing file of llt.run_answer rows"));
    ind_beg(algo::FileLine_curs, line, llt::_db.cmdline.answer) if (algo::Trimmed(line) != "") {
        llt::run_answer &row = llt::script_Alloc(llt::_db.run);
        vrfy(llt::run_answer_ReadStrptrMaybe(row, line), tempstr() << "llt.run_answer"
             << Keyval("file", llt::_db.cmdline.answer) << Keyval("line", line)
             << Keyval("comment", "write each line of the answer file as an llt.run_answer row"));
    }ind_end;
}

// True when LINE reads as the llp request its head names
static bool RequestQ(strptr line) {
    algo::Tuple tuple;
    llp::tell tell;
    llp::aieval aieval;
    llp::agent agent;
    llp::invoke invoke;
    llp::ask ask;
    bool ret = algo::Tuple_ReadStrptrMaybe(tuple, line);
    strptr kind = tuple.head.value;
    if (!ret) {
        // a line that is no tuple is no request
    } else if (kind == "llp.tell") {
        ret = llp::tell_ReadStrptrMaybe(tell, line);
    } else if (kind == "llp.aieval") {
        ret = llp::aieval_ReadStrptrMaybe(aieval, line);
    } else if (kind == "llp.agent") {
        ret = llp::agent_ReadStrptrMaybe(agent, line);
    } else if (kind == "llp.invoke") {
        ret = llp::invoke_ReadStrptrMaybe(invoke, line);
    } else if (kind == "llp.ask") {
        ret = llp::ask_ReadStrptrMaybe(ask, line);
    } else {
        ret = false;
    }
    return ret;
}

// Read the llp lines of OUT, the output of one run of a command: print the
// text of each llp.tell, and keep the one other request, and its kind, in
// the run's state.  A line that begins with llp. and reads as no request,
// and a second request, fail the step.
static void ReadRequests(strptr out) {
    llt::Run &run = llt::_db.run;
    run.request = "";
    run.kind = "";
    ind_beg(algo::Line_curs, line, out) if (algo::StartsWithQ(line, "llp.")) {
        algo::Tuple tuple;
        (void)algo::Tuple_ReadStrptrMaybe(tuple, line);
        llp::tell tell;
        bool is_tell = llp::tell_ReadStrptrMaybe(tell, line);
        if (!RequestQ(line)) {
            Fail(tempstr() << "llt.run_badline" << Keyval("line", line) << Keyval("comment", "a line that begins with llp. reads as no request"));
        } else if (is_tell) {
            prlog(tell.text);
        } else if (run.request != "") {
            Fail(tempstr() << "llt.run_tworequest" << Keyval("first", run.request) << Keyval("second", line)
                 << Keyval("comment", "a run prints at most one request besides llp.tell"));
        } else {
            run.request = line;
            run.kind = tuple.head.value;
        }
    }ind_end;
}

// Answer the run's request: set the answer and the continuation it names.
// -answer answers an aieval, an agent and an ask from its rows; an invoke
// calls its harness tool either way.  An answer to a request with a schema
// must follow it.
static void AnswerRequest() {
    llt::Run &run = llt::_db.run;
    llp::aieval aieval;
    llp::agent agent;
    llp::invoke invoke;
    llp::ask ask;
    bool is_aieval = llp::aieval_ReadStrptrMaybe(aieval, run.request) && run.kind == "llp.aieval";
    bool is_agent = llp::agent_ReadStrptrMaybe(agent, run.request) && run.kind == "llp.agent";
    bool is_invoke = llp::invoke_ReadStrptrMaybe(invoke, run.request) && run.kind == "llp.invoke";
    bool is_ask = llp::ask_ReadStrptrMaybe(ask, run.request) && run.kind == "llp.ask";
    bool script = llt::_db.cmdline.answer != "";
    tempstr schema(is_aieval ? strptr(aieval.schema) : is_agent ? strptr(agent.schema) : strptr());
    run.answer = "";
    run.continuation = is_aieval ? strptr(aieval.continuation) : is_agent ? strptr(agent.continuation)
        : is_invoke ? strptr(invoke.continuation) : strptr(ask.continuation);
    if (is_invoke) {
        AnswerInvoke(invoke.tool, invoke.args);
    } else if (script) {
        TakeScriptAnswer();
    } else if (is_aieval) {
        AnswerAieval(aieval.question, aieval.schema);
    } else if (is_agent) {
        AnswerAgent(agent.brief, agent.schema);
    } else if (is_ask) {
        AnswerAsk(ask.question);
    }
    if (!FailedQ() && schema != "") {
        CheckSchema(schema);
    }
    if (!FailedQ()) {
        CheckSecret();
    }
}

// Take one step of the run: run CMD with IN on stdin in the run's
// directory, read the request it prints, and answer it.  An error a step
// raises, such as a credential credd lacks, fails the step with that error.
// Return the exit code of the run of CMD.
static int TakeStep(strptr cmd, strptr in) {
    llt::Run &run = llt::_db.run;
    cstring out;
    int ret = RunChild(run.dir, cmd, in, true, true, out);
    run.continuation = "";
    if (!FailedQ()) {
        ReadRequests(out);
    }
    if (!FailedQ() && run.request != "" && run.nstep >= llt::_db.cmdline.maxstep) {
        Fail(tempstr() << "llt.run_maxstep" << Keyval("maxstep", llt::_db.cmdline.maxstep) << Keyval("request", run.request)
             << Keyval("comment", "raise -maxstep, or end the procedure that keeps asking"));
    }
    if (!FailedQ() && run.request != "") {
        run.nstep++;
        verblog(run.request);
        try {
            AnswerRequest();
        } catch (algo_lib::ErrorX &x) {
            Fail(x.str);
        }
    }
    return ret;
}

// Carry out the llp procedure the command -run names (file comment).  The
// first run reads an empty stdin, as a session's command does.  Each request
// prints an llt.run_step row once answered; -verbose prints the request
// before and the answer after.  The run ends with a report.llt_run row, and
// exits with the code of the last run of a command, or 1 when a step failed
// or a scripted answer went unused.
void llt::RunLlp() {
    llt::Run &run = llt::_db.run;
    if (_db.cmdline.answer != "") {
        ReadAnswerFile();
    }
    algo::SetupTeardownSignal(OnSignal);
    run.start_dir = algo::GetCurDir();
    run.dir = run.start_dir;
    run.continuation = _db.cmdline.run;
    int rc = 0;
    while (run.continuation != "" && !FailedQ()) {
        tempstr cmd(run.continuation);
        tempstr in(run.answer);
        rc = TakeStep(cmd, in);
        if (!FailedQ() && run.request != "") {
            verblog(run.answer);
            llt::run_step step;
            step.step = run.nstep;
            step.kind = run.kind;
            step.rc = rc;
            step.nbyte = ch_N(run.answer);
            prlog(step);
        }
    }
    u32 nunused = script_N(run) - run.i_script;
    if (!FailedQ() && nunused > 0) {
        Fail(tempstr() << "llt.run_unused" << Keyval("n_unused", nunused) << Keyval("file", _db.cmdline.answer)
             << Keyval("comment", "the procedure ended before it asked for each scripted answer"));
    }
    if (FailedQ()) {
        prerr(run.fail);
    }
    report::llt_run report;
    report.n_step = run.nstep;
    report.rc = FailedQ() ? 1 : rc;
    report.ref = run.chain ? strptr(run.ref) : strptr();
    report.usd = run.usd;
    prlog(report);
    algo_lib::_db.exit_code = report.rc;
}
