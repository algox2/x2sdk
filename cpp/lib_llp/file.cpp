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
// Target: lib_llp (lib) -- The llp file: a tool asks its reqs there, a harness answers them, checked
// Exceptions: yes
// Source: cpp/lib_llp/file.cpp
//
// The llp file (txt/protocol/llp/README.md): one append-only file of llp.req
// rows per invocation of a procedure, which the tool and the harness fill in
// together.  A req's value is its rows folded in file order, an attribute of
// a later row over the same attribute of an earlier one.  Every row ends with
// its state, so a row a crash or a full disk tore reads no state, and the fold
// skips it.  A run of the tool holds a POSIX write lock on the file from Open
// until it exits; closing any descriptor of a file drops the POSIX locks the
// process holds on it, so the process that holds the lock reads and writes
// the file only through _db.lock.

#include "include/algo.h"
#include "include/lib_llp.h"
#include <fcntl.h>

// Refuse PATH unless it names an llp file: the name of a file ends in .llp
static void CheckPath(strptr path) {
    vrfy(algo::EndsWithQ(path, ".llp") && algo::StripDirName(path) != ".llp", tempstr()
         << "lib_llp.path" << Keyval("path", path) << Keyval("comment", "name the invocation's file <name>.llp"));
}

// Return the pid of the process whose POSIX lock on the file of FD conflicts
// with a write lock, 0 when none does.
static i32 GetLockHolder(algo::Fildes fd) {
    struct flock lk;
    algo::ZeroBytes(lk);
    lk.l_type = F_WRLCK;
    lk.l_whence = SEEK_SET;
    i32 ret = 0;
    if (fcntl(fd.value, F_GETLK, &lk) == 0 && lk.l_type != F_UNLCK) {
        ret = lk.l_pid;
    }
    return ret;
}

// True when PATH names the file whose run lock this process holds: the same
// device and inode, whatever the spelling of the path.
static bool MatchLockFile(strptr path) {
    bool ret = false;
    if (ValidQ(lib_llp::_db.lock.fd)) {
        struct stat have;
        struct stat want;
        tempstr fname(path);
        ret = fstat(lib_llp::_db.lock.fd.value, &have) == 0
            && stat(Zeroterm(fname), &want) == 0
            && have.st_dev == want.st_dev
            && have.st_ino == want.st_ino;
    }
    return ret;
}

// Fold LINE, a whole line of an llp file, into the reqs: a row of llp.req
// that names its req and ends in a state sets the attributes it carries on
// that req, and its first row creates the req.  Any other line is skipped: a
// row a crash tore lacks its trailing state.
static void ApplyRow(strptr line) {
    algo::Tuple tuple;
    llp::State state;
    bool ok = algo::Tuple_ReadStrptrMaybe(tuple, line) && tuple.head.value == "llp.req";
    algo::Attr *key = ok ? algo::attr_Find(tuple, "req") : NULL;
    algo::Attr *last = ok && attrs_N(tuple) > 0 ? &attrs_qLast(tuple) : NULL;
    ok = key && key->value != "" && last && last->name == "state";
    ok = ok && llp::value_SetStrptrMaybe(state, last->value);
    if (ok) {
        lib_llp::FReq *freq = lib_llp::ind_req_Find(key->value);
        llp::Req req;
        if (freq) {
            lib_llp::req_CopyOut(*freq, req);
        }
        ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
            (void)llp::Req_ReadFieldMaybe(req, attr.name, attr.value);
        }ind_end;
        if (freq) {
            lib_llp::req_CopyIn(*freq, req);
        } else {
            freq = lib_llp::req_InsertMaybe(req);
            vrfy(freq, algo_lib::_db.errtext);
        }
    }
}

// Read the file FD has open, PATH, from its start, and fold its rows into the
// reqs, which drop what they held.  The bytes after the last newline are a
// row a writer is writing or a crash tore, and stay out.
static void ReadFile(algo::Fildes fd, strptr path) {
    cstring text;
    (void)algo::SeekFile(fd, 0);
    int err = algo::ReadToEnd(fd, text, INT_MAX);
    vrfy(err == 0, tempstr() << "lib_llp.read" << Keyval("path", path) << Keyval("comment", strerror(err)));
    lib_llp::req_RemoveAll();
    lib_llp::_db.path = path;
    strptr whole = algo::FirstN(strptr(text), algo::ch_FindLast(text, '\n').end);
    ind_beg(algo::Line_curs, line, whole) {
        ApplyRow(line);
    }ind_end;
}

