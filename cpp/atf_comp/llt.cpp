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
// Target: atf_comp (exe) -- Component test runner: spawn processes and diff the log against a reference
// Exceptions: yes
// Source: cpp/atf_comp/llt.cpp
//
// Tests of llt: what it charges for an api request.
//

#include "include/algo.h"
#include "include/atf_comp.h"
#include "include/lib_json.h"

#include <signal.h>


// Price a transcript that holds one or more requests per pricing lookup, and
// check what each model is charged:
// 1. Copy test/llt/price.jsonl into a scratch HOME as the one session
//    there, and run llt -analyze.
// 2. Check that Haiku 5.5 charges a prompt of 50K tokens the low rates and one
//    of 150K cache reads the rates over 100K.
// 3. Check that Opus 5.5 charges fast mode at its own rates, halved by the
//    batch tier.
// 4. Check that Opus 5 adds a tenth for US-only inference, charges 5m and 1h
//    cache writes at their own rates, and a cent per web search.
// 5. Check that a dated id and its alias share one row, and a repeated request
//    id is counted once.
// 6. Check that an unknown service tier, model or server tool leaves its
//    request's dollars at zero and its model priced:N.
// 7. Check that a cache write with no TTL is charged at the 1h rate.
void atf_comp::comptest_llt_Price() {
    algo::CreateDirRecurse(atf_comp::TempPath("home/.claude/projects/-t"));
    algo::StringToFile(algo::FileToString("test/llt/price.jsonl", algo::FileFlags()), atf_comp::TempPath("home/.claude/projects/-t/00000000-0000-0000-0000-000000000001.jsonl"));
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/home");
    tempstr out = atf_comp::ProcEval("$topdir/$bindir/llt -analyze -repo:$tempdir/repo");
    ind_beg(algo::Line_curs, line, out) {
        report::llt_model row;
        if (report::llt_model_ReadStrptrMaybe(row, line)) {
            tempstr value;
            value << "n_request:" << row.n_request << " usd:" << row.usd << " priced:" << (row.priced ? "Y" : "N");
            atf_comp::Check(row.model, value);
        }
    }ind_end;
}

// Return the text of the journal file under the directory DIR, which holds a
// folder per day, or an empty string when DIR holds none.
static tempstr ReadJournalFile(strptr dir) {
    tempstr ret;
    tempstr day_pattern;
    day_pattern << dir << "/*";
    ind_beg(algo::Dir_curs, day, day_pattern) {
        tempstr pattern;
        pattern << day.pathname << "/*.json";
        ind_beg(algo::Dir_curs, entry, pattern) {
            ret = algo::FileToString(entry.pathname, algo::FileFlags());
        }ind_end;
    }ind_end;
    return ret;
}

// Start llt with ARGS and -port:0 -v, read the port it reports binding,
// and return the running process.  The listen line stays out of the log, since
// the port differs between runs.  The port lands in the variable VAR.
atf_comp::FProc &atf_comp::StartListener(strptr args, strptr var) {
    atf_comp::FProc &proc = atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt " << args << " -port:0 -v");
    atf_comp::ProcQuiet(proc, true);
    tempstr listen = atf_comp::ProcRead(proc, "llt.listen");
    algo::Tuple tuple;
    ind_beg(algo::Line_curs, line, listen) {
        if (algo::FindStr(line, "llt.listen") >= 0) {
            algo::Tuple_ReadStrptrMaybe(tuple, algo::RestFrom(line, algo::FindStr(line, "llt.listen")));
        }
    }ind_end;
    algo_lib::Set(atf_comp::_db.R, var, algo::attr_GetString(tuple, "port"));
    return proc;
}

// Make the repo REPO, a directory under the test's scratch directory, send
// every call to MODEL to the server URL: append an lltdb.model tuple to the
// repo's config.  URL may name variables, such as $replay_port.
static void SetServer(strptr repo, strptr model, strptr url) {
    tempstr dir(atf_comp::TempPath(repo));
    algo::CreateDirRecurse(dir);
    tempstr path(algo::DirFileJoin(dir, "config"));
    tempstr text(algo::FileQ(path) ? algo::FileToString(path, algo::FileFlags()) : tempstr());
    text << "lltdb.model" << Keyval("model", model) << Keyval("url", atf_comp::Subst(url)) << "\n";
    algo::StringToFile(text, path);
}

// Journal calls that a client makes through llt -proxy, against a
// recorded response; check what reaches the client and the journal, and that
// each call goes to the server of the model it names:
// 1. Start llt -replay, which answers every request with the streamed
//    response that test/llt/call.json holds, and read the port it bound.
// 2. Write the config of the proxy's repo: claude-opus-5-5 and
//    claude-haiku-4-5-20251001 go to the replay port, claude-sonnet-5-5 to a
//    port where nothing listens.  Start llt -proxy on that repo, and run curl,
//    which posts test/llt/request.json, a claude-opus-5-5 call, to the proxy
//    with an x-api-key header.
// 3. Check that curl received the recorded stream byte for byte.
// 4. Read the journal file, and check its status, model, merged usage, charge,
//    cache TTL and next-call costs, that the request body is the one sent, and
//    that the x-api-key header is not in it.
// 5. Post a claude-sonnet-5-5 call, a call to the alias claude-haiku-4-5, and
//    two calls to vendor/x, which lltdb.model lacks.  Check that the first gets
//    502, and the alias and both vendor/x calls get 200 from the server of
//    -model, claude-opus-5-5.
// 6. Run llt with -model:nosuch, and check that it exits 1 naming the model.
// 7. Start a second proxy whose config sends claude-opus-5-5 to a port where
//    nothing listens, send it an OPTIONS request and then a call that names
//    model vendor/model.  Check that the OPTIONS request gets 405 and the call
//    502, and that the call's journal file is named for vendor_model.  Send a
//    request with a 70 KB target and then an OPTIONS request, and check that
//    they get 431 and 405.
// 8. Start a third proxy on a repo whose journal is a regular file, so no
//    journal directory can be made, send it the call, and check that the proxy
//    reports the failed write and still answers the call 502.
// 9. Kill the proxies and llt -replay.  Check that the first proxy printed one
//    llt.model line, for vendor/x and the replay port.
void atf_comp::comptest_llt_Proxy() {
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/call.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    SetServer("repo", "claude-haiku-4-5-20251001", "http://127.0.0.1:$replay_port");
    SetServer("repo", "claude-sonnet-5-5", "http://127.0.0.1:1");
    atf_comp::FProc &proxy = atf_comp::StartListener("-proxy -repo:$tempdir/repo", "$proxy_port");
    atf_comp::ProcWait(atf_comp::ProcStart("curl -sN -o $tempdir/stream -H 'x-api-key: sk-test' -H 'content-type: application/json'"
                                           " -d @$topdir/test/llt/request.json http://127.0.0.1:$proxy_port/v1/messages"));
    lib_json::FParser fixture;
    lib_json::JsonParse(fixture, algo::FileToString("test/llt/call.json", algo::FileFlags()));
    lib_json::JsonParse(fixture, "");
    tempstr stream = algo::FileToString(atf_comp::TempPath("stream"), algo::FileFlags());
    atf_comp::Check("stream", stream == lib_json::strptr_Get(fixture.root_node, "response.body") ? "recorded" : "differs");
    tempstr text = ReadJournalFile(atf_comp::TempPath("repo/journal"));
    lib_json::FParser journal;
    lib_json::JsonParse(journal, text);
    lib_json::JsonParse(journal, "");
    lib_json::FNode *root = journal.root_node;
    atf_comp::Check("status", lib_json::strptr_Get(root, "status"));
    atf_comp::Check("model", lib_json::strptr_Get(root, "model"));
    atf_comp::Check("output_tokens", lib_json::strptr_Get(root, "usage.output_tokens"));
    atf_comp::Check("cache_read_input_tokens", lib_json::strptr_Get(root, "usage.cache_read_input_tokens"));
    atf_comp::Check("priced", lib_json::strptr_Get(root, "charge.priced"));
    atf_comp::Check("usd", lib_json::strptr_Get(root, "charge.usd"));
    atf_comp::Check("ttl", lib_json::strptr_Get(root, "cache.ttl"));
    atf_comp::Check("usd_next_read", lib_json::strptr_Get(root, "cache.usd_next_read"));
    atf_comp::Check("usd_next_write_1h", lib_json::strptr_Get(root, "cache.usd_next_write_1h"));
    atf_comp::Check("request_model", lib_json::strptr_Get(root, "request.body.model"));
    atf_comp::Check("x-api-key", algo::FindStr(text, "sk-test") >= 0 ? "journaled" : "stripped");
    algo::StringToFile("{\"model\":\"claude-sonnet-5-5\"}", atf_comp::TempPath("sonnet.json"));
    algo::StringToFile("{\"model\":\"claude-haiku-4-5\"}", atf_comp::TempPath("alias.json"));
    algo::StringToFile("{\"model\":\"vendor/x\"}", atf_comp::TempPath("vendor_x.json"));
    atf_comp::ProcWait(atf_comp::ProcStart("for f in sonnet alias vendor_x vendor_x; do"
                                           " curl -s -o /dev/null -w \"$$f:%{http_code} \" -d @$tempdir/$$f.json http://127.0.0.1:$proxy_port/v1/messages; done"));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -proxy -model:nosuch -repo:$tempdir/repo -port:0"), 1);
    algo::StringToFile("{\"model\":\"vendor/model\"}", atf_comp::TempPath("vendor.json"));
    SetServer("repo2", "claude-opus-5-5", "http://127.0.0.1:1");
    atf_comp::FProc &down = atf_comp::StartListener("-proxy -repo:$tempdir/repo2", "$down_port");
    atf_comp::ProcWait(atf_comp::ProcStart("curl -s -o /dev/null -w '%{http_code} ' -X OPTIONS http://127.0.0.1:$down_port/v1/messages;"
                                           " curl -s -o /dev/null -w '%{http_code} ' -d @$tempdir/vendor.json http://127.0.0.1:$down_port/v1/messages"));
    atf_comp::ProcWait(atf_comp::ProcStart("ls $tempdir/repo2/journal/* | sed 's/^[0-9.]*-//'"));
    atf_comp::ProcWait(atf_comp::ProcStart("curl -s -o /dev/null -w '%{http_code} ' http://127.0.0.1:$down_port/$$(printf %070000d 0);"
                                           " curl -s -o /dev/null -w '%{http_code} ' -X OPTIONS http://127.0.0.1:$down_port/v1/messages"));
    SetServer("nodir", "claude-opus-5-5", "http://127.0.0.1:1");
    algo::StringToFile("", atf_comp::TempPath("nodir/journal"));
    atf_comp::FProc &nodir = atf_comp::StartListener("-proxy -repo:$tempdir/nodir", "$nodir_port");
    atf_comp::ProcWait(atf_comp::ProcStart("curl -s -o /dev/null -w '%{http_code}' -d @$tempdir/vendor.json http://127.0.0.1:$nodir_port/v1/messages"));
    tempstr fail = atf_comp::ProcRead(nodir, "llt.journal_fail");
    atf_comp::Check("journal_fail", algo::FindStr(fail, "llt.journal_fail") >= 0 ? "reported" : "silent");
    atf_comp::ProcKill(nodir, SIGTERM);
    atf_comp::ProcWait(nodir, -1);
    atf_comp::ProcKill(down, SIGTERM);
    atf_comp::ProcWait(down, -1);
    atf_comp::ProcKill(proxy, SIGTERM);
    tempstr rest(atf_comp::ProcRead(proxy, ""));
    atf_comp::ProcWait(proxy, -1);
    tempstr warning;
    ind_beg(algo::Line_curs, line, rest) {
        if (algo::FindStr(line, "llt.model") >= 0) {
            algo::Tuple tuple;
            algo::Tuple_ReadStrptrMaybe(tuple, algo::RestFrom(line, algo::FindStr(line, "llt.model")));
            warning << (warning != "" ? "," : "") << algo::attr_GetString(tuple, "model") << "@"
                    << (algo::attr_GetString(tuple, "url") == atf_comp::Subst("http://127.0.0.1:$replay_port") ? "replay" : "other");
        }
    }ind_end;
    atf_comp::Check("unknown_model", warning);
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
}

// Return the report.llt_eval row that llt printed in OUT, and check
// the reply text, the lines before the row, under the name TEXT.
static report::llt_eval CheckEval(strptr out) {
    report::llt_eval row;
    tempstr text;
    ind_beg(algo::Line_curs, line, out) {
        if (!report::llt_eval_ReadStrptrMaybe(row, line)) {
            text << line;
        }
    }ind_end;
    atf_comp::Check("text", text);
    atf_comp::Check("segment", tempstr() << ch_N(row.segment) << " hex chars");
    atf_comp::Check("stop_reason", row.stop_reason);
    atf_comp::Check("tokens", tempstr() << "input:" << row.input_tokens << " output:" << row.output_tokens);
    atf_comp::Check("usd", tempstr() << row.usd);
    return row;
}

// Return the report.llt_eval rows in OUT, the output of an llt run.
static algo::StringAry ReadEvalRows(strptr out) {
    algo::StringAry ret;
    ind_beg(algo::Line_curs, line, out) {
        report::llt_eval row;
        if (report::llt_eval_ReadStrptrMaybe(row, line)) {
            algo::ary_Alloc(ret) = line;
        }
    }ind_end;
    return ret;
}

// Return the segment id that ref NAME of the test's repo holds.
static tempstr ReadRef(strptr name) {
    tempstr ret;
    ret << algo::Trimmed(algo::FileToString(atf_comp::TempPath(tempstr() << "repo/ref/" << name), algo::FileFlags()));
    return ret;
}

// Return the text of the journal file of the test's repo that holds NEEDLE,
// the call that sent a turn of that text, or an empty string when none does.
static tempstr ReadJournalWith(strptr needle) {
    tempstr ret;
    tempstr day_pattern;
    day_pattern << atf_comp::TempPath("repo/journal") << "/*";
    ind_beg(algo::Dir_curs, day, day_pattern) {
        tempstr pattern;
        pattern << day.pathname << "/*.json";
        ind_beg(algo::Dir_curs, entry, pattern) {
            tempstr file = algo::FileToString(entry.pathname, algo::FileFlags());
            if (algo::FindStr(file, needle) >= 0) {
                ret = file;
            }
        }ind_end;
    }ind_end;
    return ret;
}

// Set HOME to a scratch directory and git to a scratch repository, so llt's
// HEAD lives in the test's own git dir.
void atf_comp::LltIsolateHome() {
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/home");
    atf_comp::ProcEval("git init -q $tempdir/wt");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_DIR, "$tempdir/wt/.git");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_WORK_TREE, "$tempdir/wt");
}

// Isolate HOME and git as IsolateHome does; start credd with no store, wait
// until it listens, seed it with a test key named anthropic, the credential llt
// sends by default, and return the running credd.  The key is of kind apikey, a key
// of any service: the SDK holds no anthropic credential kind, so a test that names
// that kind fails in the SDK's CI.
static atf_comp::FProc &StartCredd() {
    atf_comp::LltIsolateHome();
    atf_comp::FProc &credd = atf_comp::ProcStart("$topdir/$bindir/credd -nostore -daemon");
    atf_comp::ProcQuiet(credd, true);
    atf_comp::ProcRead(credd, "credd.listen");
    algo::StringToFile("llt-test-key-0001\n", atf_comp::TempPath("key"));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/credd -nostore -seed:anthropic -kind:apikey -src:@$tempdir/key"));
    return credd;
}

