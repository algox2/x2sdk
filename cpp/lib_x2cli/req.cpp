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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Source: cpp/lib_x2cli/req.cpp
//
// The requests of an app: its reads, its writers and its cluster commands, and the
// dispatch of the gateway's answers to them (reqin.cpp).  lib_x2cli calls them at
// each message it tells the app, each login, outflow and lost connection, before
// the app's own hook; with no request open, a call only wakes (h_wake, which a tool
// leaves unset).  A client that loads lib_x2cli into another language (pyx2,
// napix2) builds its objects on these records: the handlers only change records, and call
// Wake when they change what a caller may wait on.  A client that waits inside the
// main loop sets h_wake to end its wait (pyx2 ends the slice a call waits in).  A
// client that runs the passes from an outer event loop makes its waits here
// (wait.cpp), calls WaitDecide after each pass, and settles each decided wait in
// h_settle (napix2).

#include "include/algo.h"
#include "include/lib_x2cli.h"


// -----------------------------------------------------------------------------

// Return the request id of the app's next request: the process's proc id, which
// lib_ams::InitProcspec sets for a -proc attach and which is 0 over a socket, and the next
// number from 2.  Value 1 is the default request id,
// which names no request, so under proc id 0 an issued id never equals an unissued one.  A txn stamps a userproc's direct read
// with the proc id of its lane and answers under that id (lib_x2prot::UserprocReadreqStamp),
// so an id under another proc id never finds its answer.
x2::RequestId lib_x2cli::NextAppRequestId() {
    lib_x2cli::_db.next_app_request_id.value++;
    return x2::RequestId(lib_ams::_db.proc_id, lib_x2cli::_db.next_app_request_id.value);
}

// Tell the client that a handler changed what a caller may wait on (h_wake).
void lib_x2cli::Wake() {
    lib_x2cli::h_wake_Call();
}

// Return the bytes the reads hold that no caller has taken: the batch each read is
// filling.  A batch the client took is the client's, and is not counted.
u64 lib_x2cli::UntakenBytes() {
    return lib_x2cli::_db.untaken;
}

// Return true when the reads hold readbuf bytes or more untaken.
bool lib_x2cli::ReadFullQ() {
    return lib_x2cli::UntakenBytes() >= lib_x2cli::_db.readbuf;
}

// -----------------------------------------------------------------------------

// A connection drained its out-buffer: a publish may wait for it, held or in a
// caller, and it reaches the app as no message.
void lib_x2cli::ReqOutflow() {
    lib_x2cli::WriteWakeRoom();
    lib_x2cli::Wake();
}

// A connection logged in: wake, since a caller may wait for the login, send the
// commands that waited for it (CmdStartHeld), and start
// the resume of a checkpoint reader whose run the client armed (CkptArm), whose
// first request may go out now and not before.
void lib_x2cli::ReqAuthOk() {
    lib_x2cli::Wake();
    lib_x2cli::WaitDueProc();
    lib_x2cli::WriteWakeNoconn();
    lib_x2cli::CmdStartHeld();
    if (lib_x2cli::_db.c_ckpt && lib_x2cli::_db.ckpt_armed) {
        lib_x2cli::CkptBegin();
    }
}

// The connection CONN dropped: settle the acked publishes.  When it retires, its
// commands end (CmdDisconnect), the writers stalled on its grants wake, and the
// room its out-buffer held comes free (WriteWakeRoom), all in ConnRetire.
void lib_x2cli::ReqDisconnect(lib_x2cli::FConn &conn) {
    lib_x2cli::WriteDisconnect(conn);
}

// Return why the reads may not hold READBUF bytes that no caller has taken, or an
// empty string when they may: a batch indexes its records by u32 offset, and a pass
// may read past readbuf, so readbuf stays at half the range.  A client asks before
// it loads anything, so a refused connect leaves the process as it was.
tempstr lib_x2cli::GetReadbufError(u64 readbuf) {
    tempstr ret;
    if (readbuf > (2ull << 30)) {
        ret << "readbuf " << readbuf << " is above 2 GiB, the most a read may hold untaken";
    }
    return ret;
}

// Start serving requests once the client began its connect: the reads may hold READBUF
// bytes no caller has taken (GetReadbufError).
void lib_x2cli::ReqStart(u64 readbuf) {
    vrfy(lib_x2cli::GetReadbufError(readbuf) == "", lib_x2cli::GetReadbufError(readbuf));
    lib_x2cli::_db.readbuf = readbuf;
    lib_x2cli::_db.made = true;
}

// Ask to leave the cluster once every writer has sent what it holds, or at
// DEADLINE (none when zero), whichever comes first (LeaveMaybe).
void lib_x2cli::LeaveRequest(algo::SchedTime deadline) {
    lib_x2cli::_db.leave_req = true;
    lib_x2cli::_db.leave_at = deadline.value != 0 ? deadline : algo::SchedTime(u64(INT64_MAX));
}

// Leave the cluster when a leave was asked for and no writer holds or owes
// anything, or its deadline came: every connection is closed and none is dialed
// again.  A client whose caller never waits calls it before and after each pass.
void lib_x2cli::LeaveMaybe() {
    bool go = lib_x2cli::_db.leave_req && !lib_x2cli::_db.left
        && (!lib_x2cli::WriteBusyQ() || algo::CurrSchedTime() >= lib_x2cli::_db.leave_at);
    if (go) {
        lib_x2cli::Leave();
        lib_x2cli::_db.left = true;
        lib_x2cli::WaitDueProc();
    }
}

// Record whether the library gave up the connection for good (ENDED), as the
// client that runs the loop learns it; the change marks every wait due, since
// each fails once the connection ended.
void lib_x2cli::ReqEndSet(bool ended) {
    if (ended != lib_x2cli::_db.ended) {
        lib_x2cli::_db.ended = ended;
        lib_x2cli::WaitDueAll();
    }
}
