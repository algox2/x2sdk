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
// Target: lib_llm (lib) -- Hold a model session and run each AiEval as a turn on it
// Exceptions: yes
// Source: cpp/lib_llm/lib_llm.cpp
//
// A model session is a record, lib_llm.FSession, and every action on it is a function here:
// create it, start a turn, stop a turn, read a finished turn's answer, kill what is left of
// it.  A turn is one `claude -p` process: the first turn names the session with
// `--session-id`, each later one continues it with `--resume`, so the context persists from
// turn to turn and the tools run to completion inside a turn.  A turn with a json schema
// returns a typed answer.  Launching claude is this library's action alone.
//
// The session's cost here is what claude's last answer reports for the whole session.  The
// exact cost, from the llt proxy's journal where it has one and the transcript otherwise,
// is `llt -analyze -session:<session>`, keyed by the same session id.

#include "include/algo.h"
#include "include/lib_llm.h"
#include "include/lib_json.h"
#include <signal.h>

// Return the url that ~/.claude/settings.json gives as env.ANTHROPIC_BASE_URL, empty when it
// names none.  `llt -install -proxy` writes it there to route Claude Code through the llt
// proxy.  A turn reads only the settings of its command line, so the turn carries the url
// itself (see GetTurnSettings).
static tempstr GetBaseUrl() {
    tempstr path(algo::DirFileJoin(getenv(algo_lib::dev_envvar_HOME), ".claude/settings.json"));
    tempstr text(algo::FileQ(path) ? tempstr(algo::FileToString(path, algo::FileFlags())) : tempstr());
    lib_json::FParser parser;
    bool whole = lib_json::JsonParse(parser, text) && lib_json::JsonParse(parser, algo::strptr());
    lib_json::FNode *env = whole && parser.root_node ? lib_json::node_Find(parser.root_node, "env") : NULL;
    return tempstr(env ? lib_json::strptr_Get(env, "ANTHROPIC_BASE_URL") : algo::strptr());
}

// Return the `--settings` json of a turn of SESSION: SESSION.settings, plus
// env.ANTHROPIC_BASE_URL from ~/.claude/settings.json (see GetBaseUrl) when SESSION.settings
// names none, so a session goes through the llt proxy whenever the user's own sessions do.
// Settings that are not a json object fail the turn.
static tempstr GetTurnSettings(lib_llm::FSession &session) {
    lib_json::FParser parser;
    bool whole = lib_json::JsonParse(parser, session.settings) && lib_json::JsonParse(parser, algo::strptr());
    lib_json::FNode *root = whole ? parser.root_node : NULL;
    vrfy(root && root->type == lib_json_FNode_type_object, tempstr() << "lib_llm.badsettings" << Keyval("session", session.session)
         << Keyval("comment", "the settings of the session are no json object"));
    lib_json::FNode *env = lib_json::node_Find(root, "env");
    lib_json::FNode &envnode = env ? *env : lib_json::NewObjectNode(root, "env");
    tempstr url(GetBaseUrl());
    if (url != "" && !lib_json::node_Find(&envnode, "ANTHROPIC_BASE_URL")) {
        lib_json::NewStringNode(&envnode, "ANTHROPIC_BASE_URL", url);
    }
    tempstr ret;
    lib_json::JsonSerialize(root, ret);
    return ret;
}

// Create a session with a fresh uuid and return it.  The caller sets the fields that shape
// its turns (dir, claude, model, settings, ...) before the first StartEval, and when done
// runs StopEval, which kills every process of a turn still in flight, then deletes the
// record with session_Delete, which kills claude's process group alone.
lib_llm::FSession &lib_llm::CreateSession() {
    lib_llm::FSession &session = lib_llm::session_Alloc();
    algo::Uuid uuid(algo::GenerateRandomUuid());
    tempstr id;
    algo::Uuid_Print(uuid, id);
    session.session = id;
    lib_llm::session_XrefMaybe(session);
    return session;
}