// Evaluate two chained turns with llt -eval against a recorded response,
// and then turns under -i, -ref and a ref as the revision; check the segments, the
// refs, and the request the second turn sends:
// 1. Start credd with no store under a scratch HOME, wait until it listens,
//    and seed it with a key named anthropic.
// 2. Start llt -replay, which answers with test/llt/eval.json: a
//    thinking block with a signature, then text in two deltas.
// 3. Run -eval with a new chain.  Check the reply text, that the report row
//    names a 40-character segment, the stop reason, the tokens and the price.
//    Check that the segment's file is in the folder its first byte names.
// 4. Run -eval with the turn in a file and the revision the first segment's 8-char
//    prefix.  Check that the row's parent is the first segment.
// 5. Read the second call's journal file.  Check that the request sends three
//    messages, user, assistant and user, that the assistant message keeps the
//    thinking block's signature, and that the key is not in the file.
// 6. Run -i -ref:main with two lines on stdin; main does not exist yet.
//    Check that each line printed a row, that the first turn continues HEAD
//    and the second continues the first, and that ref main holds the second
//    segment.
// 7. Run -eval -ref:main with no revision.  Check that the turn continues the
//    segment ref main held, and that ref main moved to the new segment.
// 8. Run -eval main with no -ref.  Check that the turn continues ref
//    main, and that ref main did not move.
// 9. Run -eval with a revision no segment has, and check that it fails.
// 10. Run -eval with no revision and no -ref.  Check that the turn continues
//    HEAD, the segment of step 8, and that HEAD moved to the new segment.
// 11. Run -log and -evallog with no revision, -evallog HEAD and -evallog
//    main.  Check that -log starts at HEAD, that the eval log holds the seven
//    turns, each moving HEAD, and that three of them moved main.
// 12. Set evallog_mb to 1, fill the eval log past 1 MB with filler lines, and
//    run -eval:last.  Check that the log shrank under 1 MB, that its first
//    line is a whole filler line, and that its last row is the new turn.
// 13. Kill llt -replay and credd.
void atf_comp::comptest_llt_Eval() {
    atf_comp::FProc &credd = StartCredd();
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/eval.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    tempstr args("-repo:$tempdir/repo -n");
    report::llt_eval first = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:'Say hello' " << args));
    tempstr first_path;
    first_path << "repo/segment/" << algo::FirstN(strptr(first.segment), 2) << "/" << algo::RestFrom(strptr(first.segment), 2) << ".json";
    atf_comp::Check("layout", algo::FileQ(atf_comp::TempPath(first_path)) ? "fanned" : "missing");
    algo::StringToFile("And again", atf_comp::TempPath("turn"));
    algo_lib::Set(atf_comp::_db.R, "$head", algo::FirstN(strptr(first.segment), 8));
    report::llt_eval second = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:@$tempdir/turn $head " << args));
    atf_comp::Check("parent", second.parent == first.segment ? "first" : "other");
    tempstr text(ReadJournalWith("And again"));
    lib_json::FParser journal;
    lib_json::JsonParse(journal, text);
    lib_json::JsonParse(journal, "");
    lib_json::FNode *messages = lib_json::node_GetArray(journal.root_node, "request.body.messages");
    tempstr roles;
    if (messages) {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            roles << lib_json::strptr_Get(&message, "role") << " ";
        }ind_end;
    }
    atf_comp::Check("roles", roles);
    atf_comp::Check("signature", algo::FindStr(text, "c2lnbmF0dXJl") >= 0 ? "kept" : "lost");
    atf_comp::Check("key", algo::FindStr(text, "llt-test-key-0001") >= 0 ? "journaled" : "stripped");
    algo::StringToFile("One\nTwo\n", atf_comp::TempPath("lines"));
    algo::StringAry rows = ReadEvalRows(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -i -ref:main " << args << " < $tempdir/lines"));
    report::llt_eval one;
    report::llt_eval two;
    atf_comp::Check("i.rows", tempstr() << algo::ary_N(rows));
    if (algo::ary_N(rows) == 2) {
        report::llt_eval_ReadStrptrMaybe(one, algo::ary_qFind(rows, 0));
        report::llt_eval_ReadStrptrMaybe(two, algo::ary_qFind(rows, 1));
    }
    atf_comp::Check("i.first_parent", one.parent == second.segment ? "HEAD" : "other");
    atf_comp::Check("i.second_parent", two.parent == one.segment ? "first" : "other");
    atf_comp::Check("i.ref", ReadRef("main") == two.segment ? "second" : "other");
    report::llt_eval ref_turn = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:more -ref:main " << args));
    atf_comp::Check("ref.parent", ref_turn.parent == two.segment ? "ref" : "other");
    atf_comp::Check("ref.moved", ReadRef("main") == ref_turn.segment ? "yes" : "no");
    report::llt_eval head_turn = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:fork main " << args));
    atf_comp::Check("head.parent", head_turn.parent == ref_turn.segment ? "ref" : "other");
    atf_comp::Check("head.moved", ReadRef("main") == ref_turn.segment ? "no" : "yes");
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt -eval:hi ffff " << args), 1);
    report::llt_eval again = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:again " << args));
    atf_comp::Check("HEAD.parent", again.parent == head_turn.segment ? "step 8" : "other");
    atf_comp::Check("HEAD.moved", algo::Trimmed(algo::FileToString(atf_comp::TempPath("wt/.git/llt/HEAD"), algo::FileFlags())) == again.segment ? "yes" : "no");
    tempstr log(atf_comp::ProcEval("$topdir/$bindir/llt -log -n -f:ssim -repo:$tempdir/repo | head -1"));
    report::llt_log log_row;
    report::llt_log_ReadStrptrMaybe(log_row, algo::Trimmed(log));
    atf_comp::Check("log", log_row.segment == again.segment ? "HEAD" : "other");
    tempstr all(atf_comp::ProcEval("$topdir/$bindir/llt -evallog -repo:$tempdir/repo | wc -l"));
    tempstr head_rows(atf_comp::ProcEval("$topdir/$bindir/llt HEAD -evallog -repo:$tempdir/repo | grep -c 'ref:HEAD'"));
    tempstr main_rows(atf_comp::ProcEval("$topdir/$bindir/llt main -evallog -repo:$tempdir/repo | wc -l"));
    atf_comp::Check("evallog", tempstr() << "all:" << algo::Trimmed(all) << " HEAD:" << algo::Trimmed(head_rows)
                    << " main:" << algo::Trimmed(main_rows));
    atf_comp::ProcEval("$topdir/$bindir/llt -config -repo:$tempdir/repo | sed 's/^evallog_mb: 10$$/evallog_mb: 1/' > $tempdir/config"
                       " && mv $tempdir/config $tempdir/repo/config");
    atf_comp::ProcEval("yes 'report.llt_eval  model:filler' | head -n 40000 >> $tempdir/repo/evallog");
    report::llt_eval last = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:last " << args));
    tempstr trimmed(algo::FileToString(atf_comp::TempPath("repo/evallog"), algo::FileFlags()));
    int first_end = algo::FindChar(trimmed, '\n');
    report::llt_eval last_row;
    report::llt_eval_ReadStrptrMaybe(last_row, algo::Trimmed(algo::Pathcomp(algo::Trimmed(trimmed), "\nRR")));
    atf_comp::Check("trim", tempstr() << "under_1mb:" << (ch_N(trimmed) < (1 << 20) ? "Y" : "N")
                    << " first:" << algo::FirstN(strptr(trimmed), first_end)
                    << " last:" << (last_row.segment == last.segment ? "new turn" : "other"));
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
    atf_comp::ProcKill(credd, SIGTERM);
    atf_comp::ProcWait(credd, -1);
}

// Set the modification time of each segment of IDS in the test's repo to a
// fixed second, one second apart in the order of IDS, so the -log walk, which
// orders segments by that time, prints them in one order on every run.
static void SetSegmentTime(algo::StringAry &ids) {
    ind_beg(algo::StringAry_ary_curs, id, ids) {
        struct timeval tv[2];
        tv[0].tv_sec = 1700000000 + ind_curs(id).index;
        tv[0].tv_usec = 0;
        tv[1] = tv[0];
        tempstr path(atf_comp::TempPath(tempstr() << "repo/segment/" << algo::FirstN(strptr(id), 2) << "/" << algo::RestFrom(strptr(id), 2) << ".json"));
        (void)utimes(Zeroterm(path), tv);
    }ind_end;
}

// Return TEXT with each segment id in IDS replaced by the name at the same
// index of NAMES, so a check reads as letters, not as hashes.
static tempstr NameSegment(strptr text, algo::StringAry &ids, algo::StringAry &names) {
    tempstr ret(text);
    ind_beg(algo::StringAry_ary_curs, id, ids) {
        if (id != "") {
            algo::Replace(ret, id, algo::ary_qFind(names, ind_curs(id).index));
        }
    }ind_end;
    return ret;
}

// Return LINE with the time of a report.llt_ref row left out, since the time
// llt stored a segment differs on every run; any other line comes back as it
// is.
static tempstr DropRefTime(strptr line) {
    report::llt_ref ref;
    tempstr ret;
    if (report::llt_ref_ReadStrptrMaybe(ref, line)) {
        ret << "report.llt_ref" << Keyval("ref", ref.ref) << Keyval("segment", ref.segment)
            << Keyval("user", ref.user) << Keyval("reply", ref.reply);
    } else {
        ret << line;
    }
    return ret;
}

// Return the messages of the json array MESSAGES as one line: each role, and
// for a user message the first text in parentheses, each followed by a space.
static tempstr ListMessage(lib_json::FNode *messages) {
    tempstr ret;
    if (messages) {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            ret << lib_json::strptr_Get(&message, "role");
            lib_json::FNode *content = lib_json::node_GetArray(&message, "content");
            lib_json::FNode *block = content ? lib_json::c_child_Find(*content, 0) : NULL;
            if (lib_json::strptr_Get(&message, "role") == "user") {
                ret << "(" << lib_json::strptr_Get(block, "text") << ")";
            }
            ret << " ";
        }ind_end;
    }
    return ret;
}

// Run llt -log at revision REV, and check each row it prints, with each
// segment id replaced by its name from IDS and NAMES.  The check is named
// log, then REV.
static void CheckLog(strptr rev, algo::StringAry &ids, algo::StringAry &names) {
    tempstr out(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -log -n -f:ssim " << rev << " -repo:$tempdir/repo"));
    ind_beg(algo::Line_curs, line, out) {
        atf_comp::Check(tempstr() << "log " << NameSegment(rev, ids, names), NameSegment(line, ids, names));
    }ind_end;
}

// Name segments by revisions, pick a turn onto another one, and print chains
// with llt -log; check what each revision names and what a turn on a pick
// sends:
// 1. Start credd and llt -replay as llt.Eval does.
// 2. Run -i -ref:demo with the lines one, two and three, which make the chain
//    a, b, c; ref demo holds c.
// 3. Run -log at demo, demo^, demo~2, demo^0 and the 8-char prefix of b.
//    Check that each prints the chain from the segment it names to a, newest
//    first, with the model and the first line of each turn.
// 4. Run -eval:four demo^+demo, which stores p, the copy of c onto b, and
//    makes the turn d on p.  Check that the row's parent is p and its
//    expression is demo^+demo.
// 5. Read d's journal file.  Check that the request sends the turns one, two,
//    three and four, in that order, with roles alternating from user: the
//    chain of b, then the copy of c's turn, then the new user message.
// 6. Set the times of a, b, c, p and d one second apart, in that order.  Run
//    -log at d and at d^.  Check that d prints d, then p, from c, then b and
//    a, and that d^ names p.
// 7. Run -log at demo~2^, the parent of the first turn, and check that it
//    fails with a message naming the revision.  Run -log at demo^2 and check
//    that it fails too, since a segment has one parent.
// 8. Kill llt -replay and credd.
void atf_comp::comptest_llt_Log() {
    atf_comp::FProc &credd = StartCredd();
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/eval.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    tempstr args("-repo:$tempdir/repo -n");
    algo::StringToFile("one\ntwo\nthree\n", atf_comp::TempPath("lines"));
    algo::StringAry rows = ReadEvalRows(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -i -ref:demo " << args << " < $tempdir/lines"));
    atf_comp::Check("i.rows", tempstr() << algo::ary_N(rows));
    algo::StringAry ids;
    algo::StringAry names;
    ind_beg(algo::StringAry_ary_curs, line, rows) {
        report::llt_eval row;
        report::llt_eval_ReadStrptrMaybe(row, line);
        algo::ary_Alloc(ids) = row.segment;
        algo::ary_Alloc(names) = tempstr() << char('a' + ind_curs(line).index);
    }ind_end;
    atf_comp::Check("ref", NameSegment(ReadRef("demo"), ids, names));
    algo_lib::Set(atf_comp::_db.R, "$prefix_b", algo::FirstN(strptr(algo::ary_qFind(ids, 1)), 8));
    CheckLog("demo", ids, names);
    CheckLog("demo^", ids, names);
    CheckLog("demo~2", ids, names);
    CheckLog("demo^0", ids, names);
    CheckLog("$prefix_b", ids, names);
    report::llt_eval four = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:four demo^+demo " << args));
    algo::ary_Alloc(ids) = four.parent;
    algo::ary_Alloc(names) = "p";
    algo::ary_Alloc(ids) = four.segment;
    algo::ary_Alloc(names) = "d";
    atf_comp::Check("d.parent", NameSegment(four.parent, ids, names));
    atf_comp::Check("d.expr", four.expr);
    lib_json::FParser journal;
    lib_json::JsonParse(journal, ReadJournalWith("\"four\""));
    lib_json::JsonParse(journal, "");
    atf_comp::Check("d.sent", ListMessage(lib_json::node_GetArray(journal.root_node, "request.body.messages")));
    SetSegmentTime(ids);
    algo_lib::Set(atf_comp::_db.R, "$prefix_d", algo::FirstN(strptr(four.segment), 8));
    CheckLog("$prefix_d", ids, names);
    CheckLog("$prefix_d^", ids, names);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -log demo~2^ -repo:$tempdir/repo"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -log demo^2 -repo:$tempdir/repo"), 1);
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
    atf_comp::ProcKill(credd, SIGTERM);
    atf_comp::ProcWait(credd, -1);
}

// Print the log of several expressions with -graph, and of no expression at
// all; check which segments each walk reaches and the columns it draws:
// 1. Start credd and llt -replay as llt.Eval does.
// 2. Run -i -ref:demo with the lines one, two and three, which make the chain
//    a, b, c; ref demo holds c.  Run -eval:five demo~2, which makes e, a fork
//    from a, and -set:fork HEAD.  Run -eval:four demo^+demo, which stores p,
//    the copy of c onto b, and makes d on p, and -set:pick HEAD.
// 3. Set the times of a, b, c, e, p and d one second apart, in that order.
// 4. Run llt with no action and no expression.  Check that it prints the log
//    of HEAD: d, p, b, a.
// 5. Run pick demo fork -graph.  Check that the three chains share one tree:
//    d and p in the first column, e and c in columns of their own, c's column
//    meeting p's at b, and e's meeting it at a, each row once.
// 6. Run demo~2+demo demo -graph, whose first expression is a copy built in
//    memory.  Check that the copy prints first, at the time of the run, with
//    parent a and from c, and that demo's column meets it at a.
// 7. Run -dump -graph, and -show with two expressions, and check that each
//    fails: -graph needs -log, and only -log takes several expressions.
// 8. Kill llt -replay and credd.
void atf_comp::comptest_llt_Graph() {
    atf_comp::FProc &credd = StartCredd();
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/eval.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    tempstr args("-repo:$tempdir/repo -n");
    algo::StringToFile("one\ntwo\nthree\n", atf_comp::TempPath("lines"));
    algo::StringAry rows = ReadEvalRows(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -i -ref:demo " << args << " < $tempdir/lines"));
    algo::StringAry ids;
    ind_beg(algo::StringAry_ary_curs, line, rows) {
        report::llt_eval row;
        report::llt_eval_ReadStrptrMaybe(row, line);
        algo::ary_Alloc(ids) = row.segment;
    }ind_end;
    algo::ary_Alloc(ids) = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:five demo~2 " << args)).segment;
    atf_comp::ProcEval("$topdir/$bindir/llt -set:fork HEAD -repo:$tempdir/repo");
    report::llt_eval four = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:four demo^+demo " << args));
    algo::ary_Alloc(ids) = four.parent;
    algo::ary_Alloc(ids) = four.segment;
    atf_comp::ProcEval("$topdir/$bindir/llt -set:pick HEAD -repo:$tempdir/repo");
    SetSegmentTime(ids);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -repo:$tempdir/repo"));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt pick demo fork -graph -repo:$tempdir/repo"));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt demo~2+demo demo -graph -repo:$tempdir/repo | sed 's/[0-9a-f]\\{40\\}/copy/'"));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -dump -graph -repo:$tempdir/repo"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -show demo fork -repo:$tempdir/repo"), 1);
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
    atf_comp::ProcKill(credd, SIGTERM);
    atf_comp::ProcWait(credd, -1);
}