// Append ROW, one llp.req tuple, to the file PATH in one write, after a
// newline when the file does not end in one, so a torn row stays a line of
// its own.  The process holding PATH's run lock writes through the locked
// descriptor, since closing another drops the lock.
static void AppendRow(strptr path, strptr row) {
    algo_lib::FFildes own;
    algo::Fildes fd = lib_llp::_db.lock.fd;
    if (!MatchLockFile(path)) {
        tempstr fname(path);
        own.fd = algo::Fildes(open(Zeroterm(fname), O_RDWR | O_APPEND | O_CREAT | O_CLOEXEC, 0644));
        errno_vrfy(ValidQ(own.fd), tempstr() << "lib_llp.open" << Keyval("path", path));
        fd = own.fd;
    }
    tempstr text;
    i64 size = algo::GetFileSize(fd);
    char tail = '\n';
    if (size > 0 && pread(fd.value, &tail, 1, size - 1) != 1) {
        tail = '\n';
    }
    if (tail != '\n') {
        text << "\n";
    }
    text << row << "\n";
    errno_vrfy(algo::WriteFile(fd, (u8*)text.ch_elems, ch_N(text)), tempstr() << "lib_llp.write" << Keyval("path", path));
}

// Append ROW to the file of this run and fold it into the reqs at once
static void WriteRow(strptr row) {
    vrfy(ValidQ(lib_llp::_db.lock.fd), tempstr() << "lib_llp.notopen" << Keyval("comment", "call lib_llp::Open with the file of -llp first"));
    AppendRow(lib_llp::_db.path, row);
    ApplyRow(row);
}

// Return the row that posts WANT, the req KEY: the tool's attributes, its state last
static tempstr GetPostRow(strptr key, llp::Req &want) {
    tempstr row("llp.req");
    row << Keyval("req", key) << Keyval("to", want.to) << Keyval("text", want.text);
    if (want.schema != "") {
        row << Keyval("schema", want.schema);
    }
    if (want.chain != "") {
        row << Keyval("chain", want.chain);
    }
    if (want.model != "") {
        row << Keyval("model", want.model);
    }
    if (want.branch != "") {
        row << Keyval("branch", want.branch);
    }
    row << Keyval("state", "open");
    return row;
}

// Refuse KEY as the key of a req the tool writes: it names a step, never the
// head, and holds no slash, since a child file's name holds it.
static void CheckKey(strptr key) {
    vrfy(key != "" && algo::FindChar(key, '/') < 0 && key != lib_llp::GetName(lib_llp::_db.path), tempstr()
         << "lib_llp.key" << Keyval("req", key) << Keyval("comment", "a req's key is a word other than the invocation's name"));
}

// Return the req KEY of this run's file with TO, TEXT and ATTRS (ssim
// attributes: schema, chain, model, branch), posting it when the file lacks it.  A
// req the file holds with another question fails as llp.mismatch, since one
// key names one question.
static lib_llp::FReq &PostReq(strptr key, strptr to, strptr text, strptr attrs) {
    CheckKey(key);
    algo::Tuple tuple;
    vrfy(algo::Tuple_ReadStrptrMaybe(tuple, tempstr() << "llp.req " << attrs), tempstr() << "lib_llp.attrs" << Keyval("attrs", attrs));
    ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
        vrfy(attr.name == "schema" || attr.name == "chain" || attr.name == "model" || attr.name == "branch", tempstr()
             << "lib_llp.attrs" << Keyval("attr", attr.name) << Keyval("comment", "a req takes schema, chain, model and branch"));
    }ind_end;
    llp::Req want;
    want.to = to;
    want.text = text;
    want.schema = algo::attr_GetString(tuple, "schema");
    want.chain = algo::attr_GetString(tuple, "chain");
    want.model = algo::attr_GetString(tuple, "model");
    want.branch = algo::attr_GetString(tuple, "branch");
    lib_llp::FReq *req = lib_llp::ind_req_Find(key);
    if (!req) {
        WriteRow(GetPostRow(key, want));
        req = lib_llp::ind_req_Find(key);
    }
    vrfy(req && req->to == want.to && req->text == want.text && req->schema == want.schema
         && req->chain == want.chain && req->model == want.model && req->branch == want.branch, tempstr()
         << "llp.mismatch" << Keyval("req", key) << Keyval("path", lib_llp::_db.path)
         << Keyval("comment", "the file holds another question under this key; give each question its own key"));
    return *req;
}

