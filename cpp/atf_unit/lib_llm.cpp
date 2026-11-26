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
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Source: cpp/atf_unit/lib_llm.cpp
//
// Tests of lib_llm, the model session: each runs a session's turns on a stub claude that
// records its arguments and answers in the shape of `claude -p --output-format json`.

#include "include/algo.h"
#include "include/atf_unit.h"
#include "include/lib_llm.h"
#include <sys/resource.h>
#include <sys/stat.h>

// The claude of the test: it records its arguments, one per line, and its LLM_SESSION mark
// under $HOME, numbered by turn, reads its prompt, and answers with a result named for the
// turn, two models, and a structured_output when it got a schema.  As claude does, it
// answers the totals of the whole session: turn N, from 0, reports N+1 quarter dollars and
// N+1 times one turn's tokens.  While $HOME/error exists it answers as claude does when
// logged out: subtype success, is_error, and no cost.
static strptr GetStubClaude() {
    return R"(#!/bin/bash
    n=$(ls $HOME/args.* 2>/dev/null | wc -l)
    printf '%s\n' "$@" > $HOME/args.$n
    echo "$LLM_SESSION" > $HOME/mark.$n
    cat > /dev/null
    if [ -e $HOME/error ]; then
        echo '{"type":"result","subtype":"success","is_error":true,"terminal_reason":"api_error","api_error_status":null,"result":"Not logged in"}'
        exit 0
    fi
    out=''
    case " $* " in *" --json-schema "*) out='"structured_output":{"ok":true},' ;; esac
    k=$((n+1))
    usd=$(awk "BEGIN {print $k/4}")
    echo '{"type":"result","subtype":"success","is_error":false,'$out'"result":"turn'$n'","total_cost_usd":'$usd',"modelUsage":{"claude-haiku-x":{"inputTokens":'$((10*k))',"outputTokens":'$((2*k))',"cacheReadInputTokens":'$((3*k))',"cacheCreationInputTokens":'$((4*k))'},"claude-opus-x":{"inputTokens":'$k',"outputTokens":'$k',"cacheReadInputTokens":0,"cacheCreationInputTokens":0}}}'
)";
}