// Write segments with -set, and check the parent index they build, the index
// a lost one heals to, and the one -reindex writes:
// 1. Isolate HOME and git.  Write the files one, two, three and four, and run
//    -set:a @one, -set:b a+@two, -set:c b+@three and -set:d a+@four.  So a is
//    a text segment, b and d are copies on a, and c is a copy on b; each copy
//    stores its text segment too.
// 2. Check that index/parent holds one line per segment file.
// 3. Run c d -graph twice, once with the index and once after removing the
//    index folder.  Check that the two runs print the same rows.  Run c
//    -name, which names the segments every ref reaches.  Check that the index
//    is back, holding the lines of those segments, each a line the first
//    index held.
// 4. Run -reindex.  Check that the index holds the lines of the first index.
// 5. Append a line that gives d the parent c, and a line of another form.
//    Check that d~1 is named c, as the bad line says.  Run -reindex, and check
//    that d~1 is named a again, as the segment says.
void atf_comp::comptest_llt_Index() {
    atf_comp::LltIsolateHome();
    tempstr repo("-repo:$tempdir/repo");
    algo::StringToFile("one", atf_comp::TempPath("one"));
    algo::StringToFile("two", atf_comp::TempPath("two"));
    algo::StringToFile("three", atf_comp::TempPath("three"));
    algo::StringToFile("four", atf_comp::TempPath("four"));
    atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -set:a @$tempdir/one " << repo);
    atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -set:b a+@$tempdir/two " << repo);
    atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -set:c b+@$tempdir/three " << repo);
    atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -set:d a+@$tempdir/four " << repo);
    tempstr first(atf_comp::ProcEval("sort $tempdir/repo/index/parent"));
    atf_comp::ProcEval("sort $tempdir/repo/index/parent > $tempdir/parent.first");
    atf_comp::Check("index lines", algo::Trimmed(atf_comp::ProcEval("wc -l < $tempdir/repo/index/parent")));
    atf_comp::Check("segment files", algo::Trimmed(atf_comp::ProcEval("ls $tempdir/repo/segment/*/ | grep -c json")));
    tempstr cmd(tempstr() << "$topdir/$bindir/llt c d -graph " << repo);
    tempstr with_index(atf_comp::ProcEval(cmd));
    atf_comp::ProcEval("rm -rf $tempdir/repo/index");
    atf_comp::ProcWait(atf_comp::ProcStart(cmd));
    atf_comp::Check("same rows", with_index == atf_comp::ProcEval(cmd) ? "Y" : "N");
    atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt c -name " << repo);
    atf_comp::Check("healed lines", algo::Trimmed(atf_comp::ProcEval("sort -u $tempdir/repo/index/parent | wc -l")));
    atf_comp::Check("healed lines not in the first index",
                    algo::Trimmed(atf_comp::ProcEval("sort -u $tempdir/repo/index/parent | comm -23 - $tempdir/parent.first | wc -l")));
    atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -reindex " << repo);
    atf_comp::Check("reindex", atf_comp::ProcEval("sort $tempdir/repo/index/parent") == first ? "same as the first index" : "differs");
    tempstr d(algo::Trimmed(algo::FileToString(atf_comp::TempPath("repo/ref/d"), algo::FileFlags())));
    tempstr c(algo::Trimmed(algo::FileToString(atf_comp::TempPath("repo/ref/c"), algo::FileFlags())));
    algo::StringToFile(tempstr() << d << " " << c << "\nnot a line\n", atf_comp::TempPath("repo/index/parent"), algo_FileFlags__throw | algo_FileFlags_append, false);
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt d~1 -name " << repo));
    atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -reindex " << repo);
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt d~1 -name " << repo));
}

// Run llt -context on expression EXPR, and check its messages under the name
// context, then EXPR, as ListMessage lists them.
static void CheckContext(strptr expr) {
    lib_json::FParser parser;
    lib_json::JsonParse(parser, atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -context " << expr << " -repo:$tempdir/repo"));
    lib_json::JsonParse(parser, "");
    atf_comp::Check(tempstr() << "context " << expr, ListMessage(lib_json::node_GetArray(parser.root_node, "messages")));
}

// Return the path, under the test's temp directory, of the file of segment ID
// in repo REPO.
static tempstr GetSegmentFile(strptr repo, strptr id) {
    tempstr ret;
    ret << atf_comp::TempPath(tempstr() << repo << "/segment/" << algo::FirstN(id, 2) << "/" << algo::RestFrom(id, 2) << ".json");
    return ret;
}

// Return what -show prints of the segment that expression EXPR names: its
// type, its parents and its from, with each id renamed by IDS and NAMES.
static tempstr ShowPick(strptr expr, algo::StringAry &ids, algo::StringAry &names) {
    tempstr out(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -show " << expr << " -repo:$tempdir/repo"
                                   << " | jq -c '[.type, .parents, .from]'"));
    tempstr ret(NameSegment(algo::Trimmed(out), ids, names));
    return ret;
}

// Pick segments with +, write refs with -set, read a segment an older llt
// wrote with two parents, and refuse bad expressions; check each context with
// -context, which calls no model:
// 1. Start credd and llt -replay as llt.Eval does.
// 2. Run -i -ref:demo with the lines one, two and three, which make the chain
//    a, b, c; ref demo holds c.
// 3. Run -context demo^+demo.  Check that it holds the chain of b, then the
//    copy of c's turn: one, two, three.
// 4. Run -context demo~2+demo~1..demo, a range operand.  Check that it holds
//    a's turn, then c's, the one segment of the range.  Run -context
//    demo~2+demo+demo.  Check that it holds a's turn, then c's twice.
// 5. Run -show demo~2+demo.  Check that it prints a turn with parent a and
//    from c, and that its file is missing, since a read action stores nothing.
//    Run -name on it, and check that it prints the copy's id.
// 6. Run -set:x demo~2+demo and -set:y demo~2+demo.  Check that both refs
//    hold one segment, the id -show gave, that its file exists, and that
//    -show x prints parent a and from c.  Run -name demo~2+demo, and check
//    that it names x.
// 7. Write goal.md, and run -set:goal/x @goal.md and -set:goal/y @goal.md.
//    Check that each prints its ref row, that both refs hold one segment id,
//    and that -show goal/x prints a text segment with no parents and the file's
//    text as one user message.  Run -show and -context on @sub/../goal.md, a
//    first operand whose path holds .., and check that both read the file.
// 8. Run -context demo~2+goal/x.  Check that it holds a's turn, then the
//    file's text.
// 9. Run -eval:start demo~2+goal/x, which makes segment e.  Check that the
//    request sends a's turn, the file's text and start; that the row's
//    expression is as typed; that e's parent is a text copy with parent a and
//    from goal; and that -log at HEAD names the parent HEAD~1.
// 10. Write the file of a root and of a segment z with the parents b and c, as
//     an older llt's join wrote it.  Run -context and -log at z.  Check that
//     z reads with its first parent b alone: one, two, and z's own turn.
// 11. Run -context demo+<root>, -set:z ..demo, -set:a+b demo, -context
//     ..demo+demo, -evallog demo+demo and -context nil+@missing.md.  Check
//     that each fails with a message naming the segment, the expression, the
//     ref or the path.
// 12. Kill llt -replay and credd.
void atf_comp::comptest_llt_Expr() {
    atf_comp::FProc &credd = StartCredd();
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/eval.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    tempstr args("-repo:$tempdir/repo -n");
    algo::StringToFile("one\ntwo\nthree\n", atf_comp::TempPath("lines"));
    algo::StringAry rows = ReadEvalRows(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -i -ref:demo " << args << " < $tempdir/lines"));
    algo::StringAry ids;
    algo::StringAry names;
    ind_beg(algo::StringAry_ary_curs, line, rows) {
        report::llt_eval row;
        report::llt_eval_ReadStrptrMaybe(row, line);
        algo::ary_Alloc(ids) = row.segment;
        algo::ary_Alloc(names) = tempstr() << char('a' + ind_curs(line).index);
    }ind_end;
    CheckContext("demo^+demo");
    CheckContext("demo~2+demo~1..demo");
    CheckContext("demo~2+demo+demo");
    atf_comp::Check("show pick", ShowPick("demo~2+demo", ids, names));
    tempstr pick(algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt -name demo~2+demo -repo:$tempdir/repo")));
    atf_comp::Check("pick stored", algo::FileQ(GetSegmentFile("repo", pick)) ? "Y" : "N");
    atf_comp::ProcEval("$topdir/$bindir/llt -set:x demo~2+demo -repo:$tempdir/repo");
    atf_comp::ProcEval("$topdir/$bindir/llt -set:y demo~2+demo -repo:$tempdir/repo");
    atf_comp::Check("set pick", ReadRef("x") == pick && ReadRef("y") == pick ? "same" : "differ");
    atf_comp::Check("pick stored", algo::FileQ(GetSegmentFile("repo", pick)) ? "Y" : "N");
    atf_comp::Check("show x", ShowPick("x", ids, names));
    atf_comp::Check("name pick", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt -name demo~2+demo -repo:$tempdir/repo")));
    algo::StringToFile("Reach the goal", atf_comp::TempPath("goal.md"));
    tempstr set_x(atf_comp::ProcEval("$topdir/$bindir/llt -set:goal/x @$tempdir/goal.md -repo:$tempdir/repo"));
    tempstr set_y(atf_comp::ProcEval("$topdir/$bindir/llt -set:goal/y @$tempdir/goal.md -repo:$tempdir/repo"));
    algo::ary_Alloc(ids) = ReadRef("goal/x");
    algo::ary_Alloc(names) = "goal";
    atf_comp::Check("set x", NameSegment(DropRefTime(algo::Trimmed(set_x)), ids, names));
    atf_comp::Check("set y", NameSegment(DropRefTime(algo::Trimmed(set_y)), ids, names));
    atf_comp::Check("set same", ReadRef("goal/x") == ReadRef("goal/y") ? "Y" : "N");
    atf_comp::Check("show goal/x", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt -show goal/x -repo:$tempdir/repo"
                                                                    " | jq -c '[.type, .parents, .messages]'")));
    algo::CreateDirRecurse(atf_comp::TempPath("sub"));
    atf_comp::Check("show dotdot", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt -show @$tempdir/sub/../goal.md -repo:$tempdir/repo"
                                                                    " | jq -c '[.type, .messages]'")));
    CheckContext("@$tempdir/sub/../goal.md");
    CheckContext("demo~2+goal/x");
    report::llt_eval start = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:start demo~2+goal/x " << args));
    algo::ary_Alloc(ids) = start.segment;
    algo::ary_Alloc(names) = "e";
    atf_comp::Check("e.expr", start.expr);
    atf_comp::Check("e.parent", ShowPick(start.parent, ids, names));
    lib_json::FParser journal;
    lib_json::JsonParse(journal, ReadJournalWith("\"start\""));
    lib_json::JsonParse(journal, "");
    atf_comp::Check("e.sent", ListMessage(lib_json::node_GetArray(journal.root_node, "request.body.messages")));
    tempstr log(atf_comp::ProcEval("$topdir/$bindir/llt HEAD -log -f:ssim -repo:$tempdir/repo | head -1"));
    report::llt_log log_row;
    report::llt_log_ReadStrptrMaybe(log_row, algo::Trimmed(log));
    atf_comp::Check("e.log", tempstr() << "segment:" << log_row.segment << " parent:" << log_row.parent);
    tempstr seg_root("eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee");
    tempstr seg_z("dddddddddddddddddddddddddddddddddddddddd");
    algo::CreateDirRecurse(algo::GetDirName(GetSegmentFile("repo", seg_root)), true, 0700);
    algo::CreateDirRecurse(algo::GetDirName(GetSegmentFile("repo", seg_z)), true, 0700);
    algo::StringToFile("{\"type\":\"root\",\"parents\":[],\"system\":[{\"type\":\"text\",\"text\":\"S\"}]}\n", GetSegmentFile("repo", seg_root));
    algo::StringToFile(tempstr() << "{\"type\":\"turn\",\"parents\":[\"" << algo::ary_qFind(ids, 1) << "\",\"" << algo::ary_qFind(ids, 2) << "\"]"
                       << ",\"model\":\"m\",\"messages\":[{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"join\"}]}]}\n",
                       GetSegmentFile("repo", seg_z));
    algo_lib::Set(atf_comp::_db.R, "$seg_root", seg_root);
    algo_lib::Set(atf_comp::_db.R, "$seg_z", seg_z);
    CheckContext("$seg_z");
    tempstr legacy(atf_comp::ProcEval("$topdir/$bindir/llt $seg_z -log -n -f:ssim -repo:$tempdir/repo"));
    algo::ary_Alloc(ids) = seg_z;
    algo::ary_Alloc(names) = "z";
    ind_beg(algo::Line_curs, line, legacy) {
        atf_comp::Check("log z", NameSegment(line, ids, names));
    }ind_end;
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -context demo+$seg_root -repo:$tempdir/repo"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -set:z ..demo -repo:$tempdir/repo"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -set:a+b demo -repo:$tempdir/repo"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -context ..demo+demo -repo:$tempdir/repo"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -evallog demo+demo -repo:$tempdir/repo"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("set -o pipefail; $topdir/$bindir/llt -context nil+@$tempdir/missing.md -repo:$tempdir/repo 2>&1 | sed s,$tempdir,TEMPDIR,"), 1);
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
    atf_comp::ProcKill(credd, SIGTERM);
    atf_comp::ProcWait(credd, -1);
}

