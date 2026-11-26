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

// Return the name of the program that runs this library, the last component of its
// argv[0], which a turn's environment carries as LLM_TOOL, so a hook can tell which
// tool started the session (review, for one) from a person's own session.
static tempstr GetTool() {
    char **argv = algo_lib::_db.argv;
    return tempstr(argv && argv[0] ? algo::Pathcomp(argv[0], "/RR") : strptr("lib_llm"));
}

// Return the text of ~/.claude/settings.json, empty when the file is missing.
static tempstr GetUserSettings() {
    tempstr path(algo::DirFileJoin(getenv(algo_lib::dev_envvar_HOME), ".claude/settings.json"));
    return algo::FileQ(path) ? tempstr(algo::FileToString(path, algo::FileFlags())) : tempstr();
}

// Return the url that the user settings TEXT give as env.ANTHROPIC_BASE_URL, empty when
// they name none.  `llt -install -proxy` writes it there to route Claude Code through the
// llt proxy.  A turn reads only the settings of its command line, so the turn carries the
// url itself (see GetTurnSettings).
static tempstr GetBaseUrl(strptr text) {
    lib_json::FParser parser;
    bool whole = lib_json::JsonParse(parser, text) && lib_json::JsonParse(parser, algo::strptr());
    lib_json::FNode *env = whole && parser.root_node ? lib_json::node_Find(parser.root_node, "env") : NULL;
    return tempstr(env ? lib_json::strptr_Get(env, "ANTHROPIC_BASE_URL") : algo::strptr());
}

// Return the hooks object of the async hooks that the user settings TEXT hold, one group
// per hook with its event's matcher, or an empty string when they hold none.  A person
// marks a hook async when it observes a turn and decides nothing in it, such as a recorder
// of the person's sessions, which then sees the sessions this library runs as well; a hook
// that may block or answer stays out.  `claude -p` ends when it answers and kills an async
// hook still running, so FinishEval runs the async Stop hooks once more (RunStopHooks).
static tempstr GetAsyncHooks(strptr text) {
    lib_json::FParser parser;
    bool whole = lib_json::JsonParse(parser, text) && lib_json::JsonParse(parser, algo::strptr());
    lib_json::FNode *hooks = whole && parser.root_node ? lib_json::node_Find(parser.root_node, "hooks") : NULL;
    cstring ret;
    if (hooks && hooks->type == lib_json_FNode_type_object) {
        ind_beg(lib_json::node_c_child_curs, event, *hooks) if (c_child_N(event) == 1) {
            cstring groups;
            lib_json::FNode &list = *c_child_Find(event, 0);
            if (list.type == lib_json_FNode_type_array) {
                ind_beg(lib_json::node_c_child_curs, group, list) {
                    lib_json::FNode *ghooks = lib_json::node_Find(&group, "hooks");
                    strptr matcher(lib_json::strptr_Get(&group, "matcher"));
                    if (ghooks && ghooks->type == lib_json_FNode_type_array) {
                        ind_beg(lib_json::node_c_child_curs, hook, *ghooks) {
                            strptr async(lib_json::strptr_Get(&hook, "async"));
                            if (async == "1" || async == "true") {
                                groups << (groups != "" ? "," : "") << "{";
                                if (matcher != "") {
                                    groups << "\"matcher\":";
                                    lib_json::JsonSerializeString(matcher, groups);
                                    groups << ",";
                                }
                                groups << "\"hooks\":[";
                                lib_json::JsonSerialize(&hook, groups);
                                groups << "]}";
                            }
                        }ind_end;
                    }
                }ind_end;
            }
            if (groups != "") {
                ret << (ret != "" ? "," : "");
                lib_json::JsonSerializeString(event.value, ret);
                ret << ":[" << groups << "]";
            }
        }ind_end;
    }
    return ret != "" ? tempstr() << "{" << ret << "}" : tempstr();
}

