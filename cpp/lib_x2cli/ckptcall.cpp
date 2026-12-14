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
// Source: cpp/lib_x2cli/ckptcall.cpp
//
// The checkpoint reader, as a binding (napix2, pyx2) runs it: a program reads its
// inputs into a state, emits records on its outputs, and writes the state down as a
// checkpoint, so that a restart resumes from the last checkpoint with no record lost
// or read twice.  lib_x2cli runs the sequence (cpp/lib_x2cli/ckpt.cpp) and asks the
// app four things through the hooks h_ckpt_input, h_ckpt_state, h_ckpt_snap and
// h_ckpt_reset.  Each binding sets the hooks itself and calls its program's callback
// from them.  This file holds what both bindings call around the hooks: arm and stop
// the sequence, test its state, and number the outputs.  A binding sets in_ckptcall
// for the length of each callback, so ReadDrop and WriteDrop defer a release that a
// callback asks for until the step has ended.

#include "include/algo.h"
#include "include/lib_x2cli.h"


// -----------------------------------------------------------------------------

// Return true when the checkpoint sequence can go on: a callback has not failed.
bool lib_x2cli::CkptLiveQ() {
    return lib_x2cli::_db.c_ckpt && !lib_x2cli::_db.c_ckpt->failed;
}

// Return the stream position of the input message h_ckpt_input is handed, on its stream
// FCkpt.c_cur: CkptRecord advances c_cur's resume past the message before the call.
// Valid only inside the input hook: c_cur outlives the call, so elsewhere the value is stale.
u64 lib_x2cli::CkptInputSeq() {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream *cur = ckpt ? ckpt->c_cur : NULL;
    return cur && cur->resume.value > 0 ? cur->resume.value - 1 : 0;
}

// Return the partition position of the input message being dispatched
// (FCkpt.part_seq) as an Entry holds it, 0 when the message has none.
u64 lib_x2cli::CkptPartSeq() {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    return ckpt && x2::SeqPresentQ(ckpt->part_seq) ? ckpt->part_seq.value : 0;
}

// Return true when the library has finished the stop that CkptStop or a SIGTERM
// asked for.  A stop takes no checkpoint: it waits for an open snapshot run to
// close and a held cut to go out, and gives the client's records their time to
// leave.
bool lib_x2cli::CkptStoppedQ() {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    return ckpt && ckpt->stop_time != algo::UnTime() && algo::CurrUnTime() >= ckpt->stop_time;
}

// Arm the checkpoint reader: the client's callbacks are in place, so the sequence
// may begin.  It begins now when a session is logged in, else at the login.  Before
// the arm no record reaches the client, so none is taken while no callback can
// read it, and no checkpoint counts it as read.
void lib_x2cli::CkptArm() {
    lib_x2cli::_db.ckpt_armed = true;
    if (lib_x2cli::_db.c_ckpt && lib_x2cli::MainConn()) {
        lib_x2cli::CkptBegin();
    }
}

// Ask the checkpoint reader to stop, as a SIGTERM does: the library finishes an
// open snapshot run, lets a held cut go out and then ends the main loop.  A
// client whose signals its language handles (napix2) calls it from its handler.
void lib_x2cli::CkptStop() {
    if (lib_x2cli::_db.c_ckpt) {
        lib_x2cli::_db.c_ckpt->sig_stop = true;
    }
}

// Add NAME to the streams the checkpoint reader emits to, as the next output:
// CkptOut numbers them in the order they are added.
void lib_x2cli::CkptOutput(algo::strptr name) {
    lib_x2cli::c_ckptout_Insert(lib_x2cli::CkptAddOutput(name));
}

// Return output OUT, an index into the outputs in the order CkptOutput added
// them, or NULL when there is no such output.
lib_x2cli::FCkptstream *lib_x2cli::CkptOut(i64 out) {
    return out >= 0 && out < lib_x2cli::c_ckptout_N() ? lib_x2cli::c_ckptout_Find(u32(out)) : NULL;
}