// Name nil, the empty chain, in each action and as the segment of an unborn
// branch, and refuse it as a ref name; check each context with -context,
// which calls no model:
// 1. Start credd and llt -replay as llt.Eval does.
// 2. Run -i -ref:demo with the lines one and two, which make the chain a, b;
//    ref demo holds b.
// 3. Run -eval:fresh nil -ref:fresh.  Check that the row has no parent, the
//    expression nil, and moved fresh alone; that fresh holds the new segment
//    and the worktree has no HEAD, since every turn so far named its -ref; and
//    that the request sent fresh alone, with no system prompt and no tools.
// 4. Run -show nil+demo.  Check that it prints a turn with no parent and from
//    b.  Check that the context of nil+demo is b's turn alone, that the
//    context of demo+nil is demo's, and that -name names demo+nil demo and
//    nil+nil nil.
// 5. Write goal.md and run -set:goal/x @goal.md.  Check that the context of
//    nil+goal/x is the file's text alone.
// 6. Run -log nil and -show nil, and check that each prints nothing.  Run
//    -context nil, and check that it prints no system, no tools and no
//    messages.
// 7. Run -set:u nil, which makes u an unborn branch.  Check that its row
//    holds the id of nil, that -log u and -show u print nothing, that -context
//    u prints the empty context, that -name u prints nil, and that -show
//    u+demo prints a turn with no parent and from b.
// 8. Run -eval:orphan -ref:u.  Check that the request sent orphan alone, and
//    that ref u moved to the new segment.
// 9. Run -set:nil demo, -eval:x -ref:nil and -name nil^.  Check that each
//    fails with a message naming the ref or the revision.
// 10. Kill llt -replay and credd.
void atf_comp::comptest_llt_Nil() {
    atf_comp::FProc &credd = StartCredd();
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/eval.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    tempstr args("-repo:$tempdir/repo -n");
    algo::StringToFile("one\ntwo\n", atf_comp::TempPath("lines"));
    algo::StringAry rows = ReadEvalRows(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -i -ref:demo " << args << " < $tempdir/lines"));
    algo::StringAry ids;
    algo::StringAry names;
    ind_beg(algo::StringAry_ary_curs, line, rows) {
        report::llt_eval row;
        report::llt_eval_ReadStrptrMaybe(row, line);
        algo::ary_Alloc(ids) = row.segment;
        algo::ary_Alloc(names) = tempstr() << char('a' + ind_curs(line).index);
    }ind_end;
    algo::StringAry fresh_rows = ReadEvalRows(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:fresh nil -ref:fresh " << args));
    report::llt_eval fresh;
    report::llt_eval_ReadStrptrMaybe(fresh, algo::ary_N(fresh_rows) > 0 ? strptr(algo::ary_qFind(fresh_rows, 0)) : strptr());
    atf_comp::Check("fresh.row", tempstr() << "parent:" << fresh.parent << " expr:" << fresh.expr << " ref:" << fresh.ref);
    atf_comp::Check("fresh.refs", tempstr() << "fresh:" << (fresh.segment != "" && ReadRef("fresh") == fresh.segment ? "moved" : "kept")
                    << " HEAD:" << (algo::FileQ(atf_comp::TempPath("wt/.git/llt/HEAD")) ? "written" : "absent"));
    lib_json::FParser journal;
    lib_json::JsonParse(journal, ReadJournalWith("\"fresh\""));
    lib_json::JsonParse(journal, "");
    atf_comp::Check("fresh.sent", ListMessage(lib_json::node_GetArray(journal.root_node, "request.body.messages")));
    atf_comp::Check("fresh.root", tempstr() << "system:" << (lib_json::node_GetArray(journal.root_node, "request.body.system") ? "Y" : "N")
                    << " tools:" << (lib_json::node_GetArray(journal.root_node, "request.body.tools") ? "Y" : "N"));
    tempstr pick(atf_comp::ProcEval("$topdir/$bindir/llt -show nil+demo -repo:$tempdir/repo | jq -c '[.type, .parents, .from]'"));
    atf_comp::Check("show nil+demo", NameSegment(algo::Trimmed(pick), ids, names));
    CheckContext("nil+demo");
    CheckContext("demo+nil");
    atf_comp::Check("name demo+nil", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt -name demo+nil -repo:$tempdir/repo")));
    atf_comp::Check("name nil+nil", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt -name nil+nil -repo:$tempdir/repo")));
    algo::StringToFile("Reach the goal", atf_comp::TempPath("goal.md"));
    atf_comp::ProcEval("$topdir/$bindir/llt -set:goal/x @$tempdir/goal.md -repo:$tempdir/repo");
    CheckContext("nil+goal/x");
    atf_comp::Check("log nil", atf_comp::ProcEval("$topdir/$bindir/llt nil -log -repo:$tempdir/repo"));
    atf_comp::Check("show nil", atf_comp::ProcEval("$topdir/$bindir/llt nil -show -repo:$tempdir/repo"));
    atf_comp::Check("context nil", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt nil -context -repo:$tempdir/repo | jq -c .")));
    atf_comp::Check("set u", DropRefTime(algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt -set:u nil -repo:$tempdir/repo"))));
    atf_comp::Check("log u", atf_comp::ProcEval("$topdir/$bindir/llt u -repo:$tempdir/repo"));
    atf_comp::Check("show u", atf_comp::ProcEval("$topdir/$bindir/llt u -show -repo:$tempdir/repo"));
    atf_comp::Check("context u", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt u -context -repo:$tempdir/repo | jq -c .")));
    atf_comp::Check("name u", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt u -name -repo:$tempdir/repo")));
    tempstr orphan_pick(atf_comp::ProcEval("$topdir/$bindir/llt -show u+demo -repo:$tempdir/repo | jq -c '[.type, .parents, .from]'"));
    atf_comp::Check("show u+demo", NameSegment(algo::Trimmed(orphan_pick), ids, names));
    algo::StringAry orphan_rows = ReadEvalRows(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:orphan -ref:u " << args));
    report::llt_eval orphan;
    report::llt_eval_ReadStrptrMaybe(orphan, algo::ary_N(orphan_rows) > 0 ? strptr(algo::ary_qFind(orphan_rows, 0)) : strptr());
    lib_json::FParser orphan_journal;
    lib_json::JsonParse(orphan_journal, ReadJournalWith("\"orphan\""));
    lib_json::JsonParse(orphan_journal, "");
    atf_comp::Check("orphan.sent", ListMessage(lib_json::node_GetArray(orphan_journal.root_node, "request.body.messages")));
    atf_comp::Check("orphan.ref", orphan.segment != "" && ReadRef("u") == orphan.segment ? "moved" : "not moved");
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -set:nil demo -repo:$tempdir/repo"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -eval:x -ref:nil -repo:$tempdir/repo"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -name nil^ -repo:$tempdir/repo"), 1);
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
    atf_comp::ProcKill(credd, SIGTERM);
    atf_comp::ProcWait(credd, -1);
}

// Install llt -proxy and the -snapshot prompt hook into five settings
// files, and check what each file keeps; the paths print relative to the
// tree, with the build as BINDIR:
// 1. Write a settings.json under scratch HOME a, holding a model, a permission,
//    and an env with FOO and an ANTHROPIC_BASE_URL naming another server.
// 2. Run llt -install -proxy -port:9000 twice on a, and check that the first run
//    changes the file and adds the hook, and the second changes neither.
// 3. Check that a's ANTHROPIC_BASE_URL names the proxy, that
//    ANTHROPIC_BASE_URL_orig holds the server from step 1, that hooks holds
//    the hook running this llt -snapshot on the repo, and that the rest of
//    the text is byte for byte what step 1 wrote.
// 4. Write a settings.json under HOME b with a trailing comma, run -install -proxy,
//    and check that the run refuses it and leaves the file unchanged.
// 5. Write a settings.json under HOME c with no env, run -install -proxy with
//    -port:9000 and then -port:9001, and check that ANTHROPIC_BASE_URL names
//    port 9001 and ANTHROPIC_BASE_URL_orig stays empty.
// 6. Write a settings.json under HOME d whose hooks hold a Stop hook, and one
//    under HOME e whose hooks hold a UserPromptSubmit hook, and run -install -proxy
//    on each.  Check that d's hooks gain a UserPromptSubmit list beside Stop,
//    and that e's list holds the new group first and the old one after it.
// 7. Run -install -proxy on a again with -repo naming another repo, and check
//    that a's UserPromptSubmit list holds one hook, which names that repo.
void atf_comp::comptest_llt_Install() {
    strptr settings_a("{\"model\":\"opus\",\"env\":{\"FOO\":\"1\",\"ANTHROPIC_BASE_URL\":\"https://gw.example\"},\"permissions\":{\"allow\":[\"Bash(ls:*)\"]}}\n");
    strptr settings_b("{\"model\":\"opus\",\"permissions\":{\"allow\":[\"Bash(ls:*)\",]}}\n");
    algo::CreateDirRecurse(atf_comp::TempPath("a/.claude"));
    algo::CreateDirRecurse(atf_comp::TempPath("b/.claude"));
    algo::CreateDirRecurse(atf_comp::TempPath("c/.claude"));
    algo::StringToFile(settings_a, atf_comp::TempPath("a/.claude/settings.json"));
    algo::StringToFile(settings_b, atf_comp::TempPath("b/.claude/settings.json"));
    algo::StringToFile("{\"model\":\"opus\"}\n", atf_comp::TempPath("c/.claude/settings.json"));
    tempstr sed("sed -e s,$topdir/$bindir/,BINDIR/, -e s,$topdir/,, -e s,$tempdir,TEMPDIR,");
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/a");
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt -install -proxy -port:9000 -repo:$tempdir/repo | " << sed));
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt -install -proxy -port:9000 -repo:$tempdir/repo | " << sed));
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/b");
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "set -o pipefail; $topdir/$bindir/llt -install -proxy -port:9000 -repo:$tempdir/repo 2>&1 | " << sed), 1);
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/c");
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt -install -proxy -port:9000 -repo:$tempdir/repo | " << sed));
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt -install -proxy -port:9001 -repo:$tempdir/repo | " << sed));
    cstring text_a(algo::FileToString(atf_comp::TempPath("a/.claude/settings.json"), algo::FileFlags()));
    lib_json::FParser parser_a;
    lib_json::JsonParse(parser_a, text_a);
    lib_json::JsonParse(parser_a, "");
    atf_comp::Check("ANTHROPIC_BASE_URL", lib_json::strptr_Get(parser_a.root_node, "env.ANTHROPIC_BASE_URL"));
    atf_comp::Check("ANTHROPIC_BASE_URL_orig", lib_json::strptr_Get(parser_a.root_node, "env.ANTHROPIC_BASE_URL_orig"));
    tempstr shown_a(algo::TrimmedRight(text_a));
    algo::Replace(shown_a, atf_comp::Subst("$topdir/$bindir/"), "BINDIR/");
    algo::Replace(shown_a, atf_comp::Subst("$topdir/"), "");
    algo::Replace(shown_a, atf_comp::Subst("$tempdir"), "TEMPDIR");
    atf_comp::Check("a", shown_a);
    bool same_b = algo::FileToString(atf_comp::TempPath("b/.claude/settings.json"), algo::FileFlags()) == settings_b;
    atf_comp::Check("b", same_b ? "unchanged" : "changed");
    lib_json::FParser parser_c;
    lib_json::JsonParse(parser_c, algo::FileToString(atf_comp::TempPath("c/.claude/settings.json"), algo::FileFlags()));
    lib_json::JsonParse(parser_c, "");
    atf_comp::Check("c.ANTHROPIC_BASE_URL", lib_json::strptr_Get(parser_c.root_node, "env.ANTHROPIC_BASE_URL"));
    atf_comp::Check("c.ANTHROPIC_BASE_URL_orig", lib_json::strptr_Get(parser_c.root_node, "env.ANTHROPIC_BASE_URL_orig"));
    algo::CreateDirRecurse(atf_comp::TempPath("d/.claude"));
    algo::CreateDirRecurse(atf_comp::TempPath("e/.claude"));
    algo::StringToFile("{\"hooks\": {\"Stop\": [{\"hooks\": [{\"type\": \"command\", \"command\": \"x\"}]}]}}\n", atf_comp::TempPath("d/.claude/settings.json"));
    algo::StringToFile("{\"hooks\": {\"UserPromptSubmit\": [{\"hooks\": [{\"type\": \"command\", \"command\": \"y\"}]}]}}\n", atf_comp::TempPath("e/.claude/settings.json"));
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/d");
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt -install -proxy -port:9000 -repo:$tempdir/repo | " << sed));
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/e");
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt -install -proxy -port:9000 -repo:$tempdir/repo | " << sed));
    atf_comp::Check("d", algo::Trimmed(atf_comp::ProcEval(tempstr() << "jq -c .hooks $tempdir/d/.claude/settings.json | " << sed)));
    atf_comp::Check("e", algo::Trimmed(atf_comp::ProcEval(tempstr() << "jq -c .hooks $tempdir/e/.claude/settings.json | " << sed)));
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/a");
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "$topdir/$bindir/llt -install -proxy -port:9000 -repo:$tempdir/repo2 | " << sed));
    atf_comp::Check("a.rerepo", algo::Trimmed(atf_comp::ProcEval(tempstr() << "jq -c .hooks.UserPromptSubmit $tempdir/a/.claude/settings.json | " << sed)));
}

// Set up the default repo with -install, break its link, and repair it with a
// second -install; the paths print relative to the scratch directory:
// 1. Run llt -install in an empty directory w, with HOME h.  Check that the
//    run links w/.llt to h/llt, makes the repo's folders, and writes no
//    Claude Code settings.
// 2. Point w/.llt at a directory that is missing, run llt -list, and check
//    that the run refuses the link and names llt -install.
// 3. Run llt -install again, and check that w/.llt links to h/llt.
void atf_comp::comptest_llt_InstallRepo() {
    algo::CreateDirRecurse(atf_comp::TempPath("w"));
    algo::CreateDirRecurse(atf_comp::TempPath("h"));
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$topdir/$tempdir/h");
    tempstr sed("sed -e s,$topdir/$tempdir,TEMPDIR,g -e s,$tempdir,TEMPDIR,g");
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "cd $tempdir/w && $topdir/$bindir/llt -install 2>&1 | " << sed));
    atf_comp::Check("link", algo::Trimmed(atf_comp::ProcEval(tempstr() << "readlink $tempdir/w/.llt | " << sed)));
    atf_comp::Check("folders", algo::Trimmed(atf_comp::ProcEval("ls $tempdir/h/llt | tr '\\n' ' '")));
    atf_comp::Check("settings", algo::FileQ(atf_comp::TempPath("h/.claude/settings.json")) ? "written" : "none");
    atf_comp::ProcWait(atf_comp::ProcStart("ln -sfn $topdir/$tempdir/gone $tempdir/w/.llt"));
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "set -o pipefail; cd $tempdir/w && $topdir/$bindir/llt -list 2>&1 | " << sed), 1);
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "cd $tempdir/w && $topdir/$bindir/llt -install 2>&1 | " << sed));
    atf_comp::Check("relink", algo::Trimmed(atf_comp::ProcEval(tempstr() << "readlink $tempdir/w/.llt | " << sed)));
}

// Return one transcript line of an api request: request id REQID, made in
// directory CWD at TIME, costing INPUT fresh input tokens on Opus 5.5.
static tempstr GetTranscriptLine(strptr reqid, strptr cwd, strptr time, int input) {
    tempstr ret;
    ret << "{\"requestId\":\"" << reqid << "\",\"cwd\":\"" << cwd << "\",\"timestamp\":\"" << time << "\""
        << ",\"message\":{\"model\":\"claude-opus-5-5\",\"usage\":{\"input_tokens\":" << input
        << ",\"output_tokens\":0,\"cache_read_input_tokens\":0}}}\n";
    return ret;
}

// Write a journal file named NAME under the day folder DAY of the scratch
// journal: a call of session SESSION, request id REQID, costing INPUT fresh
// input tokens on Opus 5.5.
static void WriteJournalCall(strptr day, strptr name, strptr session, strptr reqid, int input) {
    tempstr text;
    text << "{\"model\":\"claude-opus-5-5\",\"usage\":{\"input_tokens\":" << input << ",\"output_tokens\":0}"
         << ",\"request\":{\"headers\":{\"X-Claude-Code-Session-Id\":\"" << session << "\"}}"
         << ",\"response\":{\"headers\":{\"request-id\":\"" << reqid << "\"}}}\n";
    tempstr dir = atf_comp::TempPath(tempstr() << "repo/journal/" << day);
    algo::CreateDirRecurse(dir);
    algo::StringToFile(text, algo::DirFileJoin(dir, name));
}

// Run llt with ARGS, and log the report row of each worktree that -analyze
// charged, so the rows show which sessions the selectors kept.
static void CheckAnalyze(strptr args) {
    tempstr out = atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -repo:$tempdir/repo -analyze " << args);
    ind_beg(algo::Line_curs, line, out) {
        report::llt stat;
        if (report::llt_ReadStrptrMaybe(stat, line)) {
            atf_comp::Check(stat.stat, tempstr() << "n_request:" << stat.n_request << " input:" << stat.input);
        }
    }ind_end;
}

// Analyze the sessions of a scratch HOME, and check which sessions each
// selector keeps and how -analyze joins a journal to a transcript:
// 1. Write session s1: a transcript in directory ~/p1 with requests r1 and r2,
//    a subagent transcript with r3, and a journal holding r2 again, at a
//    different input count, and r4, which no transcript records.
// 2. Write session s2, a journal call of 2026-11-06 with no transcript, and
//    session s3, a transcript in ~/p3 with r5.
// 3. Run llt -analyze, and check that it charges all three sessions.
// 4. Run -analyze with -session:s1%, -dir:%p3, and -before:2026-11-07, and
//    check that each charges s1, s3 and s2 alone.
// 5. Run -analyze with -dir set to the name the report gives ~/p3, and check
//    that it charges s3 alone.
// 6. Run -analyze -session:s1%, and check that ~/p1 main charges r1, r2 at
//    the journal's input count, and r4, and that ~/p1 subagent charges r3.
// 7. Run -list with no -repo twice from an empty directory.  Check that the
//    first run makes ~/llt, links .llt there to it by its full path and says
//    so, and that the second run keeps the link as it is.
void atf_comp::comptest_llt_Analyze() {
    tempstr p1 = atf_comp::TempPath("home/p1");
    tempstr p3 = atf_comp::TempPath("home/p3");
    tempstr projects = atf_comp::TempPath("home/.claude/projects");
    algo::CreateDirRecurse(DirFileJoin(projects, "p1/s1-session/subagents"));
    algo::CreateDirRecurse(DirFileJoin(projects, "p3"));
    tempstr s1;
    s1 << GetTranscriptLine("r1", p1, "2026-11-07T10:00:00Z", 1000);
    s1 << GetTranscriptLine("r2", p1, "2026-11-07T10:01:00Z", 2000);
    algo::StringToFile(s1, DirFileJoin(projects, "p1/s1-session.jsonl"));
    algo::StringToFile(GetTranscriptLine("r3", p1, "2026-11-07T10:02:00Z", 100), DirFileJoin(projects, "p1/s1-session/subagents/agent-a.jsonl"));
    algo::StringToFile(GetTranscriptLine("r5", p3, "2026-11-07T11:00:00Z", 7), DirFileJoin(projects, "p3/s3-session.jsonl"));
    WriteJournalCall("2026-11-07", "100100.000000-claude-opus-5-5.json", "s1-session", "r2", 3000);
    WriteJournalCall("2026-11-07", "100500.000000-claude-opus-5-5.json", "s1-session", "r4", 10);
    WriteJournalCall("2026-11-06", "090000.000000-claude-opus-5-5.json", "s2-session", "r6", 20);
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/home");
    CheckAnalyze("");
    CheckAnalyze("-session:s1%");
    CheckAnalyze("-dir:%p3");
    CheckAnalyze("-before:2026-11-07T00:00:00Z");
    CheckAnalyze("-dir:temp/atf_comp/llt.Analyze/home/p3");
    algo::CreateDirRecurse(atf_comp::TempPath("w"));
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$topdir/$tempdir/home");
    atf_comp::ProcWait(atf_comp::ProcStart("cd $tempdir/w && $topdir/$bindir/llt -list > /dev/null 2> err"));
    atf_comp::ProcWait(atf_comp::ProcStart("cd $tempdir/w && $topdir/$bindir/llt -list > /dev/null 2>> err"));
    tempstr link(algo::ReadLink(atf_comp::TempPath("w/.llt")));
    atf_comp::Check("repo.link", link == algo::GetFullPath(atf_comp::TempPath("home/llt")) ? strptr("home/llt by full path") : strptr(link));
    tempstr err(algo::FileToString(atf_comp::TempPath("w/err"), algo::FileFlags()));
    atf_comp::Check("repo.notice", algo::FindStr(err, "linked the default repo") >= 0 ? "printed" : "missing");
    atf_comp::Check("repo.dir", algo::DirectoryQ(atf_comp::TempPath("home/llt")) ? "made" : "missing");
}

// Run CMD with its output kept out of the log, and wait for it to exit with
// code EXIT.
static void RunQuiet(strptr cmd, int exit) {
    atf_comp::FProc &proc = atf_comp::ProcStart(cmd);
    atf_comp::ProcQuiet(proc, true);
    atf_comp::ProcWait(proc, exit);
}