// Start the next turn of SESSION as SESSION.proc; return true when it started.  The prompt
// is read from IN_FILE, the answer written to OUT_FILE as claude's json result, claude's
// complaints to ERR_FILE.  A non-empty SCHEMA is the json schema the answer must fit.  The
// first turn names the session (`--session-id`), each later one resumes it (`--resume`).
// Under _db.dry_run the command is printed as `lib_llm.dry_run` and nothing starts.
//
// The process runs in its own process group, so one signal asks claude to stop.  Claude
// Code starts each Bash-tool command in a group of its own; each command inherits claude's
// environment, which carries `LLM_SESSION=<session>`, so the session's processes are those
// whose environment names it (see KillSession).  The command is bash, which sets the mark
// and becomes SESSION.claude, so the pid is claude's.  Task, wake-up and timer tools are
// withheld, since a turn ends with its answer.  Only the command line's settings apply
// (see GetTurnSettings); MCP servers and slash commands are off.
bool lib_llm::StartEval(lib_llm::FSession &session, algo::strptr in_file, algo::strptr out_file, algo::strptr err_file, algo::strptr schema) {
    algo_lib::FProc &proc = session.proc;
    ary_RemoveAll(proc.args);
    ary_Alloc(proc.args) = "bash";
    ary_Alloc(proc.args) = "-c";
    ary_Alloc(proc.args) = "cd \"$0\" && export LLM_SESSION=\"$1\" && claude=\"$2\" && shift 2 && exec \"$claude\" \"$@\"";
    ary_Alloc(proc.args) = session.dir;
    ary_Alloc(proc.args) = session.session;
    ary_Alloc(proc.args) = session.claude;
    ary_Alloc(proc.args) = "-p";
    ary_Alloc(proc.args) = "--output-format";
    ary_Alloc(proc.args) = "json";
    ary_Alloc(proc.args) = session.n_turn == 0 ? "--session-id" : "--resume";
    ary_Alloc(proc.args) = session.session;
    if (session.model != "") {
        ary_Alloc(proc.args) = "--model";
        ary_Alloc(proc.args) = session.model;
    }
    ary_Alloc(proc.args) = "--permission-mode";
    ary_Alloc(proc.args) = session.permission_mode;
    if (session.tools != "") {
        ary_Alloc(proc.args) = "--tools";
        ary_Alloc(proc.args) = session.tools;
    }
    if (session.add_dir != "") {
        ary_Alloc(proc.args) = "--add-dir";
        ary_Alloc(proc.args) = session.add_dir;
    }
    ary_Alloc(proc.args) = "--setting-sources";
    ary_Alloc(proc.args) = "";
    ary_Alloc(proc.args) = "--strict-mcp-config";
    ary_Alloc(proc.args) = "--disable-slash-commands";
    ary_Alloc(proc.args) = "--disallowedTools";
    ary_Alloc(proc.args) = "TaskCreate,TaskGet,TaskUpdate,TaskList,TodoWrite,Monitor,ScheduleWakeup,CronCreate,CronDelete,CronList";
    ary_Alloc(proc.args) = "--settings";
    ary_Alloc(proc.args) = GetTurnSettings(session);
    if (schema != "") {
        ary_Alloc(proc.args) = "--json-schema";
        ary_Alloc(proc.args) = schema;
    }
    proc.fstdin = tempstr() << "<" << in_file;
    proc.fstdout = tempstr() << ">" << out_file;
    proc.fstderr = tempstr() << ">" << err_file;
    proc.pgroup = true;
    bool dry_run = lib_llm::_db.dry_run;
    if (dry_run) {
        prlog("lib_llm.dry_run  cmd:" << algo_lib::ProcToCmdline(proc));
    }
    bool ret = !dry_run && algo_lib::ProcStart(proc) == 0 && proc.pid > 0;
    // a fork that failed leaves pid -1, which ProcReapQ reads as running and ProcStart as busy
    if (proc.pid < 0) {
        proc.pid = 0;
    }
    if (ret) {
        session.n_turn++;
    }
    return ret;
}

// Send SIG to process group PGID, and to nobody when PGID is not a group id, since 0 would
// name the caller's own group.
void lib_llm::SignalGroup(int pgid, int sig) {
    if (pgid > 0) {
        kill(-pgid, sig);
    }
}

// True when process PID runs with MARK, a `name=value` entry, in its environment.  A gone
// or unreadable process reads as unmarked.
static bool MarkedQ(int pid, algo::strptr mark) {
    tempstr env(algo_lib::GetProcEnviron(pid));
    bool ret = false;
    ind_beg(algo::Sep_curs, entry, env, '\0') {
        ret = ret || entry == mark;
    }ind_end;
    return ret;
}