// Return whether a turn of SESSION gets the person's async hooks: SESSION.settings hold
// no hooks of their own and do not disable them.  Settings that are no json object get none.
static bool CopyHooksQ(lib_llm::FSession &session) {
    lib_json::FParser parser;
    bool whole = lib_json::JsonParse(parser, session.settings) && lib_json::JsonParse(parser, algo::strptr());
    lib_json::FNode *root = whole ? parser.root_node : NULL;
    strptr off(root ? lib_json::strptr_Get(root, "disableAllHooks") : strptr());
    return root && root->type == lib_json_FNode_type_object && !lib_json::node_Find(root, "hooks") && off != "1" && off != "true";
}

// Return the `--settings` json of a turn of SESSION: SESSION.settings, plus from
// ~/.claude/settings.json env.ANTHROPIC_BASE_URL (see GetBaseUrl) when SESSION.settings
// names none, so a session goes through the llt proxy whenever the user's own sessions do,
// and the user's async hooks (see GetAsyncHooks) when SESSION.settings holds no hooks and
// does not disable them.  Settings that are not a json object fail the turn.
static tempstr GetTurnSettings(lib_llm::FSession &session) {
    lib_json::FParser parser;
    bool whole = lib_json::JsonParse(parser, session.settings) && lib_json::JsonParse(parser, algo::strptr());
    lib_json::FNode *root = whole ? parser.root_node : NULL;
    vrfy(root && root->type == lib_json_FNode_type_object, tempstr() << "lib_llm.badsettings" << Keyval("session", session.session)
         << Keyval("comment", "the settings of the session are no json object"));
    tempstr user(GetUserSettings());
    lib_json::FNode *env = lib_json::node_Find(root, "env");
    lib_json::FNode &envnode = env ? *env : lib_json::NewObjectNode(root, "env");
    tempstr url(GetBaseUrl(user));
    if (url != "" && !lib_json::node_Find(&envnode, "ANTHROPIC_BASE_URL")) {
        lib_json::NewStringNode(&envnode, "ANTHROPIC_BASE_URL", url);
    }
    tempstr hooks(CopyHooksQ(session) ? GetAsyncHooks(user) : tempstr());
    tempstr ret;
    lib_json::JsonSerialize(root, ret);
    // the root is a json object, so its text ends in its closing brace
    if (hooks != "" && ch_N(ret) >= 2) {
        strptr body(algo::FirstN(strptr(ret), ch_N(ret) - 1));
        bool empty = algo::Trimmed(algo::RestFrom(body, 1)) == "";
        tempstr out;
        out << body << (empty ? "" : ",") << "\"hooks\":" << hooks << "}";
        return out;
    }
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
// whose environment names it (see KillSession).  The environment also carries
// `LLM_TOOL=<program>` (see GetTool), which a hook reads.  The command is bash, which sets
// the mark and becomes SESSION.claude, so the pid is claude's.  Task, wake-up and timer tools are
// withheld, since a turn ends with its answer.  Only the command line's settings apply
// (see GetTurnSettings); MCP servers and slash commands are off.
bool lib_llm::StartEval(lib_llm::FSession &session, algo::strptr in_file, algo::strptr out_file, algo::strptr err_file, algo::strptr schema) {
    algo_lib::FProc &proc = session.proc;
    ary_RemoveAll(proc.args);
    ary_Alloc(proc.args) = "bash";
    ary_Alloc(proc.args) = "-c";
    ary_Alloc(proc.args) = "cd \"$0\" && export LLM_SESSION=\"$1\" LLM_TOOL=\"$2\" && claude=\"$3\" && shift 3 && exec \"$claude\" \"$@\"";
    ary_Alloc(proc.args) = session.dir;
    ary_Alloc(proc.args) = session.session;
    ary_Alloc(proc.args) = GetTool();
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

// Run once more, after SESSION's turn ended, each async Stop hook of the user settings,
// with the hook input Claude Code gives (session_id, transcript_path, cwd,
// hook_event_name).  Each runs detached, in a session of its own, and lives up to its own
// `timeout` in seconds, or 600 when it names none; the turn's caller waits for none, as
// Claude Code waits for no async hook.  `claude -p` kills an async hook still running when
// it exits, which loses what the hook of the turn's end records; a hook marked async
// observes, so a second run of it is harmless.  The transcript path is
// Claude Code's: the session's directory with every character but a letter or digit made
// '-', under ~/.claude/projects.  A hook runs in the session's directory with
// CLAUDE_PROJECT_DIR set to it, and LLM_SESSION and LLM_TOOL as the turn has them.  A session whose transcript is missing, or that gets no
// copied hooks (see CopyHooksQ), runs none.
static void RunStopHooks(lib_llm::FSession &session) {
    lib_json::FParser parser;
    tempstr text(GetUserSettings());
    bool whole = lib_json::JsonParse(parser, text) && lib_json::JsonParse(parser, algo::strptr());
    lib_json::FNode *hooks = whole && parser.root_node ? lib_json::node_Find(parser.root_node, "hooks") : NULL;
    lib_json::FNode *stop = hooks ? lib_json::node_Find(hooks, "Stop") : NULL;
    tempstr dir(algo::GetFullPath(session.dir != "" ? strptr(session.dir) : strptr(algo::GetCurDir())));
    tempstr project;
    for (int i = 0; i < ch_N(dir); i++) {
        char c = dir.ch_elems[i];
        project << (((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) ? c : '-');
    }
    tempstr transcript(algo::DirFileJoin(getenv(algo_lib::dev_envvar_HOME), tempstr() << ".claude/projects/" << project << "/" << session.session << ".jsonl"));
    if (CopyHooksQ(session) && stop && stop->type == lib_json_FNode_type_array && algo::FileQ(transcript)) {
        tempstr input;
        input << "{\"session_id\":";
        lib_json::JsonSerializeString(session.session, input);
        input << ",\"transcript_path\":";
        lib_json::JsonSerializeString(transcript, input);
        input << ",\"cwd\":";
        lib_json::JsonSerializeString(dir, input);
        input << ",\"hook_event_name\":\"Stop\"}";
        ind_beg(lib_json::node_c_child_curs, group, *stop) {
            lib_json::FNode *ghooks = lib_json::node_Find(&group, "hooks");
            if (ghooks && ghooks->type == lib_json_FNode_type_array) {
                ind_beg(lib_json::node_c_child_curs, hook, *ghooks) {
                    strptr async(lib_json::strptr_Get(&hook, "async"));
                    strptr cmd(lib_json::strptr_Get(&hook, "command"));
                    if ((async == "1" || async == "true") && cmd != "") {
                        i64 secs = algo::ParseI64(lib_json::strptr_Get(&hook, "timeout"), 0);
                        // in the session's directory, with the project directory Claude Code
                        // sets; the input names no secret, so it may pass on the command line
                        tempstr run;
                        run << "cd " << algo::strptr_ToBash(dir) << " && CLAUDE_PROJECT_DIR=" << algo::strptr_ToBash(dir)
                            << " LLM_SESSION=" << algo::strptr_ToBash(session.session) << " LLM_TOOL=" << algo::strptr_ToBash(GetTool())
                            << " timeout " << (secs > 0 ? secs : i64(600)) << " bash -c " << algo::strptr_ToBash(cmd)
                            << " <<< " << algo::strptr_ToBash(input);
                        algo::SysCmd(tempstr() << "setsid -f bash -c " << algo::strptr_ToBash(run) << " </dev/null >/dev/null 2>&1",
                                     algo::FailokQ(true), algo::DryrunQ(false));
                    }
                }ind_end;
            }
        }ind_end;
    }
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
// First, the person's async Stop hooks run once more (RunStopHooks).
void lib_llm::FinishEval(lib_llm::FSession &session, algo::strptr out_file) {
    RunStopHooks(session);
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
