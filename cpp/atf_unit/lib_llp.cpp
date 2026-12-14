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
// Source: cpp/atf_unit/lib_llp.cpp
//
// Unit tests of the llp file of lib_llp (cpp/lib_llp/file.cpp): the fold, the
// tool's Ask across runs, the run lock and the harness's GetNext.

#include "include/atf_unit.h"
#include "include/lib_llp.h"
#include <sys/wait.h>

// Return the path of the llp file NAME in the test's scratch directory, with
// no file there yet
static tempstr GetTestPath(strptr name) {
    tempstr dir("temp/atf_unit/lib_llp");
    algo::CreateDirRecurse(dir);
    tempstr path(algo::DirFileJoin(dir, name));
    (void)algo::DeleteFile(path);
    return path;
}

// Return the number of lines of the file PATH
static int GetNline(strptr path) {
    int ret = 0;
    ind_beg(algo::FileLine_curs, line, path) {
        (void)line;
        ret++;
    }ind_end;
    return ret;
}

// Fold an llp file: a later attribute wins, open reopens, a torn row is skipped.
// 1. Write a head, a req answered twice, a req failed and reopened, a row
//    torn before its state, and a torn last line with no newline.
// 2. Check that the fold holds three reqs, the later answer, the reopened
//    state with the error kept, and nothing of the torn rows.
void atf_unit::unittest_lib_llp_FileFold() {
    tempstr path(GetTestPath("fold.llp"));
    algo::StringToFile("llp.req  req:fold  to:proc  text:\"tool -x\"  state:open\n"
                       "llp.req  req:a  to:model  text:one  state:open\n"
                       "llp.req  req:a  resp:first  state:ok\n"
                       "llp.req  req:a  resp:second  state:ok\n"
                       "llp.req  req:b  to:user  text:two  state:open\n"
                       "llp.req  req:b  resp:failed  state:err\n"
                       "llp.req  req:b  state:open\n"
                       "llp.req  req:c  to:user  text:torn  stat\n"
                       "llp.req  req:a  resp:third  state:ok", path);
    lib_llp::Load(path);
    TESTCMP(lib_llp::req_N(), 3);
    lib_llp::FReq *a = lib_llp::ind_req_Find("a");
    lib_llp::FReq *b = lib_llp::ind_req_Find("b");
    TESTCMP(a && b, true);
    if (a && b) {
        TESTCMP(a->to, "model");
        TESTCMP(a->text, "one");
        TESTCMP(a->resp, "second");
        TESTCMP(a->state, llp_State_ok);
        TESTCMP(b->resp, "failed");
        TESTCMP(b->state, llp_State_open);
    }
    TESTCMP(lib_llp::ind_req_Find("c") == NULL, true);
}

// Ask posts a req once, and a later run gets the answer the harness wrote.
// 1. Create the file; in a first run, ask, tell and note; check the req is
//    open and the run pending.
// 2. Fill the answer as the harness; in a second run, ask, tell and note the
//    same; check the answer, no pending req, that the file grew by the
//    fill row alone, and that the tell went to:tell, still open.
// 3. Return; check that the head holds the result and GetNext says done.
void atf_unit::unittest_lib_llp_FileAsk() {
    tempstr path(GetTestPath("ask.llp"));
    strptr schema("schema:'{\"type\":\"string\"}'");
    lib_llp::Create(path, "tool -x");
    lib_llp::Open(path);
    lib_llp::FReq &first = lib_llp::Ask("judge.1", "model", "Is it good?", schema);
    TESTCMP(first.state, llp_State_open);
    lib_llp::Tell("hello", "Starting");
    lib_llp::Note("round", "1");
    TESTCMP(lib_llp::PendingQ(), true);
    lib_llp::Close();
    int nline = GetNline(path);
    lib_llp::Fill(path, "judge.1", llp_State_ok, "\"yes\"");
    lib_llp::Open(path);
    lib_llp::FReq &second = lib_llp::Ask("judge.1", "model", "Is it good?", schema);
    lib_llp::Tell("hello", "Starting");
    lib_llp::Note("round", "1");
    TESTCMP(second.resp, "\"yes\"");
    TESTCMP(second.state, llp_State_ok);
    TESTCMP(lib_llp::PendingQ(), false);
    TESTCMP(GetNline(path), nline + 1);
    lib_llp::FReq *tell = lib_llp::ind_req_Find("hello");
    TESTCMP(tell && tell->to == "tell" && tell->state == llp_State_open, true);
    lib_llp::Return("good");
    lib_llp::Close();
    TESTCMP(lib_llp::GetNext(path), lib_llp_Next_done);
    lib_llp::FReq *head = lib_llp::ind_req_Find("ask");
    TESTCMP(head && head->resp == "good" && head->state == llp_State_ok, true);
}