// Return the value of option NAME in the config file of the test's repo, or
// "missing".
static tempstr ReadConfigValue(strptr name) {
    tempstr ret("missing");
    tempstr prefix;
    prefix << name << ": ";
    tempstr text(algo::FileToString(atf_comp::TempPath("repo/config"), algo::FileFlags()));
    ind_beg(algo::Line_curs, line, text) {
        if (algo::StartsWithQ(line, prefix)) {
            ret = algo::RestFrom(line, ch_N(prefix));
        }
    }ind_end;
    return ret;
}

// Print, edit and check the repo's options, refuse actions of two groups, and
// prune the journal when a proxy starts:
// 1. Run -config on an empty repo, and log the options it prints: each field
//    under its comment, at its default.
// 2. Run -config -e with an editor that sets journal_days to 3.  Check that the
//    config file holds journal_days 3, and that no config.edit is left.
// 3. Run -config -e with an editor that sets journal_days to a word.  Check
//    that the run fails, the config file keeps 3, and config.edit is left.
// 4. Write a config that names an option no field has, and check that -config
//    fails.
// 5. Write a config that gives claude-haiku-5-5 another url on one line and
//    claude-sonnet-5-5 one in the form of attr lines, and log what -config
//    prints.  Run -config -e with an editor that changes nothing, and check
//    that the file still holds both lltdb.model tuples.
// 6. Write a config whose lltdb.model tuple names a model lltdb.model lacks,
//    and check that -config fails.
// 7. Run -list with -config, and -e alone, and check that both fail.
// 8. Write a config whose option model names a model lltdb.model lacks.
//    Check that -list fails, since a run with no -model takes the options'
//    model, and that -list -model:claude-haiku-5-5 succeeds.
// 9. Write a config with journal_days 2 and a journal holding the day folders
//    2000-01-01 and 2999-01-01 and a folder named keep.  Start -proxy and read
//    its listen line.  Check that 2000-01-01 is gone and the other two stay.
void atf_comp::comptest_llt_Config() {
    algo::CreateDirRecurse(atf_comp::TempPath("repo"));
    algo::StringToFile("#!/bin/sh\nsed -i 's/^journal_days: 7$/journal_days: 3/' \"$1\"\n", atf_comp::TempPath("ed3"));
    algo::StringToFile("#!/bin/sh\nsed -i 's/^journal_days: 3$/journal_days: many/' \"$1\"\n", atf_comp::TempPath("edbad"));
    atf_comp::ProcWait(atf_comp::ProcStart("chmod +x $tempdir/ed3 $tempdir/edbad"));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -config -repo:$tempdir/repo"));
    atf_comp::SetEnv(algo_lib::dev_envvar_EDITOR, "$tempdir/ed3");
    RunQuiet("$topdir/$bindir/llt -config -e -repo:$tempdir/repo", 0);
    atf_comp::Check("edit.journal_days", ReadConfigValue("journal_days"));
    atf_comp::Check("edit.leftover", algo::FileQ(atf_comp::TempPath("repo/config.edit")) ? "config.edit" : "none");
    atf_comp::SetEnv(algo_lib::dev_envvar_EDITOR, "$tempdir/edbad");
    RunQuiet("$topdir/$bindir/llt -config -e -repo:$tempdir/repo", 1);
    atf_comp::Check("bad.journal_days", ReadConfigValue("journal_days"));
    atf_comp::Check("bad.leftover", algo::FileQ(atf_comp::TempPath("repo/config.edit")) ? "config.edit" : "none");
    algo::CreateDirRecurse(atf_comp::TempPath("typo"));
    algo::StringToFile("lltdb.opts\njournal_day: 3\n", atf_comp::TempPath("typo/config"));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -config -repo:$tempdir/typo"), 1);
    algo::CreateDirRecurse(atf_comp::TempPath("model"));
    algo::StringToFile("lltdb.opts\njournal_days: 5\n\nlltdb.model  model:claude-haiku-5-5  url:http://127.0.0.1:9\n\n"
                       "lltdb.model\nmodel: claude-sonnet-5-5\nurl: \"http://127.0.0.1:8\"\n", atf_comp::TempPath("model/config"));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -config -repo:$tempdir/model"));
    atf_comp::SetEnv(algo_lib::dev_envvar_EDITOR, "true");
    RunQuiet("$topdir/$bindir/llt -config -e -repo:$tempdir/model", 0);
    atf_comp::ProcWait(atf_comp::ProcStart("grep '^lltdb.model' $tempdir/model/config"));
    algo::CreateDirRecurse(atf_comp::TempPath("nomodel"));
    algo::StringToFile("lltdb.model  model:nosuch  url:http://127.0.0.1:9\n", atf_comp::TempPath("nomodel/config"));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -config -repo:$tempdir/nomodel"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -config -list -repo:$tempdir/repo"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -e -repo:$tempdir/repo"), 1);
    algo::CreateDirRecurse(atf_comp::TempPath("optmodel"));
    algo::StringToFile("lltdb.opts  opts:default  model:nosuch\n", atf_comp::TempPath("optmodel/config"));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -list -repo:$tempdir/optmodel"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -list -model:claude-haiku-5-5 -repo:$tempdir/optmodel"), 0);
    algo::CreateDirRecurse(atf_comp::TempPath("prune/journal/2000-01-01"));
    algo::StringToFile("lltdb.opts\njournal_days: 2\n", atf_comp::TempPath("prune/config"));
    algo::CreateDirRecurse(atf_comp::TempPath("prune/journal/2999-01-01"));
    algo::CreateDirRecurse(atf_comp::TempPath("prune/journal/keep"));
    atf_comp::FProc &proxy = atf_comp::StartListener("-proxy -repo:$tempdir/prune", "$prune_port");
    atf_comp::Check("prune.2000-01-01", algo::DirectoryQ(atf_comp::TempPath("prune/journal/2000-01-01")) ? "kept" : "removed");
    atf_comp::Check("prune.2999-01-01", algo::DirectoryQ(atf_comp::TempPath("prune/journal/2999-01-01")) ? "kept" : "removed");
    atf_comp::Check("prune.keep", algo::DirectoryQ(atf_comp::TempPath("prune/journal/keep")) ? "kept" : "removed");
    atf_comp::ProcKill(proxy, SIGTERM);
    atf_comp::ProcWait(proxy, -1);
}

// Check what segment ID of the test's repo holds, under the check name NAME:
// its first parent, renamed by IDS and NAMES; the root fields it has; and the
// role and first text of each message.
static void CheckSegment(strptr name, strptr id, algo::StringAry &ids, algo::StringAry &names) {
    lib_json::FParser parser;
    lib_json::JsonParse(parser, algo::FileToString(GetSegmentFile("repo", id), algo::FileFlags()));
    lib_json::JsonParse(parser, "");
    lib_json::FNode *parents = lib_json::node_GetArray(parser.root_node, "parents");
    lib_json::FNode *parent = parents ? lib_json::c_child_Find(*parents, 0) : NULL;
    tempstr out;
    out << "parent:" << NameSegment(parent ? strptr(parent->value) : strptr(), ids, names);
    out << " system:" << (lib_json::node_Find(parser.root_node, "system") ? "Y" : "N");
    out << " tools:" << (lib_json::node_Find(parser.root_node, "tools") ? "Y" : "N");
    out << " messages:";
    lib_json::FNode *messages = lib_json::node_GetArray(parser.root_node, "messages");
    if (messages) {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            lib_json::FNode *content = lib_json::node_GetArray(&message, "content");
            tempstr text;
            if (content) {
                ind_beg(lib_json::node_c_child_curs, block, *content) {
                    if (text == "") {
                        text << lib_json::strptr_Get(&block, "text");
                    }
                }ind_end;
            }
            out << " " << lib_json::strptr_Get(&message, "role") << "(" << text << ")";
        }ind_end;
    }
    atf_comp::Check(tempstr() << "segment " << name, out);
}

// Post the request body in FILE through PROXY, listening at $proxy_port, as a
// call of Claude Code session sid1, wait until the proxy reports the segment it
// wrote, and return the segment ref cc/sid1 then holds.  The client receives
// the whole response before the proxy writes the segment, so the wait is what
// orders the two.
static tempstr PostSessionCall(atf_comp::FProc &proxy, strptr file) {
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "curl -sN -o /dev/null -H 'x-api-key: sk-test' -H 'content-type: application/json'"
                                           << " -H 'X-Claude-Code-Session-Id: sid1' -d @$topdir/test/llt/" << file
                                           << " http://127.0.0.1:$proxy_port/v1/messages"));
    atf_comp::ProcRead(proxy, "llt.record");
    return ReadRef("cc/sid1");
}

// Write the calls of a Claude Code session through llt -proxy as segments,
// import the journal they made into a second repo, and continue the session
// with -eval:
// 1. Start credd as llt.Eval does, llt -replay of test/llt/eval.json, and
//    llt -proxy on a repo whose config sends claude-opus-5-5 to the replay port.
// 2. Post call 1, session1.json, whose messages are [u1], with markers on the
//    system prompt, the tool and u1.  Check that ref cc/sid1 names segment a,
//    whose parent is a root holding the system prompt and tools and no
//    message, and that a holds u1 and the reply.
// 3. Post call 2, session2.json, whose messages are [u1, a1, u2]: a1 is the
//    reply of call 1, and the markers sit on a1 and u2 only.  Call 2 sends the
//    system prompt and u1 as strings, where call 1 sent one-block lists.
//    Check that the ref moved to segment b, whose parent is a, so both calls
//    share one root and the string u1 matches the list u1, and which holds
//    only u2 and the reply.  Check that -log cc/sid1 prints b, a and the root.
// 4. Post call 3, session3.json, whose first message rewrites u1.  Check that
//    segment c forks from the root, and that -log cc/sid1 prints c and the
//    root.
// 5. Run -import of the journal into a second repo.  Check its report row, and
//    check that both repos hold the same segment files and the same ref.
// 6. Run -eval cc/sid1.  Check that the request it sends carries the
//    root's system prompt and tools, without markers, and the messages of c
//    and the new turn, which make segment d.
// 7. Post call 4, session4.json, which continues d with one more turn.  Check
//    that its segment e has parent d, so an -eval segment is indexed too, and
//    holds only the new turn and the reply.
// 8. Run -evallog cc/sid1 on both repos.  Check that the proxy's repo logged
//    calls 1 to 4, each moving cc/sid1 with no dir, and that the imported
//    repo logged none.
// 9. Kill the proxy, llt -replay and credd.
void atf_comp::comptest_llt_Session() {
    atf_comp::FProc &credd = StartCredd();
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/eval.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    atf_comp::FProc &proxy = atf_comp::StartListener("-proxy -repo:$tempdir/repo", "$proxy_port");
    algo::StringAry ids;
    algo::StringAry names;
    tempstr seg_a(PostSessionCall(proxy, "session1.json"));
    lib_json::FParser parser;
    lib_json::JsonParse(parser, algo::FileToString(GetSegmentFile("repo", seg_a), algo::FileFlags()));
    lib_json::JsonParse(parser, "");
    lib_json::FNode *parents = lib_json::node_GetArray(parser.root_node, "parents");
    lib_json::FNode *root = parents ? lib_json::c_child_Find(*parents, 0) : NULL;
    algo::ary_Alloc(ids) = root ? strptr(root->value) : strptr();
    algo::ary_Alloc(names) = "root";
    algo::ary_Alloc(ids) = seg_a;
    algo::ary_Alloc(names) = "a";
    CheckSegment("root", algo::ary_qFind(ids, 0), ids, names);
    CheckSegment("a", seg_a, ids, names);
    tempstr seg_b(PostSessionCall(proxy, "session2.json"));
    algo::ary_Alloc(ids) = seg_b;
    algo::ary_Alloc(names) = "b";
    CheckSegment("b", seg_b, ids, names);
    CheckLog("cc/sid1", ids, names);
    tempstr seg_c(PostSessionCall(proxy, "session3.json"));
    algo::ary_Alloc(ids) = seg_c;
    algo::ary_Alloc(names) = "c";
    CheckSegment("c", seg_c, ids, names);
    CheckLog("cc/sid1", ids, names);
    atf_comp::Check("import", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt -import:$tempdir/repo/journal -repo:$tempdir/repo2")));
    tempstr list_one(atf_comp::ProcEval("cd $tempdir/repo/segment && find . -type f | sort"));
    tempstr list_two(atf_comp::ProcEval("cd $tempdir/repo2/segment && find . -type f | sort"));
    atf_comp::Check("import.segments", list_one == list_two && list_one != "" ? "same" : "differ");
    tempstr ref_two(algo::Trimmed(algo::FileToString(atf_comp::TempPath("repo2/ref/cc/sid1"), algo::FileFlags())));
    atf_comp::Check("import.ref", NameSegment(ref_two, ids, names));
    tempstr args("-repo:$tempdir/repo -n");
    report::llt_eval turn = CheckEval(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -eval:'Go on' cc/sid1 " << args));
    atf_comp::Check("eval.parent", NameSegment(turn.parent, ids, names));
    tempstr text(ReadJournalWith("Go on"));
    lib_json::FParser journal;
    lib_json::JsonParse(journal, text);
    lib_json::JsonParse(journal, "");
    lib_json::FNode *system = lib_json::node_Find(journal.root_node, "request.body.system");
    lib_json::FNode *tools = lib_json::node_Find(journal.root_node, "request.body.tools");
    tempstr sent;
    lib_json::JsonSerialize(system, sent);
    sent << " ";
    lib_json::JsonSerialize(tools, sent);
    atf_comp::Check("eval.root", sent);
    lib_json::FNode *messages = lib_json::node_GetArray(journal.root_node, "request.body.messages");
    tempstr roles;
    if (messages) {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            roles << lib_json::strptr_Get(&message, "role") << " ";
        }ind_end;
    }
    atf_comp::Check("eval.roles", roles);
    algo::ary_Alloc(ids) = turn.segment;
    algo::ary_Alloc(names) = "d";
    tempstr seg_e(PostSessionCall(proxy, "session4.json"));
    algo::ary_Alloc(ids) = seg_e;
    algo::ary_Alloc(names) = "e";
    CheckSegment("e", seg_e, ids, names);
    tempstr proxy_log(atf_comp::ProcEval("$topdir/$bindir/llt cc/sid1 -evallog -n -repo:$tempdir/repo"));
    ind_beg(algo::Line_curs, line, proxy_log) {
        report::llt_eval row;
        report::llt_eval_ReadStrptrMaybe(row, line);
        atf_comp::Check("evallog", tempstr() << "segment:" << NameSegment(row.segment, ids, names) << " ref:" << row.ref
                        << " dir:" << (row.dir == "" ? "none" : "some"));
    }ind_end;
    tempstr import_log(atf_comp::ProcEval("$topdir/$bindir/llt -evallog -repo:$tempdir/repo2 | wc -l"));
    atf_comp::Check("evallog.import", algo::Trimmed(import_log));
    atf_comp::ProcKill(proxy, SIGTERM);
    atf_comp::ProcWait(proxy, -1);
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
    atf_comp::ProcKill(credd, SIGTERM);
    atf_comp::ProcWait(credd, -1);
}

// Fork a Claude Code session with llt -eval -fork, which signs as the session
// through llt -proxy, and check what the fork sends and what it leaves alone:
// 1. Start llt -replay of test/llt/tooluse.json, a reply that ends in a call to
//    the Read tool, and llt -proxy on a repo whose config sends
//    claude-opus-5-5 to the replay port, and whose secret file is empty, as
//    a failed write leaves it.
// 2. Post fork1.json for session sid1 with a bearer key and two betas.  The
//    call sets thinking, output_config and context_management.
// 3. Ask the proxy for the session with a wrong secret and for an unknown
//    session with the repo's secret.  Check that it answers 403 and 404.
// 4. Attach HEAD to cc/sid1, as the prompt hook does.  Run -eval -fork:sid1
//    with no credd running, so the turn can only sign
//    with the session's key.  Check that the call succeeds, that it sent the
//    session's betas and no session id header, that its body carries the
//    session's model and three settings, and that its user message answers
//    the open tool call before the text.
// 5. Check that ref cc/sid1 still names the session's own segment, though
//    HEAD is attached to it, and that HEAD stays attached.
// 6. Run -eval -fork:nosuch, a session with no ref.  Check that it fails and
//    names the ref.
// 7. Run -eval with no expression, -ref or -fork, while HEAD is attached to
//    cc/sid1, and -eval on nil with -ref:cc/sid1.  Check that each fails and
//    names the session's ref, and that cc/sid1 still names the session's own
//    segment.
// 8. Make the secret file readable by others, and run -eval -fork:sid1.  Check that it fails and
//    names the file.
// 9. Kill the proxy and llt -replay.
void atf_comp::comptest_llt_Fork() {
    atf_comp::LltIsolateHome();
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/tooluse.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    algo::StringToFile("", atf_comp::TempPath("repo/secret"));
    atf_comp::FProc &proxy = atf_comp::StartListener("-proxy -repo:$tempdir/repo", "$proxy_port");
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "curl -sN -o /dev/null -H 'authorization: Bearer tok-sid1' -H 'content-type: application/json'"
                                           << " -H 'anthropic-beta: beta-a,beta-b' -H 'X-Claude-Code-Session-Id: sid1'"
                                           << " -d @$topdir/test/llt/fork1.json http://127.0.0.1:$proxy_port/v1/messages"));
    atf_comp::ProcRead(proxy, "llt.record");
    tempstr seg_a(ReadRef("cc/sid1"));
    tempstr wrong(atf_comp::ProcEval("curl -s -o /dev/null -w '%{http_code}' -H 'x-llt-secret: wrong' http://127.0.0.1:$proxy_port/llt/fork/sid1"));
    atf_comp::Check("fork.wrong_secret", wrong);
    tempstr unknown(atf_comp::ProcEval("curl -s -o /dev/null -w '%{http_code}' -H \"x-llt-secret: $$(cat $tempdir/repo/secret)\" http://127.0.0.1:$proxy_port/llt/fork/nosuch"));
    atf_comp::Check("fork.unknown_session", unknown);
    tempstr head_path(atf_comp::TempPath("wt/.git/llt/HEAD"));
    algo::CreateDirRecurse(algo::GetDirName(head_path));
    algo::StringToFile("ref: cc/sid1\n", head_path);
    tempstr out(atf_comp::ProcEval("$topdir/$bindir/llt -eval:'Ask' -fork:sid1 -repo:$tempdir/repo -port:$proxy_port -n"));
    atf_comp::Check("fork.rows", tempstr() << algo::ary_N(ReadEvalRows(out)));
    lib_json::FParser journal;
    lib_json::JsonParse(journal, ReadJournalWith("\"Ask\""));
    lib_json::JsonParse(journal, "");
    tempstr head(lib_json::strptr_Get(journal.root_node, "request.headers.anthropic-beta"));
    head << " session:" << (lib_json::node_Find(journal.root_node, "request.headers.X-Claude-Code-Session-Id") ? "sent" : "none");
    atf_comp::Check("fork.head", head);
    tempstr fields;
    fields << lib_json::strptr_Get(journal.root_node, "request.body.model");
    lib_json::FNode *body = lib_json::node_Find(journal.root_node, "request.body");
    if (body) {
        ind_beg(lib_json::node_c_child_curs, field, *body) {
            if (field.value == "thinking" || field.value == "output_config" || field.value == "context_management") {
                fields << " ";
                lib_json::JsonSerialize(&field, fields);
            }
        }ind_end;
    }
    atf_comp::Check("fork.fields", fields);
    lib_json::FNode *messages = lib_json::node_GetArray(journal.root_node, "request.body.messages");
    lib_json::FNode *last = NULL;
    if (messages) {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            last = &message;
        }ind_end;
    }
    lib_json::FNode *content = last ? lib_json::node_GetArray(last, "content") : NULL;
    tempstr blocks;
    if (content) {
        ind_beg(lib_json::node_c_child_curs, block, *content) {
            blocks << lib_json::strptr_Get(&block, "type") << "(" << lib_json::strptr_Get(&block, "tool_use_id") << lib_json::strptr_Get(&block, "text") << ") ";
        }ind_end;
    }
    atf_comp::Check("fork.turn", blocks);
    atf_comp::Check("fork.session_ref", tempstr() << (ReadRef("cc/sid1") == seg_a ? "kept" : "moved")
                    << " head:" << algo::Trimmed(algo::FileToString(head_path, algo::FileFlags())));
    tempstr noref(atf_comp::ProcEval("$topdir/$bindir/llt -eval:'Ask' -fork:nosuch -repo:$tempdir/repo -port:$proxy_port -n 2>&1; echo rc:$$?"));
    atf_comp::Check("fork.no_ref", algo::Trimmed(noref));
    tempstr bare(atf_comp::ProcEval("$topdir/$bindir/llt -eval:'Ask' -repo:$tempdir/repo -n 2>&1; echo rc:$$?"));
    atf_comp::Check("session.bare", algo::Trimmed(bare));
    tempstr session_ref(atf_comp::ProcEval("$topdir/$bindir/llt -eval:'Ask' nil -ref:cc/sid1 -repo:$tempdir/repo -n 2>&1; echo rc:$$?"));
    atf_comp::Check("session.ref", algo::Trimmed(session_ref));
    atf_comp::Check("session.kept", ReadRef("cc/sid1") == seg_a ? "kept" : "moved");
    atf_comp::ProcEval("chmod 644 $tempdir/repo/secret");
    tempstr open(atf_comp::ProcEval("$topdir/$bindir/llt -eval:'Ask' -fork:sid1 -repo:$tempdir/repo -port:$proxy_port -n 2>&1; echo rc:$$?"));
    atf_comp::Check("fork.open_secret", algo::Trimmed(open));
    atf_comp::ProcKill(proxy, SIGTERM);
    atf_comp::ProcWait(proxy, -1);
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
}