// Run two turns of a session on the stub claude, and check what each turn ran and read:
// 1. Point HOME at temp/atf_unit/lib_llm, whose .claude/settings.json routes Claude Code
//    to a proxy at http://127.0.0.1:9 and holds an async Stop hook that records its input and
//    a blocking one, and create a session on model opus that runs the
//    stub.  Check that the session's id is a uuid the index finds.
// 2. Ask one turn with no schema.  Check that it answered `turn0`, ran with
//    `--session-id <id>`, carried the proxy url in its --settings env, the async hook
//    alone in its --settings hooks, and the session's mark in its environment.  Check that
//    the async Stop hook ran after the turn with the session id and transcript path, and
//    the blocking one did not.
// 3. Give the session settings that name another url, and ask a turn with a schema.  Check
//    that it ran with `--resume <id>` and that url only, and that the answer is the
//    structured_output.
// 4. Check that the totals are those of the last answer, counted once: two turns, half a
//    dollar, the tokens of both models of both turns, and the models with the session's
//    own first.
// 5. Have the stub answer as claude does when logged out, and ask a turn.  Check that the
//    session reads the answer as an error the API refused, though its subtype is success,
//    and that the answer, which names no cost, leaves the totals as they were.
// 6. Ask a turn while the process limit makes the fork fail.  Check that the turn returns at
//    once and leaves no pid behind, and that the next turn, with the limit restored, answers.
// 7. Delete the session and restore HOME.
void atf_unit::unittest_lib_llm_Eval() {
    tempstr home(getenv(algo_lib::dev_envvar_HOME));
    tempstr dir(algo::DirFileJoin(algo::GetCurDir(), "temp/atf_unit/lib_llm"));
    algo::RemDirRecurse(dir, true);
    algo::CreateDirRecurse(tempstr() << dir << "/.claude");
    algo::StringToFile("{\"env\":{\"ANTHROPIC_BASE_URL\":\"http://127.0.0.1:9\"},\"hooks\":{\"Stop\":[{\"hooks\":["
                       "{\"type\":\"command\",\"command\":\"cat >$HOME/recorder.in\",\"async\":true},"
                       "{\"type\":\"command\",\"command\":\"touch $HOME/blocker.ran\"}]}]}}\n", tempstr() << dir << "/.claude/settings.json");
    tempstr stub(algo::DirFileJoin(dir, "claude"));
    algo::StringToFile(GetStubClaude(), stub);
    chmod(Zeroterm(stub), 0755);
    setenv(algo_lib::dev_envvar_HOME, Zeroterm(dir), 1);
    lib_llm::FSession &session = lib_llm::CreateSession();
    session.dir = dir;
    session.claude = stub;
    session.model = "opus";
    vrfy_(ch_N(session.session) == 36);
    vrfy_(lib_llm::ind_session_Find(session.session) == &session);
    // the transcript claude -p writes, which the hooks rerun after a turn need
    tempstr project;
    tempstr full(algo::GetFullPath(dir));
    for (int i = 0; i < ch_N(full); i++) {
        char c = full.ch_elems[i];
        project << (((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) ? c : '-');
    }
    tempstr transcript(tempstr() << dir << "/.claude/projects/" << project << "/" << session.session << ".jsonl");
    algo::CreateDirRecurse(algo::GetDirName(transcript));
    algo::StringToFile("{}\n", transcript);
    lib_llm::Eval(session, "first question", "", 30, tempstr() << dir << "/turn0");
    tempstr args0(algo::FileToString(tempstr() << dir << "/args.0", algo::FileFlags()));
    vrfy_(session.subtype == "success");
    vrfy_(session.answer == "turn0");
    vrfy_(algo::FindStr(args0, tempstr() << "--session-id\n" << session.session << "\n") >= 0);
    vrfy_(algo::FindStr(args0, "\"ANTHROPIC_BASE_URL\":\"http://127.0.0.1:9\"") >= 0);
    vrfy_(algo::FindStr(args0, "\"hooks\":{\"Stop\":[{\"hooks\":[{\"type\":\"command\",\"command\":\"cat >$HOME/recorder.in\",\"async\":true}]}]}") >= 0);
    vrfy_(algo::FindStr(args0, "blocker") < 0);
    // the rerun runs detached, so wait up to 10 seconds for its input to land
    tempstr recorded;
    for (int i = 0; i < 100 && algo::FindStr(recorded, "hook_event_name") < 0; i++) {
        usleep(100000);
        recorded = algo::FileQ(tempstr() << dir << "/recorder.in") ? tempstr(algo::FileToString(tempstr() << dir << "/recorder.in", algo::FileFlags())) : tempstr();
    }
    vrfy_(algo::FindStr(recorded, tempstr() << "\"session_id\":\"" << session.session << "\"") >= 0);
    vrfy_(algo::FindStr(recorded, transcript) >= 0);
    vrfy_(!algo::FileQ(tempstr() << dir << "/blocker.ran"));
    vrfy_(algo::Trimmed(algo::FileToString(tempstr() << dir << "/mark.0", algo::FileFlags())) == session.session);
    session.settings = "{\"env\":{\"ANTHROPIC_BASE_URL\":\"http://other\"}}";
    lib_llm::Eval(session, "second question", "{\"type\":\"object\"}", 30, tempstr() << dir << "/turn1");
    tempstr args1(algo::FileToString(tempstr() << dir << "/args.1", algo::FileFlags()));
    vrfy_(algo::FindStr(args1, tempstr() << "--resume\n" << session.session << "\n") >= 0);
    vrfy_(algo::FindStr(args1, "http://other") >= 0);
    vrfy_(algo::FindStr(args1, "127.0.0.1:9") < 0);
    vrfy_(session.answer == "{\"ok\":true}");
    vrfy_(session.n_turn == 2);
    vrfy_(session.cost == 0.5);
    vrfy_(session.n_input == 22 && session.n_output == 6 && session.n_cache_read == 6 && session.n_cache_write == 8);
    vrfy_(session.model_list == "claude-opus-x,claude-haiku-x");
    algo::StringToFile("", tempstr() << dir << "/error");
    lib_llm::Eval(session, "third question", "", 30, tempstr() << dir << "/turn2");
    vrfy_(session.subtype == "success" && session.is_error && session.refused);
    vrfy_(session.cost == 0.5 && session.n_input == 22);
    algo::DeleteFile(tempstr() << dir << "/error");
    // a process limit of 0 fails every fork of an account that runs a process (root excepted)
    struct rlimit nproc;
    vrfy_(getrlimit(RLIMIT_NPROC, &nproc) == 0);
    struct rlimit none = nproc;
    none.rlim_cur = 0;
    vrfy_(setrlimit(RLIMIT_NPROC, &none) == 0);
    algo::UnTime begin = algo::CurrUnTime();
    lib_llm::Eval(session, "fourth question", "", 30, tempstr() << dir << "/turn3");
    double secs = algo::ToSecs(algo::CurrUnTime() - begin);
    vrfy_(setrlimit(RLIMIT_NPROC, &nproc) == 0);
    vrfy_(session.proc.pid == 0);
    vrfy_(secs < 5);
    lib_llm::Eval(session, "fifth question", "", 30, tempstr() << dir << "/turn4");
    vrfy_(session.subtype == "success" && !session.is_error);
    lib_llm::session_Delete(session);
    setenv(algo_lib::dev_envvar_HOME, Zeroterm(home), 1);
}