// Return the error a run on PATH throws when it asks TEXT under judge.1,
// empty when it throws none
static tempstr GetAskError(strptr path, strptr text) {
    tempstr ret;
    lib_llp::Open(path);
    try {
        (void)lib_llp::Ask("judge.1", "model", text);
    } catch (algo_lib::ErrorX &err) {
        ret = err.str;
    }
    lib_llp::Close();
    return ret;
}

// Ask under a key the file holds with another question fails as llp.mismatch.
// 1. Ask a question under judge.1; check that asking it again passes.
// 2. Ask another question under judge.1; check that it fails as llp.mismatch.
// 3. Create the file again with another command; check llp.mismatch.
void atf_unit::unittest_lib_llp_FileMismatch() {
    tempstr path(GetTestPath("mismatch.llp"));
    lib_llp::Create(path, "tool -x");
    TESTCMP(GetAskError(path, "Is it good?"), "");
    TESTCMP(GetAskError(path, "Is it good?"), "");
    TESTCMP(algo::StartsWithQ(GetAskError(path, "Is it bad?"), "llp.mismatch  req:judge.1"), true);
    tempstr text;
    try {
        lib_llp::Create(path, "tool -y");
    } catch (algo_lib::ErrorX &err) {
        text = err.str;
    }
    TESTCMP(algo::StartsWithQ(text, "llp.mismatch  req:mismatch"), true);
}

// A req and the hold name the branch the harness runs the sub-task in, and a release empties it.
// 1. Ask a req with branch:b; check that it names b, and that asking it with branch:c fails as
//    llp.mismatch.
// 2. Hold with branch b; check that the hold names b and HoldQ says so.
// 3. Release with no branch; check that the hold names none and HoldQ is false.
void atf_unit::unittest_lib_llp_FileBranch() {
    tempstr path(GetTestPath("branch.llp"));
    lib_llp::Create(path, "tool -x");
    lib_llp::Open(path);
    lib_llp::FReq &req = lib_llp::Ask("fix.1", "agent:rewrite", "Fix it", "branch:b");
    TESTCMP(req.branch, "b");
    tempstr text;
    try {
        (void)lib_llp::Ask("fix.1", "agent:rewrite", "Fix it", "branch:c");
    } catch (algo_lib::ErrorX &err) {
        text = err.str;
    }
    TESTCMP(algo::StartsWithQ(text, "llp.mismatch  req:fix.1"), true);
    lib_llp::Hold(true, "b");
    lib_llp::FReq *hold = lib_llp::ind_req_Find("hold");
    TESTCMP(hold && hold->branch == "b" && hold->resp == "Y", true);
    TESTCMP(lib_llp::HoldQ(), true);
    lib_llp::Hold(false);
    hold = lib_llp::ind_req_Find("hold");
    TESTCMP(hold && hold->branch == "" && hold->resp == "N", true);
    TESTCMP(lib_llp::HoldQ(), false);
    lib_llp::Close();
}

// Return the exit code of a child that checks the lock its parent holds on
// PATH: 0 when HolderPid names the parent and Open fails as llp.busy naming it
static int CheckLockChild(strptr path) {
    int ret = 0;
    tempstr text;
    // the descriptor came with the fork; the lock stayed with the parent
    lib_llp::Close();
    if (lib_llp::HolderPid(path) != getppid()) {
        ret = 1;
    }
    try {
        lib_llp::Open(path);
    } catch (algo_lib::ErrorX &err) {
        text = err.str;
    }
    if (ret == 0 && !algo::StartsWithQ(text, tempstr() << "llp.busy  pid:" << getppid() << " ")) {
        ret = 2;
    }
    return ret;
}