// Return REQ, folded from its rows, as one llp.req row: each attribute that
// holds a value, the key, to and text always, and the state last.
tempstr lib_llp::GetRow(lib_llp::FReq &req) {
    tempstr row("llp.req");
    row << Keyval("req", req.req) << Keyval("to", req.to) << Keyval("text", req.text);
    if (req.schema != "") {
        row << Keyval("schema", req.schema);
    }
    if (req.chain != "") {
        row << Keyval("chain", req.chain);
    }
    if (req.model != "") {
        row << Keyval("model", req.model);
    }
    if (req.branch != "") {
        row << Keyval("branch", req.branch);
    }
    if (req.resp != "") {
        row << Keyval("resp", req.resp);
    }
    row << Keyval("state", req.state);
    return row;
}

// Return the name of the invocation whose file is PATH: the file name with
// no directory and no .llp, which is the key of its head req.
tempstr lib_llp::GetName(strptr path) {
    return tempstr(algo::StripExt(algo::StripDirName(path)));
}

// Return the path of the file of the child procedure that the to:proc req
// KEY of the file PATH starts: <name>.<key>.llp beside PATH.  The name is a
// function of the parent's, so a harness that restarts finds the same child.
tempstr lib_llp::GetChildPath(strptr path, strptr key) {
    return algo::DirFileJoin(algo::GetDirName(path), tempstr() << GetName(path) << "." << key << ".llp");
}

// Start the run of the tool on the llp file PATH, the value of its -llp flag:
// take the file's run lock, creating the file when missing, and read its
// reqs.  Another run that holds the lock fails this one as llp.busy, naming
// its pid, and this run writes nothing.  The lock lasts until Close or exit.
void lib_llp::Open(strptr path) {
    CheckPath(path);
    vrfy(!ValidQ(_db.lock.fd), tempstr() << "lib_llp.open" << Keyval("path", path) << Keyval("held", _db.path)
         << Keyval("comment", "a run opens one llp file"));
    tempstr fname(path);
    algo_lib::FFildes file;
    file.fd = algo::Fildes(open(Zeroterm(fname), O_RDWR | O_APPEND | O_CREAT | O_CLOEXEC, 0644));
    errno_vrfy(ValidQ(file.fd), tempstr() << "lib_llp.open" << Keyval("path", path));
    struct flock lk;
    algo::ZeroBytes(lk);
    lk.l_type = F_WRLCK;
    lk.l_whence = SEEK_SET;
    bool locked = fcntl(file.fd.value, F_SETLK, &lk) == 0;
    int err = errno;
    vrfy(locked || (err != EACCES && err != EAGAIN), tempstr() << "llp.busy" << Keyval("pid", GetLockHolder(file.fd))
         << Keyval("path", path) << Keyval("comment", "another run of this invocation holds the file; let it end"));
    vrfy(locked, tempstr() << "lib_llp.lock" << Keyval("path", path) << Keyval("comment", strerror(err)));
    _db.lock.fd = file.fd;
    file.fd = algo::Fildes();
    ReadFile(_db.lock.fd, path);
}

// End the run of the tool: drop the run lock and the reqs, so the process may
// open another file.  An exit ends the run as well.
void lib_llp::Close() {
    if (ValidQ(_db.lock.fd)) {
        (void)close(_db.lock.fd.value);
    }
    _db.lock.fd = algo::Fildes();
    req_RemoveAll();
    _db.path = "";
}

// Return the req KEY of this run's file, posting it when the file lacks it:
// a question for TO (model, agent, user, tool:<name>, proc) with TEXT and
// ATTRS, ssim attributes among schema, chain and model.  The run waits on it:
// while its state is open, PendingQ is true.  A rerun gets the same req, with
// the answer the harness wrote; a key the file holds with another question
// fails as llp.mismatch.  The reference lasts until Close.
lib_llp::FReq &lib_llp::Ask(strptr key, strptr to, strptr text, strptr attrs DFLTVAL("")) {
    lib_llp::FReq &req = PostReq(key, to, text, attrs);
    req.asked = true;
    return req;
}