// SIGKILL every process but the caller that runs with MARK in its environment (see
// MarkedQ) and return how many.  An exited process awaiting reaping reads as unmarked.
static int KillMarked(algo::strptr mark) {
    int ret = 0;
    int self = getpid();
    algo::U32Ary pid_ary;
    algo_lib::ListProcPid(pid_ary);
    ind_beg(algo::U32Ary_ary_curs, pid, pid_ary) {
        if (int(pid) != self && MarkedQ(int(pid), mark)) {
            kill(int(pid), SIGKILL);
            ret++;
        }
    }ind_end;
    return ret;
}

// SIGKILL every process of session SESSION: claude and each command it started, wherever
// claude put it (see StartEval).  The mark in a process's environment survives its parent,
// so the call reaches the commands of a session whose owner died, by id alone.  It returns
// once no process carries the mark, or after a second, so a lock a killed command held is
// free.  A kill that found a process logs `lib_llm.kill`.  An empty SESSION kills nobody,
// and neither does a call under _db.dry_run, which prints the session it would kill.
void lib_llm::KillSession(algo::strptr session) {
    tempstr mark(tempstr() << "LLM_SESSION=" << session);
    if (session != "" && lib_llm::_db.dry_run) {
        prlog("lib_llm.dry_run  kill:"<<mark);
    } else if (session != "") {
        int n_kill = KillMarked(mark);
        int n_live = n_kill;
        for (int i = 0; n_live > 0 && i < 100; i++) {
            algo::SleepMsec(10);
            n_live = KillMarked(mark);
        }
        if (n_kill > 0) {
            prlog("lib_llm.kill"<<Keyval("session",session)<<Keyval("n_live",n_live));
        }
    }
}

// End the turn of SESSION and everything it started.  A claude still running is asked to
// stop through its process group and given ten seconds; then every process of the session
// is killed (see KillSession), since a command can outlive claude, and SESSION.proc is
// reaped.  Call it after a turn ends by itself too: it clears what the turn left behind.
// A session that started no turn has nothing to kill.
void lib_llm::StopEval(lib_llm::FSession &session) {
    algo_lib::FProc &proc = session.proc;
    bool reaped = algo_lib::ProcReapQ(proc);
    if (!reaped) {
        lib_llm::SignalGroup(proc.pid, SIGTERM);
    }
    for (int i = 0; !reaped && i < 40; i++) {
        algo::SleepMsec(250);
        reaped = algo_lib::ProcReapQ(proc);
    }
    if (session.n_turn > 0) {
        lib_llm::KillSession(session.session);
    }
    algo_lib::ProcKill(proc);
}

// Return MODEL_LIST with the models of a claude answer's `modelUsage` USAGE (NULL: none)
// added once each, the ones whose name holds MODEL first: the session's own model, then
// its subagents'.
static tempstr GetModelList(algo::strptr model_list, lib_json::FNode *usage, algo::strptr model) {
    tempstr all(model_list);
    if (usage) {
        ind_beg(lib_json::node_c_child_curs, field, *usage) {
            tempstr fenced;
            fenced << "," << all << ",";
            if (algo::FindStr(fenced, tempstr() << "," << field.value << ",") < 0) {
                all << (all == "" ? "" : ",") << field.value;
            }
        }ind_end;
    }
    tempstr ret;
    frep_(pass, 2) {
        ind_beg(algo::Sep_curs, name, all, ',') {
            bool lead = model != "" && algo::FindStr(name, model) >= 0;
            if (name != "" && lead == (pass == 0)) {
                ret << (ret == "" ? "" : ",") << name;
            }
        }ind_end;
    }
    return ret;
}

// True when claude answer ROOT (NULL: none) says the API refused the turn: an error whose
// terminal reason is `api_error`, with no status (a missing login or unreachable network)
// or one the prompt plays no part in: 401 or 403 (login), 429 (rate limit), 500 and above
// (outage).  Any other status, such as 400 for a prompt past the context window, would
// refuse the same prompt again.
static bool RefusedQ(lib_json::FNode *root) {
    bool api = root && lib_json::strptr_Get(root, "is_error") == "1" && lib_json::strptr_Get(root, "terminal_reason") == "api_error";
    int status = api ? algo::ParseI32(lib_json::strptr_Get(root, "api_error_status"), 0) : 0;
    return api && (status == 0 || status == 401 || status == 403 || status == 429 || status >= 500);
}