// A second run of an llp file fails as llp.busy, and HolderPid names the holder.
// 1. Open the file; check that HolderPid names this process.
// 2. Fork a child that checks HolderPid and a second Open (CheckLockChild);
//    check its exit code and that the file is unchanged.
// 3. Close; check that HolderPid gives 0.
void atf_unit::unittest_lib_llp_FileLock() {
    tempstr path(GetTestPath("lock.llp"));
    lib_llp::Create(path, "tool -x");
    tempstr before(algo::FileToString(path));
    lib_llp::Open(path);
    TESTCMP(lib_llp::HolderPid(path), i32(getpid()));
    pid_t pid = fork();
    if (pid == 0) {
        _exit(CheckLockChild(path));
    }
    int status = 0;
    TESTCMP(waitpid(pid, &status, 0), pid);
    TESTCMP(WIFEXITED(status) ? WEXITSTATUS(status) : -1, 0);
    TESTCMP(algo::FileToString(path), before);
    lib_llp::Close();
    TESTCMP(lib_llp::HolderPid(path), 0);
}

// Run the tool's side of FileNext in a child: open PATH, signal on READY,
// wait for a byte on GO, ask a question, signal again, and hold the lock
// until GO closes.  Return the exit code: 0, or 1 when a call threw.
static int RunNextChild(strptr path, int ready, int go) {
    int ret = 0;
    char c = 0;
    try {
        lib_llp::Open(path);
        ret = write(ready, "1", 1) == 1 ? 0 : 1;
        ret = read(go, &c, 1) == 1 ? ret : 1;
        (void)lib_llp::Ask("why", "user", "Why?");
        ret = write(ready, "2", 1) == 1 ? ret : 1;
        ret = read(go, &c, 1) == 0 ? ret : 1;
    } catch (algo_lib::ErrorX &) {
        ret = 1;
    }
    return ret;
}

// GetNext of an llp file says run, wait, answer and done, each in its case.
// 1. Create the file; check run, the command GetRunCmd gives and the child path.
// 2. Fork a child that opens the file (RunNextChild); check wait while it asks
//    nothing, and answer once it asks, the lock still held.
// 3. Let the child exit; check answer; fill the req; check run; fill the
//    head as a failed run; check done.
void atf_unit::unittest_lib_llp_FileNext() {
    tempstr path(GetTestPath("next.llp"));
    lib_llp::Create(path, "tool -x");
    TESTCMP(lib_llp::GetNext(path), lib_llp_Next_run);
    TESTCMP(lib_llp::GetRunCmd(path), "tool -x -llp:temp/atf_unit/lib_llp/next.llp");
    TESTCMP(lib_llp::GetChildPath(path, "fix"), "temp/atf_unit/lib_llp/next.fix.llp");
    int ready[2];
    int go[2];
    TESTCMP(pipe(ready) == 0 && pipe(go) == 0, true);
    pid_t pid = fork();
    if (pid == 0) {
        (void)close(ready[0]);
        (void)close(go[1]);
        _exit(RunNextChild(path, ready[1], go[0]));
    }
    (void)close(ready[1]);
    (void)close(go[0]);
    char c = 0;
    TESTCMP(read(ready[0], &c, 1), 1);
    TESTCMP(lib_llp::GetNext(path), lib_llp_Next_wait);
    TESTCMP(write(go[1], "x", 1), 1);
    TESTCMP(read(ready[0], &c, 1), 1);
    TESTCMP(lib_llp::GetNext(path), lib_llp_Next_answer);
    (void)close(go[1]);
    int status = 0;
    TESTCMP(waitpid(pid, &status, 0), pid);
    (void)close(ready[0]);
    TESTCMP(WIFEXITED(status) ? WEXITSTATUS(status) : -1, 0);
    TESTCMP(lib_llp::GetNext(path), lib_llp_Next_answer);
    lib_llp::Fill(path, "why", llp_State_ok, "Because");
    TESTCMP(lib_llp::GetNext(path), lib_llp_Next_run);
    lib_llp::Fill(path, "next", llp_State_err, "exit 1");
    TESTCMP(lib_llp::GetNext(path), lib_llp_Next_done);
}