// Write a root and two turns, and print every segment and ref of the repo with
// llt -dump; check the type, parents and model of each segment and the
// segment of each ref:
// 1. Start credd as llt.Eval does, llt -replay of test/llt/eval.json, and
//    llt -proxy on a repo whose config sends claude-opus-5-5 to the replay port.
// 2. Post call 1, session1.json, which writes the root r and the turn a, and
//    moves ref cc/sid1 to a.
// 3. Run -eval:two cc/sid1 -ref:demo, which writes the turn b and moves
//    ref demo to b.
// 4. Run -dump, and sort its rows.  Check that r is a root with no parent and
//    no model, that a is a turn with parent r, that b is a turn with parent a
//    and the model -eval asked, that cc/sid1 holds a and that demo holds b.
// 5. Run -show demo^, which names a by a revision.  Check that the output
//    spans several lines and parses as JSON, and that it is a turn with
//    parent r.
// 6. Run -context demo.  Check that it parses as JSON, that it holds the
//    keys system, tools and messages in this order, that the system text is
//    session1.json's without its cache_control, and that the messages are
//    the four of a and b, user and assistant in turn.
// 7. Run -eval:three cc/sid1 -ref:fork, which writes the turn c, a
//    sibling of b.  Run -show on five ranges, naming each segment by its
//    first user text.  Check that ..demo prints r, a, b; that cc/sid1..demo
//    prints b; that fork..demo prints b, past the fork point a; that
//    demo..cc/sid1 prints none; and that demo~1..demo prints b.
// 8. Run -log demo with no -n.  Check that it names b demo, a cc/sid1 (one
//    step from it, two from demo) and r cc/sid1~1.  Run -name on c, which
//    HEAD and fork both hold, and check that HEAD wins; with -n, check that
//    -name prints c's id.  Check that the name of r resolves back to r.
// 9. Kill the proxy, llt -replay and credd.
void atf_comp::comptest_llt_Dump() {
    atf_comp::FProc &credd = StartCredd();
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/eval.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    atf_comp::FProc &proxy = atf_comp::StartListener("-proxy -repo:$tempdir/repo", "$proxy_port");
    algo::StringAry ids;
    algo::StringAry names;
    tempstr seg_a(PostSessionCall(proxy, "session1.json"));
    lib_json::FParser parser;
    lib_json::JsonParse(parser, algo::FileToString(GetSegmentFile("repo", seg_a), algo::FileFlags()));
    lib_json::JsonParse(parser, "");
    lib_json::FNode *parents = lib_json::node_GetArray(parser.root_node, "parents");
    lib_json::FNode *root = parents ? lib_json::c_child_Find(*parents, 0) : NULL;
    algo::ary_Alloc(ids) = root ? strptr(root->value) : strptr();
    algo::ary_Alloc(names) = "r";
    algo::ary_Alloc(ids) = seg_a;
    algo::ary_Alloc(names) = "a";
    algo::StringAry rows = ReadEvalRows(atf_comp::ProcEval("$topdir/$bindir/llt -eval:two cc/sid1 -ref:demo -n"
                                                           " -repo:$tempdir/repo"));
    report::llt_eval turn;
    report::llt_eval_ReadStrptrMaybe(turn, algo::ary_N(rows) > 0 ? strptr(algo::ary_qFind(rows, 0)) : strptr());
    algo::ary_Alloc(ids) = turn.segment;
    algo::ary_Alloc(names) = "b";
    tempstr out(atf_comp::ProcEval("$topdir/$bindir/llt -dump -n -repo:$tempdir/repo | sort"));
    ind_beg(algo::Line_curs, line, out) {
        atf_comp::Check("dump", NameSegment(DropRefTime(line), ids, names));
    }ind_end;
    tempstr show(atf_comp::ProcEval("$topdir/$bindir/llt -show demo^ -repo:$tempdir/repo"));
    lib_json::FParser show_parser;
    lib_json::JsonParse(show_parser, show);
    lib_json::JsonParse(show_parser, "");
    lib_json::FNode *show_parents = lib_json::node_GetArray(show_parser.root_node, "parents");
    lib_json::FNode *show_parent = show_parents ? lib_json::c_child_Find(*show_parents, 0) : NULL;
    atf_comp::Check("show_multiline", algo::FindChar(show, '\n') != -1 ? "Y" : "N");
    atf_comp::Check("show", NameSegment(tempstr() << "type:" << lib_json::strptr_Get(show_parser.root_node, "type")
                                        << "  parent:" << (show_parent ? strptr(show_parent->value) : strptr()), ids, names));
    tempstr context(atf_comp::ProcEval("$topdir/$bindir/llt -context demo -repo:$tempdir/repo"));
    lib_json::FParser context_parser;
    lib_json::JsonParse(context_parser, context);
    lib_json::JsonParse(context_parser, "");
    tempstr key;
    if (context_parser.root_node) {
        ind_beg(lib_json::node_c_child_curs, field, *context_parser.root_node) {
            key << (key != "" ? "," : "") << field.value;
        }ind_end;
    }
    atf_comp::Check("context_key", key);
    lib_json::FNode *system = lib_json::node_GetArray(context_parser.root_node, "system");
    lib_json::FNode *system_block = system ? lib_json::c_child_Find(*system, 0) : NULL;
    cstring system_text;
    lib_json::JsonSerialize(system_block, system_text);
    atf_comp::Check("context_system", system_text);
    tempstr role;
    lib_json::FNode *messages = lib_json::node_GetArray(context_parser.root_node, "messages");
    if (messages) {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            role << (role != "" ? "," : "") << lib_json::strptr_Get(&message, "role");
        }ind_end;
    }
    atf_comp::Check("context_role", role);
    algo::StringAry fork_rows = ReadEvalRows(atf_comp::ProcEval("$topdir/$bindir/llt -eval:three cc/sid1 -ref:fork -n"
                                                                " -repo:$tempdir/repo"));
    report::llt_eval fork;
    report::llt_eval_ReadStrptrMaybe(fork, algo::ary_N(fork_rows) > 0 ? strptr(algo::ary_qFind(fork_rows, 0)) : strptr());
    algo::ary_Alloc(ids) = fork.segment;
    algo::ary_Alloc(names) = "c";
    ind_beg(algo::Sep_curs, range, "..demo cc/sid1..demo fork..demo demo..cc/sid1 demo~1..demo", ' ') {
        tempstr range_out(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -show " << range << " -repo:$tempdir/repo"
                                             << " | jq -r 'if .type == \"root\" then \"root\" else .messages[0].content[0].text end'"
                                             << " | paste -sd,"));
        atf_comp::Check(tempstr() << "range " << range, algo::Trimmed(range_out));
    }ind_end;
    tempstr named(atf_comp::ProcEval("$topdir/$bindir/llt demo -log -f:ssim -repo:$tempdir/repo"));
    ind_beg(algo::Line_curs, line, named) {
        report::llt_log log;
        report::llt_log_ReadStrptrMaybe(log, line);
        atf_comp::Check("name", tempstr() << "segment:" << log.segment << " parent:" << log.parent);
    }ind_end;
    algo_lib::Set(atf_comp::_db.R, "$forkseg", fork.segment);
    algo_lib::Set(atf_comp::_db.R, "$rootseg", algo::ary_qFind(ids, 0));
    atf_comp::Check("name c", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt $forkseg -name -repo:$tempdir/repo")));
    atf_comp::Check("name c -n", NameSegment(algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt $forkseg -name -n -repo:$tempdir/repo")), ids, names));
    atf_comp::Check("name r", NameSegment(algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt $$($topdir/$bindir/llt $rootseg -name -repo:$tempdir/repo) -name -n"
                                                                           " -repo:$tempdir/repo")), ids, names));
    atf_comp::ProcKill(proxy, SIGTERM);
    atf_comp::ProcWait(proxy, -1);
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
    atf_comp::ProcKill(credd, SIGTERM);
    atf_comp::ProcWait(credd, -1);
}