// Read the answer of SESSION's last turn from OUT_FILE, where StartEval had claude write
// it.  SESSION.subtype gets the answer's `subtype` (`success`, or why not; empty when the
// file holds no whole answer), SESSION.answer its `structured_output` as one line of json,
// or its `result` text when the turn had no schema, SESSION.is_error whether the answer is
// an error (claude answers an API error with subtype `success`), and SESSION.refused whether
// the API refused the turn (see RefusedQ).  Claude answers a resumed session with the totals
// of the whole session, its earlier turns included, so an answer that names its cost sets
// SESSION's dollars and the tokens of every model, subagents included.  Its models join
// SESSION.model_list.  A cut answer, or one with no cost, leaves the totals as they were.
void lib_llm::FinishEval(lib_llm::FSession &session, algo::strptr out_file) {
    tempstr text(algo::FileQ(out_file) ? tempstr(algo::FileToString(out_file, algo::FileFlags())) : tempstr());
    lib_json::FParser parser;
    bool whole = lib_json::JsonParse(parser, text) && lib_json::JsonParse(parser, algo::strptr());
    lib_json::FNode *root = whole && parser.root_node && parser.root_node->type == lib_json_FNode_type_object ? parser.root_node : NULL;
    lib_json::FNode *usage = root ? lib_json::node_Find(root, "modelUsage") : NULL;
    lib_json::FNode *output = root ? lib_json::node_Find(root, "structured_output") : NULL;
    tempstr answer;
    if (output) {
        lib_json::JsonSerialize(output, answer);
    } else if (root) {
        answer = lib_json::strptr_Get(root, "result");
    }
    session.subtype = root ? lib_json::strptr_Get(root, "subtype") : algo::strptr();
    session.answer = answer;
    session.is_error = root && lib_json::strptr_Get(root, "is_error") == "1";
    session.refused = RefusedQ(root);
    session.model_list = GetModelList(session.model_list, usage, session.model);
    tempstr cost(root ? lib_json::strptr_Get(root, "total_cost_usd") : algo::strptr());
    if (cost != "") {
        session.cost = strtod(Zeroterm(cost), NULL);
        session.n_input = 0;
        session.n_output = 0;
        session.n_cache_read = 0;
        session.n_cache_write = 0;
    }
    if (usage && cost != "") {
        ind_beg(lib_json::node_c_child_curs, field, *usage) {
            lib_json::FNode *model = c_child_N(field) == 1 ? c_child_Find(field, 0) : NULL;
            session.n_input += algo::ParseI64(lib_json::strptr_Get(model, "inputTokens"), 0);
            session.n_output += algo::ParseI64(lib_json::strptr_Get(model, "outputTokens"), 0);
            session.n_cache_read += algo::ParseI64(lib_json::strptr_Get(model, "cacheReadInputTokens"), 0);
            session.n_cache_write += algo::ParseI64(lib_json::strptr_Get(model, "cacheCreationInputTokens"), 0);
        }ind_end;
    }
}

// Run one turn of SESSION to its end: ask PROMPT, with the answer fitting SCHEMA when it is
// not empty, and wait up to SECS seconds; a turn past them is stopped.  The turn's files
// are STEM.prompt, STEM.json (claude's answer) and STEM.err.  The answer and its cost are
// on SESSION afterwards (see FinishEval); the turn answered when SESSION.subtype is
// `success` and SESSION.is_error is false.
// For a caller that does nothing else meanwhile; a caller with its own loop calls
// StartEval, reaps SESSION.proc, then StopEval and FinishEval.
void lib_llm::Eval(lib_llm::FSession &session, algo::strptr prompt, algo::strptr schema, int secs, algo::strptr stem) {
    tempstr in_file(tempstr() << stem << ".prompt");
    tempstr out_file(tempstr() << stem << ".json");
    tempstr err_file(tempstr() << stem << ".err");
    algo::StringToFile(prompt, in_file);
    algo::DeleteFile(out_file);
    bool started = lib_llm::StartEval(session, in_file, out_file, err_file, schema);
    algo::UnTime begin = algo::CurrUnTime();
    bool reaped = !started || algo_lib::ProcReapQ(session.proc);
    while (!reaped && algo::ToSecs(algo::CurrUnTime() - begin) <= secs) {
        algo::SleepMsec(250);
        reaped = algo_lib::ProcReapQ(session.proc);
    }
    lib_llm::StopEval(session);
    lib_llm::FinishEval(session, out_file);
}