// Post TEXT for the user as the req KEY, to:tell, which the run never waits
// on; the harness shows it once and sets it ok, so a rerun shows it no more.
// Its own to value tells it from a to:user question, which the run waits on.
void lib_llp::Tell(strptr key, strptr text) {
    (void)PostReq(key, "tell", text, "");
}

// Keep VALUE under KEY in this run's file, a req no one but the tool answers:
// the tool's memory across runs, which a later run reads with ind_req_Find.
// A value the file holds already writes nothing.
void lib_llp::Note(strptr key, strptr value) {
    CheckKey(key);
    if (!ind_req_Find(key)) {
        WriteRow(tempstr() << "llp.req" << Keyval("req", key) << Keyval("to", "") << Keyval("text", "")
                 << Keyval("resp", value) << Keyval("state", "ok"));
    }
    lib_llp::FReq &req = PostReq(key, "", "", "");
    if (req.resp != value || req.state != llp_State_ok) {
        WriteRow(tempstr() << "llp.req" << Keyval("req", key) << Keyval("resp", value) << Keyval("state", "ok"));
    }
}

// Say whether the procedure holds the land slot of the worktree of BRANCH,
// ON, as the req hold, to:hold, which the tool writes ok itself, so no harness
// answers it; an empty BRANCH names the harness's own worktree.  A harness
// with a land slot (lltui) lets no work but the procedure's own sub-tasks land
// in that worktree while the last hold says Y and the head is open (HoldQ); a
// harness with none reads past it.  A value the file holds already, or a
// release of a file with no hold, writes nothing.
void lib_llp::Hold(bool on, strptr branch DFLTVAL("")) {
    strptr value(on ? "Y" : "N");
    lib_llp::FReq *req = ind_req_Find("hold");
    bool change = req ? req->to != "hold" || req->resp != value || req->branch != branch || req->state != llp_State_ok : on;
    tempstr row;
    row << "llp.req" << Keyval("req", "hold") << Keyval("to", "hold") << Keyval("text", "");
    // a later row overrides only the attributes it carries, so an emptied branch is written
    if (branch != "" || (req && req->branch != "")) {
        row << Keyval("branch", branch);
    }
    row << Keyval("resp", value) << Keyval("state", "ok");
    if (change) {
        WriteRow(row);
    }
}

// True when the procedure of the file Load or Open read holds the land slot of
// the worktree its req hold names: that req says Y (Hold) and its head is open.
bool lib_llp::HoldQ() {
    lib_llp::FReq *req = ind_req_Find("hold");
    lib_llp::FReq *head = ind_req_Find(GetName(_db.path));
    return req && req->to == "hold" && req->resp == "Y" && req->state == llp_State_ok && head && head->state == llp_State_open;
}

// True when a req this run asked for is open: the tool returns from Main, and
// the harness runs it again once it answers.
bool lib_llp::PendingQ() {
    bool ret = false;
    ind_beg(lib_llp::_db_req_curs, req, lib_llp::_db) {
        ret = ret || (req.asked && req.state == llp_State_open);
    }ind_end;
    return ret;
}

// Answer the head of this run's file with RESULT: the procedure ended, ok
void lib_llp::Return(strptr result) {
    WriteRow(tempstr() << "llp.req" << Keyval("req", GetName(_db.path)) << Keyval("resp", result) << Keyval("state", "ok"));
}

// Answer the head of this run's file with WHY: the procedure failed
void lib_llp::Fail(strptr why) {
    WriteRow(tempstr() << "llp.req" << Keyval("req", GetName(_db.path)) << Keyval("resp", why) << Keyval("state", "err"));
}

// Read the llp file PATH into the reqs, each folded from its rows, in the
// order of their first rows: the harness's view of an invocation.  A process
// that holds a run lock reads its own file at Open, and loads no file.
void lib_llp::Load(strptr path) {
    CheckPath(path);
    vrfy(!ValidQ(_db.lock.fd), tempstr() << "lib_llp.held" << Keyval("path", path) << Keyval("held", _db.path)
         << Keyval("comment", "a run that holds an llp file loads no file"));
    tempstr fname(path);
    algo_lib::FFildes file;
    file.fd = algo::Fildes(open(Zeroterm(fname), O_RDONLY | O_CLOEXEC));
    errno_vrfy(ValidQ(file.fd), tempstr() << "lib_llp.open" << Keyval("path", path));
    ReadFile(file.fd, path);
}