// Write the hook object that Claude Code's UserPromptSubmit hook hands llt,
// for session sid1, the worktree $tempdir/wt and the prompt PROMPT, to file
// NAME under the test's temp directory, and run llt -snapshot on it.  Return
// what the run printed on stdout.
static tempstr RunSnapshot(strptr name, strptr prompt) {
    tempstr hook;
    hook << "{\"session_id\":\"sid1\",\"hook_event_name\":\"UserPromptSubmit\",\"cwd\":";
    lib_json::JsonSerializeString(algo::GetFullPath(atf_comp::TempPath("wt")), hook);
    hook << ",\"prompt\":";
    lib_json::JsonSerializeString(prompt, hook);
    hook << "}\n";
    algo::StringToFile(hook, atf_comp::TempPath(name));
    tempstr ret(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -snapshot -repo:$tempdir/repo < $tempdir/" << name));
    return ret;
}

// Commit a worktree at a prompt with llt -snapshot, and bind the snapshot
// through llt -proxy to the call that carries the prompt; check the commit,
// the pending file, the snapshot segment, its index line and its ref:
// 1. Isolate HOME and git, by full paths, give git a fixed author and date, commit file f in
//    the scratch worktree, then change f and add the untracked file u.
// 2. Start llt -replay of test/llt/eval.json, and llt -proxy on a repo whose
//    config sends claude-opus-5-5 to the replay port.
// 3. Run -snapshot with the prompt "Say hello" padded with spaces.  Check
//    that it prints nothing, that the pending file of sid1 names the
//    worktree and the prompt, that the commit's parent is HEAD and its tree
//    holds the changed f and u, that ref refs/llt/<commit> holds it, that
//    the worktree's status is unchanged, and that the worktree's llt HEAD is
//    attached to cc/sid1.
// 4. Post call 1, session1.json, whose user message is "Say hello", and wait
//    for the proxy's llt.snapshot line.  Check that the snapshot segment has
//    type snapshot, the root of call 1 as its parent, the commit and the
//    worktree; that index/snapshot holds `<root> <snapshot>`; that ref
//    snap/sid1 holds it; that the pending file is gone; and that the
//    snapshot's context has no messages.
// 5. Run -snapshot with the prompt "Something else", and post call 2,
//    session2.json, whose new user message is "And again".  Check that the
//    pending file stays and that ref snap/sid1 did not move.
// 6. Remove index/snapshot and run -reindex.  Check that the file holds the
//    line of step 4 again.
// 7. Kill the proxy and llt -replay.
void atf_comp::comptest_llt_Snapshot() {
    atf_comp::LltIsolateHome();
    tempstr wt(algo::GetFullPath(atf_comp::TempPath("wt")));
    atf_comp::SetVar("WTABS", wt);
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_DIR, "$WTABS/.git");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_WORK_TREE, "$WTABS");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_AUTHOR_NAME, "llt");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_AUTHOR_EMAIL, "llt@localhost");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_COMMITTER_NAME, "llt");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_COMMITTER_EMAIL, "llt@localhost");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_AUTHOR_DATE, "2026-01-01T00:00:00Z");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_COMMITTER_DATE, "2026-01-01T00:00:00Z");
    algo::StringToFile("one\n", atf_comp::TempPath("wt/f"));
    atf_comp::ProcEval("git add f");
    atf_comp::ProcEval("git commit -q -m init");
    algo::StringToFile("two\n", atf_comp::TempPath("wt/f"));
    algo::StringToFile("new\n", atf_comp::TempPath("wt/u"));
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/eval.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    atf_comp::FProc &proxy = atf_comp::StartListener("-proxy -repo:$tempdir/repo", "$proxy_port");
    tempstr out(RunSnapshot("hook1.json", "  Say hello \n"));
    atf_comp::Check("snapshot stdout", out == "" ? "empty" : "printed");
    atf_comp::Check("snapshot HEAD", algo::Trimmed(algo::FileToString(atf_comp::TempPath("wt/.git/llt/HEAD"), algo::FileFlags())));
    lib_json::FParser pending;
    lib_json::JsonParse(pending, algo::FileToString(atf_comp::TempPath("repo/pending/sid1"), algo::FileFlags()));
    lib_json::JsonParse(pending, "");
    tempstr commit(lib_json::strptr_Get(pending.root_node, "commit"));
    algo::StringAry ids;
    algo::StringAry names;
    algo::ary_Alloc(ids) = commit;
    algo::ary_Alloc(names) = "c1";
    algo::ary_Alloc(ids) = wt;
    algo::ary_Alloc(names) = "wt";
    atf_comp::Check("pending", NameSegment(tempstr() << "dir:" << lib_json::strptr_Get(pending.root_node, "dir")
                                           << " prompt:" << strptr_ToSsim(lib_json::strptr_Get(pending.root_node, "prompt")), ids, names));
    tempstr git("git");
    tempstr head(algo::Trimmed(atf_comp::ProcEval(tempstr() << git << " rev-parse HEAD")));
    tempstr parent(algo::Trimmed(atf_comp::ProcEval(tempstr() << git << " rev-parse " << commit << "^")));
    atf_comp::Check("commit parent", parent == head && head != "" ? "HEAD" : "other");
    atf_comp::Check("commit f", algo::Trimmed(atf_comp::ProcEval(tempstr() << git << " show " << commit << ":f")));
    atf_comp::Check("commit u", algo::Trimmed(atf_comp::ProcEval(tempstr() << git << " show " << commit << ":u")));
    atf_comp::Check("commit ref", NameSegment(algo::Trimmed(atf_comp::ProcEval(tempstr() << git << " for-each-ref --format='%(refname) %(objectname)' refs/llt")), ids, names));
    atf_comp::Check("status", algo::Trimmed(atf_comp::ProcEval(tempstr() << git << " status --short")));
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "curl -sN -o /dev/null -H 'x-api-key: sk-test' -H 'content-type: application/json'"
                                           << " -H 'X-Claude-Code-Session-Id: sid1' -d @$topdir/test/llt/session1.json"
                                           << " http://127.0.0.1:$proxy_port/v1/messages"));
    atf_comp::ProcRead(proxy, "llt.snapshot");
    tempstr snap(ReadRef("snap/sid1"));
    tempstr seg_a(ReadRef("cc/sid1"));
    lib_json::FParser turn;
    lib_json::JsonParse(turn, algo::FileToString(GetSegmentFile("repo", seg_a), algo::FileFlags()));
    lib_json::JsonParse(turn, "");
    lib_json::FNode *parents = lib_json::node_GetArray(turn.root_node, "parents");
    lib_json::FNode *root = parents ? lib_json::c_child_Find(*parents, 0) : NULL;
    algo::ary_Alloc(ids) = root ? strptr(root->value) : strptr();
    algo::ary_Alloc(names) = "root";
    algo::ary_Alloc(ids) = snap;
    algo::ary_Alloc(names) = "snap";
    lib_json::FParser segment;
    lib_json::JsonParse(segment, algo::FileToString(GetSegmentFile("repo", snap), algo::FileFlags()));
    lib_json::JsonParse(segment, "");
    lib_json::FNode *snap_parents = lib_json::node_GetArray(segment.root_node, "parents");
    lib_json::FNode *snap_parent = snap_parents ? lib_json::c_child_Find(*snap_parents, 0) : NULL;
    atf_comp::Check("snapshot segment", NameSegment(tempstr() << "type:" << lib_json::strptr_Get(segment.root_node, "type")
                                                    << " parent:" << (snap_parent ? strptr(snap_parent->value) : strptr())
                                                    << " commit:" << lib_json::strptr_Get(segment.root_node, "commit")
                                                    << " dir:" << lib_json::strptr_Get(segment.root_node, "dir"), ids, names));
    atf_comp::Check("index/snapshot", NameSegment(algo::Trimmed(algo::FileToString(atf_comp::TempPath("repo/index/snapshot"), algo::FileFlags())), ids, names));
    atf_comp::Check("pending after bind", algo::FileQ(atf_comp::TempPath("repo/pending/sid1")) ? "present" : "gone");
    CheckContext("snap/sid1");
    RunSnapshot("hook2.json", "Something else");
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "curl -sN -o /dev/null -H 'x-api-key: sk-test' -H 'content-type: application/json'"
                                           << " -H 'X-Claude-Code-Session-Id: sid1' -d @$topdir/test/llt/session2.json"
                                           << " http://127.0.0.1:$proxy_port/v1/messages"));
    atf_comp::ProcRead(proxy, "llt.record");
    atf_comp::Check("pending after another prompt", algo::FileQ(atf_comp::TempPath("repo/pending/sid1")) ? "present" : "gone");
    atf_comp::Check("snap ref after another prompt", NameSegment(ReadRef("snap/sid1"), ids, names));
    tempstr line(algo::FileToString(atf_comp::TempPath("repo/index/snapshot"), algo::FileFlags()));
    atf_comp::ProcEval("rm $tempdir/repo/index/snapshot");
    atf_comp::ProcEval("$topdir/$bindir/llt -reindex -repo:$tempdir/repo");
    tempstr again(algo::FileToString(atf_comp::TempPath("repo/index/snapshot"), algo::FileFlags()));
    atf_comp::Check("reindex snapshot", again == line && line != "" ? "same line" : "differs");
    atf_comp::ProcKill(proxy, SIGTERM);
    atf_comp::ProcWait(proxy, -1);
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
}

// Run llt with ARGS on the scratch repo, and log each report.llt_ref row it
// prints by its ref: the segment as the name NAMES gives it at the index in
// IDS of the id that the row's short id names, whether the row has a time, and
// the user text.  Return the time of the row of ref TIMED, or an empty string
// when no row names it.
static tempstr CheckRef(strptr args, algo::StringAry &ids, algo::StringAry &names, strptr timed) {
    tempstr out = atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -repo:$tempdir/repo -f:ssim " << args);
    tempstr ret;
    ind_beg(algo::Line_curs, line, out) {
        report::llt_ref ref;
        if (report::llt_ref_ReadStrptrMaybe(ref, line)) {
            tempstr segment(ref.segment);
            ind_beg(algo::StringAry_ary_curs, id, ids) {
                if (algo::EndsWithQ(ref.segment, "%") && algo::StartsWithQ(id, algo::FirstN(strptr(ref.segment), int(ch_N(ref.segment)) - 1))) {
                    segment = id;
                }
            }ind_end;
            atf_comp::Check(ref.ref, tempstr() << "segment:" << NameSegment(segment, ids, names)
                            << " time:" << (ref.time.value != 0 ? "Y" : "N") << " user:" << ref.user);
            if (ref.ref == timed) {
                ret << ref.time;
            }
        }
    }ind_end;
    return ret;
}

