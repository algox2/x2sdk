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
// Target: lib_ams (lib) -- Library for AMS middleware, supporting file format & messaging
// Exceptions: NO
// Source: cpp/lib_ams/fdin.cpp
//

#include "include/algo.h"
#include "include/lib_ams.h"

// Inline step, input band, every pass while the stdin reader list holds a row:
// read one newline-delimited line from stdin, parse it as an ams message, and
// write one parsed ams.MsgHeader to the c_shm_stdin ring (prsup on a server, the
// loopback on a stdio peer).  A line that parses as neither is wrapped in an
// InputLineMsg.  A message written to the loopback is read back by cd_poll_read
// later in the same pass.  A line whose target ring was never found is dropped,
// counted in n_fdin_drop_notgt, and traced in verbose mode.
//
// Arming: the descriptor is registered with epoll edge-triggered and the iohook
// callback is cd_fdin_read_Insert, so arriving bytes arm the step.
// BeginReadStdin registers once, because one descriptor takes one registration.
// Disarming: the buffer refill reaching EAGAIN removes the record.  A full target
// ring removes it as backpressure: the parse succeeded, WriteMsg found no budget,
// n_fdin_pushback is incremented, and the line stays in the buffer unparsed.
// Quantum: one line and one reader record per pass, so a stdio peer moves one
// message per main-loop pass.  It is a control path, not a data path.
// The waker after a pushback is UpdateBudget, which re-arms every stdin reader
// when the write limit of any ring this process writes advances.  No timer calls
// it, so a process with a silent stdin and nothing else to write stays stopped
// until a byte arrives.
void lib_ams::cd_fdin_read_Step() {
    lib_ams::FFdin &fdin = *cd_fdin_read_RotateFirst();
    algo::strptr msgstr = in_GetMsg(fdin);
    if (msgstr.elems) {
        bool processed=true;
        ary_RemoveAll(_db.fdin_buf);
        (void)ams::MsgHeaderMsgs_ReadMsg(msgstr, _db.fdin_buf);
        if (!_db.fdin_buf.ary_n) {
            lib_ams::InputLineMsg_FmtByteAry(_db.fdin_buf, lib_ams::_db.proc_id, msgstr);
        }
        ams::MsgHeader *tgt_msg = (ams::MsgHeader*)_db.fdin_buf.ary_elems;
        if (!tgt_msg) {
            // message wasn't parsed
        } else if (!_db.c_shm_stdin) {
            _db.trace.n_fdin_drop_notgt++;
        } else if (!write_Get(_db.c_shm_stdin->flags)) {
            // must be writable
        } else if (WriteMsg(*_db.c_shm_stdin,*tgt_msg)) {
            _db.trace.n_fdin_posted++;
        } else {
            _db.trace.n_fdin_pushback++;
            verblog(lib_ams::_db.proc_id<<" shmblocked "<<_db.c_shm_stdin->grp_id<<", write budget "<<lib_ams::GetBudget(*_db.c_shm_stdin));
            cd_fdin_read_Remove(fdin);
            processed=false;
        }
        if (processed) {
            in_SkipMsg(fdin);
        }
    }
}

// Armed step, work band, while the cd_fdin_eof list holds rows: read the stdin
// reader record whose buffer will carry no further message and delete it.  Write
// an ams.TerminateMsg to the c_shm_stdin ring and drop the loopback ring from the
// poll list.  Once both are gone, MainLoop has no input source from the stdio
// path, and an app with no other shm peers exits naturally.
//
// Arming: the generated buffer code inserts the record into cd_fdin_eof from
// cd_fdin_read_Step when the buffer holds no complete message and the descriptor
// is at end of file.  This step runs before cd_fdin_read in the pass, so the end
// is serviced a pass after the one that saw it.  A process launched over a pipe
// its parent holds open sets exit_on_fdin_eof and calls _exit here, because the
// end of its stdin means its parent is gone.  Deleting the record closes its
// descriptor and withdraws the epoll registration (fildes_Cleanup).
void lib_ams::cd_fdin_eof_Step() {
    lib_ams::FFdin &fdin = *cd_fdin_eof_RemoveFirst();
    if (&fdin == _db.c_fdin_stdin) {
        _db.c_fdin_stdin = NULL;
        _db.stdin_eof = true;
    }
    // Deleting the record closes the descriptor and withdraws its epoll registration,
    // since ~FFdin reaches fildes_Cleanup.
    fdin_Delete(fdin);
    // A proc spawned over a pipe its parent holds open treats stdin EOF as "my parent is
    // gone" and exits at once; its gateway connection would otherwise keep MainLoop alive.
    if (lib_ams::_db.exit_on_fdin_eof) {
        verblog(lib_ams::_db.proc_id<<": stdin closed, exiting");
        _exit(0);
    }
    // Translate stdin EOF into an ams.TerminateMsg on the outbound stream, so the
    // standard shutdown path runs.  An app with no c_shm_stdin exits through the drop below.
    if (_db.c_shm_stdin && write_Get(_db.c_shm_stdin->flags)) {
        // The reader record is deleted right below, so queue the send: a drop on a full ring
        // would leave the process up with its input gone.
        ams::TerminateMsg_FmtAlloc(lib_ams::GetAllocQueue(*_db.c_shm_stdin), ams::ProcId());
    }
    if (_db.c_loopback_shm) {
        cd_poll_read_Remove(*_db.c_loopback_shm);
        _db.c_loopback_shm = NULL;
    }
}

// Begin reading ams control messages from stdin.  lib_ams::Init takes it for a
// stdio peer, and an interactive process takes it when it opens its shms.  Stdin
// is one descriptor with one epoll registration, so the second caller joins the
// reader the first one made.  A call after stdin's end (_db.stdin_eof) does nothing,
// because cd_fdin_eof_Step closed descriptor 0 and the number may now name another file.
void lib_ams::BeginReadStdin() {
    if (!_db.c_fdin_stdin && !_db.stdin_eof) {
        lib_ams::FFdin &fdin = fdin_Alloc();
        fdin_XrefMaybe(fdin);
        algo::Fildes fd(0);
        algo::SetBlockingMode(fd,false);
        in_BeginRead(fdin,fd);
        _db.c_fdin_stdin = &fdin;
    }
}