// Make PATH the file of an invocation that runs CMD, the harness's part of a
// start: append the head req, to:proc with CMD as its text, unless the file
// holds that head.  A head with another command fails as llp.mismatch.
void lib_llp::Create(strptr path, strptr cmd) {
    CheckPath(path);
    lib_llp::FReq *head = NULL;
    if (algo::FileQ(path)) {
        Load(path);
        head = ind_req_Find(GetName(path));
    }
    llp::Req want;
    want.to = "proc";
    want.text = cmd;
    if (!head) {
        AppendRow(path, GetPostRow(GetName(path), want));
    }
    vrfy(!head || (head->to == "proc" && head->text == cmd), tempstr()
         << "llp.mismatch" << Keyval("req", GetName(path)) << Keyval("path", path)
         << Keyval("comment", "the file starts another command; name this invocation otherwise"));
}

// Write the harness's answer to the req KEY of the file PATH: STATE (ok,
// err, or open to ask again) and RESP, the answer or the error.  An ok
// answer to a req with a schema must follow it, and no answer may hold a
// secret (CheckAnswer); an open state writes RESP only when it holds one, the
// error of the answer the harness asks again for (RetryQ).
void lib_llp::Fill(strptr path, strptr key, llp::State state, strptr resp) {
    Load(path);
    lib_llp::FReq *req = ind_req_Find(key);
    vrfy(req, tempstr() << "lib_llp.noreq" << Keyval("req", key) << Keyval("path", path)
         << Keyval("comment", "no row of the file names this req"));
    cstring answer(resp);
    tempstr err;
    tempstr row("llp.req");
    row << Keyval("req", key);
    if (state != llp_State_open) {
        err = CheckAnswer(state == llp_State_ok ? strptr(req->schema) : strptr(), answer);
        row << Keyval("resp", answer);
    } else if (resp != "") {
        row << Keyval("resp", resp);
    }
    vrfy(err == "", err);
    row << Keyval("state", state);
    AppendRow(path, row);
    ApplyRow(row);
}

// Return the pid of the run that holds the lock of the llp file PATH, 0 when
// none does or the file is missing; this process's own lock names its pid.
i32 lib_llp::HolderPid(strptr path) {
    i32 ret = 0;
    if (MatchLockFile(path)) {
        ret = getpid();
    } else {
        tempstr fname(path);
        algo_lib::FFildes file;
        file.fd = algo::Fildes(open(Zeroterm(fname), O_RDONLY | O_CLOEXEC));
        if (ValidQ(file.fd)) {
            ret = GetLockHolder(file.fd);
        }
    }
    return ret;
}

// Load the llp file PATH and return what its harness does next: done once
// the head holds its answer; answer while a req besides the head is open;
// wait while a run holds the lock; else run the head's command (GetRunCmd).
// A file with no head fails as llp.nohead.
lib_llp::Next lib_llp::GetNext(strptr path) {
    Load(path);
    lib_llp::FReq *head = ind_req_Find(GetName(path));
    vrfy(head, tempstr() << "llp.nohead" << Keyval("path", path)
         << Keyval("comment", "the harness starts an invocation with lib_llp::Create or llt"));
    bool open = false;
    ind_beg(lib_llp::_db_req_curs, req, lib_llp::_db) {
        open = open || (&req != head && req.state == llp_State_open);
    }ind_end;
    lib_llp::Next ret(lib_llp_Next_run);
    if (head->state != llp_State_open) {
        ret = lib_llp_Next_done;
    } else if (open) {
        ret = lib_llp_Next_answer;
    } else if (HolderPid(path) != 0) {
        ret = lib_llp_Next_wait;
    }
    return ret;
}

// Return the command that runs the invocation of the llp file PATH, which
// Load read: the text of its head with -llp:PATH after it.  Its stdin is
// /dev/null, since the tool reads every answer from the file.
tempstr lib_llp::GetRunCmd(strptr path) {
    lib_llp::FReq *head = ind_req_Find(GetName(path));
    vrfy(head && _db.path == path, tempstr() << "llp.nohead" << Keyval("path", path)
         << Keyval("comment", "load the file first"));
    return tempstr() << head->text << " " << strptr_ToBash(tempstr() << "-llp:" << path);
}