// Set refs to text segments stored at known times, and list them:
// 1. Write files f1, f2 and f3, and set ref b to @f1, a/x to @f2, c to @f3,
//    d to c, and u to nil.  Set the times of the three text segments one
//    second apart, f1 first.
// 2. Run -list.  Check that it prints c and d, which share the newest segment,
//    in name order, then a/x, then b, then u, which holds nil and has no time.
// 3. Run -list -after: with the time of a/x.  Check that it keeps c, d and a/x.
// 4. Run -list -before: with the time of a/x.  Check that it keeps a/x, b and
//    u.
// 5. Run -list -ref:a/%.  Check that it keeps a/x, the one ref the regx
//    matches.
// 6. Run -list with no -f.  Check that it prints a table whose header names
//    the fields of report.llt_ref and whose u row shows - for an empty cell;
//    leave out the time, which prints in the local time zone.
// 7. Run -name -n on the short id that -list -f:ssim shows for b.  Check that
//    it is 8 characters and a %, and that it names f1's segment.
void atf_comp::comptest_llt_List() {
    algo::StringAry ids;
    algo::StringAry names;
    strptr ref[] = {"b", "a/x", "c"};
    for (int i = 0; i < 3; i++) {
        tempstr file(atf_comp::TempPath(tempstr() << "f" << i + 1));
        algo::StringToFile(tempstr() << "text " << i + 1 << "\n", file);
        report::llt_ref row;
        tempstr out(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -repo:$tempdir/repo -set:" << ref[i] << " @" << file));
        report::llt_ref_ReadStrptrMaybe(row, algo::Trimmed(out));
        algo::ary_Alloc(ids) = row.segment;
        algo::ary_Alloc(names) = tempstr() << "f" << i + 1;
    }
    atf_comp::ProcEval("$topdir/$bindir/llt -repo:$tempdir/repo -set:d c");
    atf_comp::ProcEval("$topdir/$bindir/llt -repo:$tempdir/repo -set:u nil");
    SetSegmentTime(ids);
    tempstr time(CheckRef("-list", ids, names, "a/x"));
    CheckRef(tempstr() << "-list -after:" << time, ids, names, "");
    CheckRef(tempstr() << "-list -before:" << time, ids, names, "");
    CheckRef("-list -ref:a/%", ids, names, "");
    tempstr table(atf_comp::ProcEval("$topdir/$bindir/llt -repo:$tempdir/repo -list | awk '/^(REF|u) / {print $$1, $$2, $$3, $$5, $$6}'"));
    ind_beg(algo::Line_curs, line, table) {
        atf_comp::Check("table", algo::Trimmed(line));
    }ind_end;
    report::llt_ref row_b;
    tempstr out(atf_comp::ProcEval("$topdir/$bindir/llt -repo:$tempdir/repo -list -f:ssim | grep 'ref:b '"));
    report::llt_ref_ReadStrptrMaybe(row_b, algo::Trimmed(out));
    tempstr named(algo::Trimmed(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt " << row_b.segment << " -name -n -repo:$tempdir/repo")));
    atf_comp::Check("short id", tempstr() << ch_N(row_b.segment) << " " << NameSegment(named, ids, names));
}

// Return the segment that HEAD holds in the test's repo, as -set prints it
// when it writes ref probe to HEAD, named by NAMES at the index of its id in
// IDS.
static tempstr ProbeHead(algo::StringAry &ids, algo::StringAry &names) {
    report::llt_ref row;
    tempstr out(atf_comp::ProcEval("$topdir/$bindir/llt -repo:$tempdir/repo -set:probe HEAD"));
    report::llt_ref_ReadStrptrMaybe(row, algo::Trimmed(out));
    return NameSegment(row.segment, ids, names);
}

// Attach HEAD to refs and detach it, and check what HEAD holds:
// 1. Isolate HOME and git.  Write files f1 and f2, and set ref a to @f1 and
//    ref b to @f2.
// 2. Run -attach a.  Check that it prints the row of a, that the HEAD file
//    holds "ref: a", and that HEAD holds f1.
// 3. Set a to @f2.  Check that HEAD follows a to f2 and stays attached.
// 4. Run -attach b%, a pattern.  Check that the HEAD file holds "ref: b".
// 5. Run -attach a~0, a revision that names no ref.  Check that the HEAD file
//    holds f2's id; set a to @f1, and check that HEAD stays on f2.
// 6. Run -attach HEAD and -attach with no expression.  Check that each run
//    fails.
void atf_comp::comptest_llt_Attach() {
    atf_comp::LltIsolateHome();
    algo::StringAry ids;
    algo::StringAry names;
    for (int i = 0; i < 2; i++) {
        tempstr file(atf_comp::TempPath(tempstr() << "f" << i + 1));
        algo::StringToFile(tempstr() << "text " << i + 1 << "\n", file);
        report::llt_ref row;
        tempstr out(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -repo:$tempdir/repo -set:" << (i == 0 ? "a" : "b") << " @" << file));
        report::llt_ref_ReadStrptrMaybe(row, algo::Trimmed(out));
        algo::ary_Alloc(ids) = row.segment;
        algo::ary_Alloc(names) = tempstr() << "f" << i + 1;
    }
    tempstr head_path(atf_comp::TempPath("wt/.git/llt/HEAD"));
    report::llt_ref row;
    report::llt_ref_ReadStrptrMaybe(row, algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt -repo:$tempdir/repo -attach a")));
    atf_comp::Check("attach a", tempstr() << row.ref << " " << algo::Trimmed(algo::FileToString(head_path, algo::FileFlags()))
                    << " " << ProbeHead(ids, names));
    atf_comp::ProcEval("$topdir/$bindir/llt -repo:$tempdir/repo -set:a @$tempdir/f2");
    atf_comp::Check("move a", tempstr() << algo::Trimmed(algo::FileToString(head_path, algo::FileFlags())) << " " << ProbeHead(ids, names));
    atf_comp::ProcEval("$topdir/$bindir/llt -repo:$tempdir/repo -attach b%");
    atf_comp::Check("attach b%", algo::Trimmed(algo::FileToString(head_path, algo::FileFlags())));
    atf_comp::ProcEval("$topdir/$bindir/llt -repo:$tempdir/repo -attach a~0");
    tempstr detached(NameSegment(algo::Trimmed(algo::FileToString(head_path, algo::FileFlags())), ids, names));
    atf_comp::ProcEval("$topdir/$bindir/llt -repo:$tempdir/repo -set:a @$tempdir/f1");
    atf_comp::Check("detach", tempstr() << detached << " " << ProbeHead(ids, names));
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -repo:$tempdir/repo -attach HEAD"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/$bindir/llt -repo:$tempdir/repo -attach"), 1);
}

// Write the journal file NAME under the day folder 2026-11-10 of the scratch
// journal $tempdir/j: a 200 call whose request headers are the json object
// HEADERS, whose body is the json text BODY, and whose response is the
// response test/llt/eval.json holds, with request id req_NAME and the usage
// -analyze charges.
static void WriteSideJournal(strptr name, strptr headers, strptr body) {
    lib_json::FParser replay;
    lib_json::JsonParse(replay, algo::FileToString("test/llt/eval.json", algo::FileFlags()));
    lib_json::JsonParse(replay, "");
    tempstr text;
    text << "{\"status\":200,\"model\":\"claude-opus-5-5\",\"usage\":{\"input_tokens\":12,\"output_tokens\":1}"
         << ",\"request\":{\"method\":\"POST\",\"uri\":\"/v1/messages\",\"headers\":" << headers
         << ",\"body\":" << body << "},\"response\":{\"headers\":{\"request-id\":\"req_" << name << "\"},\"body\":";
    lib_json::JsonSerializeString(lib_json::strptr_Get(replay.root_node, "response.body"), text);
    text << "}}\n";
    tempstr dir(atf_comp::TempPath("j/2026-11-10"));
    algo::CreateDirRecurse(dir);
    algo::StringToFile(text, algo::DirFileJoin(dir, name));
}

// Return the json text of a request body whose system text is SYSTEM, which
// has one tool when TOOL is set, and whose messages are the json list
// MESSAGES.
static tempstr GetSideBody(strptr system, bool tool, strptr messages) {
    tempstr ret;
    ret << "{\"model\":\"claude-opus-5-5\",\"max_tokens\":64,\"system\":[{\"type\":\"text\",\"text\":";
    lib_json::JsonSerializeString(system, ret);
    ret << "}],\"tools\":[" << (tool ? "{\"name\":\"Read\",\"input_schema\":{\"type\":\"object\"}}" : "") << "]"
        << ",\"messages\":" << messages << "}";
    return ret;
}

// Import the calls of two sessions, among them side calls, and list the refs
// they move with each session's name:
// 1. Write sessions S and T, whose ids share their first 8 characters.  S
//    makes a main call, a jobstate call, a suggest call, a subagent call with
//    agent id A, a7d1265db94e7f843, and a second main call whose last message
//    holds only text in a tag.  T makes one main call, whose message the
//    user sent mid-turn after Claude Code's lead line.  Write S's transcript, whose last
//    customTitle is mytitle, and T's, which names no title and runs in
//    /x/wt/demo.
// 2. Run -import.  Check that the refs it wrote are agent/S/A, cc/S, cc/T,
//    jobstate/S and suggest/S, so no side call moved cc/S.
// 3. Run -list.  Check each row's ref, session and user text: cc/S and cc/T
//    show their ids cut to 10 characters and a %, since 8 and 9 match both;
//    agent/S/A, jobstate/S and suggest/S show S cut to 8 characters and a
//    %, and A cut to 8 characters and a %; S's name is
//    mytitle and T's is demo; cc/S shows the text of S's first call, past
//    the tagged text of the last; cc/T shows the message past the lead line.
// 4. Run -list -session:mytitle and -list -session: with T's id.  Check that
//    the first keeps the four refs of S and the second keeps cc/T.
// 5. Link the journal into the repo, and run -analyze -session:demo and
//    -analyze -session:mytitle.  Check that the first charges T's one call
//    and the second S's five.
// 6. Run -name -n on cc/11111111-2% and check that it names the segment cc/S
//    holds.  Run it on cc/11111111%, and check that it fails because two refs
//    match.  Run it on cc/11111111-2, and check that it fails and names the %.
// 7. Run -log -session:x, -log -after:2026-11-10 and -dump -f:ssim, and check
//    that each fails and names the remedy.
void atf_comp::comptest_llt_Sidecall() {
    strptr sid_s("11111111-2222-3333-4444-555555555555");
    strptr sid_t("11111111-9999-3333-4444-555555555555");
    tempstr head_s;
    head_s << "{\"X-Claude-Code-Session-Id\":\"" << sid_s << "\"}";
    tempstr head_t;
    head_t << "{\"X-Claude-Code-Session-Id\":\"" << sid_t << "\"}";
    tempstr head_agent;
    head_agent << "{\"X-Claude-Code-Session-Id\":\"" << sid_s << "\",\"x-claude-code-agent-id\":\"a7d1265db94e7f843\"}";
    strptr hello("[{\"role\":\"user\",\"content\":\"Say hello\"}]");
    WriteSideJournal("100000.000000-claude-opus-5-5.json", head_s, GetSideBody("You are terse.", true, hello));
    WriteSideJournal("100001.000000-claude-opus-5-5.json", head_s,
                     GetSideBody("A user kicked off a Claude Code agent to do a coding task", false,
                                 "[{\"role\":\"user\",\"content\":\"Current state: working\"}]"));
    WriteSideJournal("100002.000000-claude-opus-5-5.json", head_s,
                     GetSideBody("You are terse.", true, "[{\"role\":\"user\",\"content\":\"Say hello\"},"
                                 "{\"role\":\"assistant\",\"content\":\"hi\"},"
                                 "{\"role\":\"user\",\"content\":\"[SUGGESTION MODE: suggest]\"}]"));
    WriteSideJournal("100003.000000-claude-opus-5-5.json", head_agent,
                     GetSideBody("You are an agent.", true, "[{\"role\":\"user\",\"content\":\"Find files\"}]"));
    WriteSideJournal("100004.000000-claude-opus-5-5.json", head_s,
                     GetSideBody("You are terse.", true, "[{\"role\":\"user\",\"content\":\"Say hello\"},"
                                 "{\"role\":\"assistant\",\"content\":\"hi\"},"
                                 "{\"role\":\"user\",\"content\":\"<system-reminder>r</system-reminder>\"}]"));
    WriteSideJournal("100005.000000-claude-opus-5-5.json", head_t, GetSideBody("You are terse.", true,
                                                                               "[{\"role\":\"user\",\"content\":\"The user sent a new message while you were working:\\nCount to three\\n\\nThis is how Claude Code surfaces messages.\"}]"));
    tempstr projects(atf_comp::TempPath("home/.claude/projects/p"));
    algo::CreateDirRecurse(projects);
    algo::StringToFile(tempstr() << "{\"type\":\"custom-title\",\"customTitle\":\"old\"}\n{\"cwd\":\"/x/wt/harness\"}\n"
                       << "{\"type\":\"custom-title\",\"customTitle\":\"mytitle\"}\n", DirFileJoin(projects, tempstr() << sid_s << ".jsonl"));
    algo::StringToFile("{\"cwd\":\"/x/wt/other\"}\n{\"cwd\":\"/x/wt/demo\"}\n", DirFileJoin(projects, tempstr() << sid_t << ".jsonl"));
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/home");
    RunQuiet("$topdir/$bindir/llt -import:$tempdir/j -repo:$tempdir/repo", 0);
    tempstr refs(atf_comp::ProcEval("cd $tempdir/repo/ref && find . -type f | sort | tr '\\n' ' '"));
    atf_comp::Check("refs", refs);
    tempstr out(atf_comp::ProcEval("$topdir/$bindir/llt -list -f:ssim -repo:$tempdir/repo | sort"));
    ind_beg(algo::Line_curs, line, out) {
        report::llt_ref ref;
        if (report::llt_ref_ReadStrptrMaybe(ref, line)) {
            atf_comp::Check("list", tempstr() << ref.ref << " session:" << ref.session << " user:" << ref.user);
        }
    }ind_end;
    strptr filter[] = {"mytitle", sid_t};
    for (int i = 0; i < 2; i++) {
        tempstr kept(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -list -f:ssim -session:" << filter[i]
                                        << " -repo:$tempdir/repo | sort"));
        tempstr kept_ref;
        ind_beg(algo::Line_curs, line, kept) {
            report::llt_ref ref;
            if (report::llt_ref_ReadStrptrMaybe(ref, line)) {
                kept_ref << " " << ref.ref;
            }
        }ind_end;
        atf_comp::Check(tempstr() << "session " << (i == 0 ? "name" : "id"), algo::Trimmed(kept_ref));
    }
    atf_comp::ProcEval("ln -s ../j $tempdir/repo/journal");
    strptr charged[] = {"demo", "mytitle"};
    for (int i = 0; i < 2; i++) {
        tempstr report(atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -analyze -session:" << charged[i]
                                          << " -repo:$tempdir/repo"));
        int n_request = 0;
        ind_beg(algo::Line_curs, line, report) {
            report::llt_model model;
            if (report::llt_model_ReadStrptrMaybe(model, line)) {
                n_request += model.n_request;
            }
        }ind_end;
        atf_comp::Check(tempstr() << "analyze " << charged[i], tempstr() << "n_request:" << n_request);
    }
    tempstr held(algo::Trimmed(algo::FileToString(atf_comp::TempPath(tempstr() << "repo/ref/cc/" << sid_s), algo::FileFlags())));
    tempstr named(algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt cc/11111111-2% -name -n -repo:$tempdir/repo")));
    atf_comp::Check("short.name", named == held && held != "" ? "cc/S" : "other");
    tempstr ambiguous(atf_comp::ProcEval("$topdir/$bindir/llt cc/11111111% -name -repo:$tempdir/repo 2>&1", 1));
    atf_comp::Check("short.ambiguous", algo::FindStr(ambiguous, "more than one ref") >= 0 ? "refused" : "accepted");
    tempstr bare(atf_comp::ProcEval("$topdir/$bindir/llt cc/11111111-2 -name -repo:$tempdir/repo 2>&1", 1));
    atf_comp::Check("short.bare", algo::FindStr(bare, "ends in %") >= 0 ? "refused with remedy" : "other");
    tempstr session(atf_comp::ProcEval("$topdir/$bindir/llt -log -session:x -repo:$tempdir/repo 2>&1", 1));
    atf_comp::Check("session", algo::FindStr(session, "llt cc/<session> -log") >= 0 ? "refused with remedy" : "other");
    tempstr after(atf_comp::ProcEval("$topdir/$bindir/llt -log -after:2026-11-10 -repo:$tempdir/repo 2>&1", 1));
    atf_comp::Check("after", algo::FindStr(after, "llt.after") >= 0 ? "refused" : "other");
    tempstr format(atf_comp::ProcEval("$topdir/$bindir/llt -dump -f:ssim -repo:$tempdir/repo 2>&1", 1));
    atf_comp::Check("format", algo::FindStr(format, "llt.f") >= 0 ? "refused" : "other");
}

// Run llt -tasks at revision REV of the scratch repo, and log each task row.
static void CheckTask(strptr rev) {
    tempstr out = atf_comp::ProcEval(tempstr() << "$topdir/$bindir/llt -repo:$tempdir/repo -tasks " << rev);
    bool some = algo::FindStr(out, "report.llt_task") >= 0;
    atf_comp::Check(tempstr() << rev << ".rows", some ? "some" : "none");
    ind_beg(algo::Line_curs, line, out) {
        report::llt_task task;
        if (report::llt_task_ReadStrptrMaybe(task, line)) {
            atf_comp::Check(tempstr() << rev << "." << task.task, tempstr() << "status:" << task.status << " owner:" << task.owner
                            << " blocked_by:" << task.blocked_by << " subject:" << task.subject);
        }
    }ind_end;
}

// Import a session that plans with the task tools, and replay its tasks:
// 1. Run -import of test/llt/tasks, three calls of session t1.  Call 1
//    asks for four TaskCreate calls; call 2 sends their results, where the
//    harness made tasks 1 to 3 and denied the second create, and asks for
//    four TaskUpdate calls; call 3 sends the results of the first three, as a
//    user who interrupts the fourth would leave them.
// 2. Run -tasks at cc/t1~2, the segment of call 1.  Check that it prints no
//    task, since no result has come.
// 3. Run -tasks at cc/t1^.  Check that it prints Build, Ship and Docs as
//    tasks 1 to 3, pending, and no task for the denied create.
// 4. Run -tasks at cc/t1.  Check that task 1 is in progress and owned by me,
//    not completed, since its last update has no result; that task 2 is
//    blocked by task 1; and that task 3, deleted, prints no row.
void atf_comp::comptest_llt_Tasks() {
    atf_comp::Check("import", algo::Trimmed(atf_comp::ProcEval("$topdir/$bindir/llt -import:$topdir/test/llt/tasks -repo:$tempdir/repo")));
    CheckTask("cc/t1~2");
    CheckTask("cc/t1^");
    CheckTask("cc/t1");
}

// Return TEXT with each occurrence of FROM written as TO.
static tempstr ReplaceText(strptr text, strptr from, strptr to) {
    tempstr ret;
    strptr rest = text;
    int at = from != "" ? algo::FindStr(rest, from) : -1;
    while (at >= 0) {
        ret << algo::FirstN(rest, at) << to;
        rest = algo::RestFrom(rest, at + ch_N(from));
        at = algo::FindStr(rest, from);
    }
    ret << rest;
    return ret;
}

// Return the path of the directory DIR with every link resolved, as a process that stands in
// it reads its own directory.
tempstr atf_comp::LltRealDir(strptr dir) {
    char *real = realpath(Zeroterm(tempstr() << dir), NULL);
    tempstr ret(real ? strptr(real) : dir);
    free(real);
    return ret;
}

// Run llt with ARGS in the checkout $tempdir/wt, after the shell words PREFIX, check that it
// exits EXIT, and check under NAME each line it prints, with the test's directory and the
// checkout written as $tempdir and $topdir.  An llt.run_step row of an llp.invoke leaves out
// the size of its answer, a path whose length differs between hosts.
void atf_comp::LltCheckRun(strptr name, strptr prefix, strptr args, int exit) {
    tempstr out(atf_comp::ProcEval(tempstr() << "cd $tempdir/wt && " << prefix << "$topdir/$bindir/llt " << args, exit));
    tempstr tempdir(atf_comp::LltRealDir(atf_comp::Subst("$tempdir")));
    tempstr topdir(atf_comp::LltRealDir(atf_comp::Subst("$topdir")));
    ind_beg(algo::Line_curs, line, out) {
        algo::Tuple tuple;
        bool invoke = algo::Tuple_ReadStrptrMaybe(tuple, line) && tuple.head.value == "llt.run_step"
            && algo::attr_GetString(tuple, "kind") == "llp.invoke";
        int at = algo::FindStr(line, "  nbyte:");
        strptr kept = invoke && at >= 0 ? algo::FirstN(line, at) : line;
        atf_comp::Check(name, ReplaceText(ReplaceText(kept, tempdir, "$tempdir"), topdir, "$topdir"));
    }ind_end;
}

// Carry out llp procedures with llt -run and no session: a stub tool asks each kind of request,
// scripted answers and a recorded model reply answer them, and each refusal ends a run:
// 1. Start credd and llt -replay of test/llt/eval.json as llt.Eval does, and point
//    claude-opus-5-5 of the repo at it.  Name the test's directory by its absolute path, since
//    each run stands in the checkout $tempdir/wt.  Write the settings of the checkout, whose
//    WorktreeCreate hook is test/llt/stub/hook, and answer files.
// 2. Run test/llt/stub/tool from its first step with -answer.  Check that each step reads the
//    answer before it, that EnterWorktree moves the run into wt/feature and ExitWorktree back,
//    that the llp.tell prints, and that the report counts five steps and exit code 0.
// 3. Run the agent step with no -answer and test/llt/stub/claude first on PATH.  Check that the
//    next step reads the report without its ``` fence.
// 4. Run two aievals with no -answer under -ref:judge.  Check that each reads the recorded
//    reply, that ref judge holds a chain of two segments, that the run wrote no HEAD, and that
//    the report names ref judge and the cost of two calls.
// 5. Start llt -replay of test/llt/tooluse.json, a reply that stops for a tool call, for a
//    second repo, and run one aieval there.  Check that it fails with llt.run_tooluse.
// 6. Check that each refusal prints its error and exits 1: a second request over -maxstep:1
//    (llt.run_maxstep); an agent answer that lacks the key its schema requires
//    (llt.run_schema); a row of another kind (llt.run_answerkind); a row left over
//    (llt.run_unused); an ask with no terminal, under setsid (llt.run_noterminal);
//    SendMessage (llt.run_tool); two requests (llt.run_tworequest); a line that begins with
//    llp. and reads as no request (llt.run_badline); and -answer without -run (llt.run).
// 7. Kill both llt -replay and credd.
void atf_comp::comptest_llt_Run() {
    atf_comp::FProc &credd = StartCredd();
    algo_lib::Set(atf_comp::_db.R, "$abstemp", atf_comp::LltRealDir(atf_comp::Subst("$tempdir")));
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$abstemp/home");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_DIR, "$abstemp/wt/.git");
    atf_comp::SetEnv(algo_lib::dev_envvar_GIT_WORK_TREE, "$abstemp/wt");
    atf_comp::FProc &replay = atf_comp::StartListener("-replay:$topdir/test/llt/eval.json", "$replay_port");
    SetServer("repo", "claude-opus-5-5", "http://127.0.0.1:$replay_port");
    algo::CreateDirRecurse(atf_comp::TempPath("wt/.claude"));
    tempstr settings;
    settings << "{\"hooks\":{\"WorktreeCreate\":[{\"hooks\":[{\"type\":\"command\",\"command\":";
    lib_json::JsonSerializeString(atf_comp::Subst("$topdir/test/llt/stub/hook"), settings);
    settings << "}]}]}}\n";
    algo::StringToFile(settings, atf_comp::TempPath("wt/.claude/settings.json"));
    tempstr aieval("llt.run_answer  kind:llp.aieval  answer:hello\n");
    tempstr ask("llt.run_answer  kind:llp.ask  answer:yes\n");
    tempstr agent("llt.run_answer  kind:llp.agent  answer:'{\"n\":3}'\n");
    algo::StringToFile(tempstr() << aieval << ask << agent, atf_comp::TempPath("answer"));
    algo::StringToFile(tempstr() << ask << "llt.run_answer  kind:llp.agent  answer:'{\"m\":3}'\n", atf_comp::TempPath("badschema"));
    algo::StringToFile(ask, atf_comp::TempPath("wrongkind"));
    algo::StringToFile(tempstr() << aieval << ask << agent << ask, atf_comp::TempPath("extra"));
    tempstr repo("-repo:$abstemp/repo -run:'$topdir/test/llt/stub/tool ");
    atf_comp::LltCheckRun("script", "", tempstr() << repo << "start' -answer:$abstemp/answer", 0);
    atf_comp::LltCheckRun("agent", "PATH=$topdir/test/llt/stub:$$PATH ", tempstr() << repo << "agent'", 0);
    atf_comp::LltCheckRun("judge", "", tempstr() << repo << "judge' -ref:judge", 0);
    tempstr chain(atf_comp::ProcEval("$topdir/$bindir/llt judge -log -f:ssim -repo:$tempdir/repo | grep -c llt_log"));
    atf_comp::Check("judge.chain", algo::Trimmed(chain));
    atf_comp::Check("judge.HEAD", algo::FileQ(atf_comp::TempPath("wt/.git/llt/HEAD")) ? "written" : "absent");
    atf_comp::FProc &tooluse = atf_comp::StartListener("-replay:$topdir/test/llt/tooluse.json", "$tooluse_port");
    SetServer("repo2", "claude-opus-5-5", "http://127.0.0.1:$tooluse_port");
    atf_comp::LltCheckRun("tooluse", "", "-repo:$abstemp/repo2 -ref:judge -run:'$topdir/test/llt/stub/tool judge'", 1);
    atf_comp::LltCheckRun("maxstep", "", tempstr() << repo << "start' -answer:$abstemp/answer -maxstep:1", 1);
    atf_comp::LltCheckRun("schema", "", tempstr() << repo << "ask' -answer:$abstemp/badschema", 1);
    atf_comp::LltCheckRun("answerkind", "", tempstr() << repo << "start' -answer:$abstemp/wrongkind", 1);
    atf_comp::LltCheckRun("unused", "", tempstr() << repo << "start' -answer:$abstemp/extra", 1);
    atf_comp::LltCheckRun("noterminal", "setsid -w ", tempstr() << repo << "ask'", 1);
    atf_comp::LltCheckRun("send", "", tempstr() << repo << "send'", 1);
    atf_comp::LltCheckRun("two", "", tempstr() << repo << "two'", 1);
    atf_comp::LltCheckRun("bad", "", tempstr() << repo << "bad'", 1);
    atf_comp::LltCheckRun("norun", "", "-repo:$abstemp/repo -answer:$abstemp/answer", 1);
    atf_comp::ProcKill(tooluse, SIGTERM);
    atf_comp::ProcWait(tooluse, -1);
    atf_comp::ProcKill(replay, SIGTERM);
    atf_comp::ProcWait(replay, -1);
    atf_comp::ProcKill(credd, SIGTERM);
    atf_comp::ProcWait(credd, -1);
}
