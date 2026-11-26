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
// Source: cpp/lib_x2cli/wait.cpp
//
// A wait: a caller of the client waits for something the main loop decides -- the
// login, the close -- until a deadline.  The client makes the wait with a token of
// its own, which names the caller in the client's terms (a promise, a future).
// After each pass of the main loop the client calls WaitDecide, which decides the
// waits on bh_wait_due in the order they were made, sets each decided one's result
// and hands it to h_settle; the client settles its caller there, and the wait is
// deleted.  A wait joins bh_wait_due when it is made and whenever its subject
// changes: its read, its
// writer, its command, or the process (zd_wait_proc: the login, the close, the
// checkpoint run); the end of the connection and readbuf filling mark every wait.
// So a decision costs one step per wait an event touched, however many wait.  A
// wait with a deadline holds a timehook, which marks it due at the deadline, and
// the decision after the pass finds it late.  X2CLI_CHECK (FDb.check) makes each
// decision check every other wait too, and fail on one an event did not mark
// (WaitCheck).
// So a client that runs the loop from an outer event loop (napix2) settles every
// caller in one place, and the rules that decide a wait are the same for every
// such client.

#include "include/algo.h"
#include "include/lib_x2cli.h"


// -----------------------------------------------------------------------------

// Put WAIT on the due heap, so the next WaitDecide decides it.  The cost is
// logarithmic in the due waits.
void lib_x2cli::WaitDue(lib_x2cli::FWait &wait) {
    lib_x2cli::bh_wait_due_Insert(wait);
}

// The subject READ changed: mark each wait on it due.  The cost is one step per
// wait on READ.
void lib_x2cli::WaitDueRead(lib_x2cli::FRead &read) {
    ind_beg(lib_x2cli::read_zd_wait_curs, wait, read) {
        lib_x2cli::WaitDue(wait);
    }ind_end;
}

// The subject WRITE changed: mark each wait on it due.  The cost is one step per
// wait on WRITE.
void lib_x2cli::WaitDueWrite(lib_x2cli::FWrite &write) {
    ind_beg(lib_x2cli::write_zd_wait_curs, wait, write) {
        lib_x2cli::WaitDue(wait);
    }ind_end;
}

// The command CMD ended or lost its connection: mark its wait due.
void lib_x2cli::WaitDueCmd(lib_x2cli::FCmd &cmd) {
    if (cmd.c_wait) {
        lib_x2cli::WaitDue(*cmd.c_wait);
    }
}

// The process changed (a login, a close, the checkpoint run): mark each wait on it
// due.  The cost is one step per process wait.
void lib_x2cli::WaitDueProc() {
    ind_beg(lib_x2cli::_db_zd_wait_proc_curs, wait, lib_x2cli::_db) {
        lib_x2cli::WaitDue(wait);
    }ind_end;
}

// Something every wait reads changed (the connection ended, readbuf filled): mark
// every wait due.  It runs once per such event, and the cost is one step per wait.
void lib_x2cli::WaitDueAll() {
    ind_beg(lib_x2cli::_db_zd_wait_curs, wait, lib_x2cli::_db) {
        lib_x2cli::WaitDue(wait);
    }ind_end;
}

// Out-buffer room came: mark each room wait that waited for it due.  The caller
// calls it only when the out-buffers hold less than the high-water mark, so each
// wait it marks goes on, unless its writer published or failed since.
void lib_x2cli::WaitDueRoom() {
    while (lib_x2cli::FWait *wait = lib_x2cli::zd_wait_room_First()) {
        lib_x2cli::zd_wait_room_Remove(*wait);
        lib_x2cli::WaitDue(*wait);
    }
}

// The deadline of WAIT came: mark it due, and the decision after the pass finds it
// late.
static void DeadlineHook(lib_x2cli::FWait &wait) {
    lib_x2cli::WaitDue(wait);
}

// Make a wait for KIND that ends at DEADLINE (no deadline when zero), for the
// caller the client names TOKEN, and return it.
lib_x2cli::FWait &lib_x2cli::WaitMake(lib_x2cli::WaitKind kind, algo::SchedTime deadline, u64 token) {
    lib_x2cli::FWait &wait = lib_x2cli::wait_Alloc();
    wait.kind = kind;
    wait.deadline = deadline;
    wait.token = token;
    wait.seq = lib_x2cli::_db.wait_seq++;
    if (deadline.value != 0) {
        hook_Set1(wait.th, wait, DeadlineHook);
        algo_lib::ThScheduleAt(wait.th, deadline);
    }
    vrfy_(lib_x2cli::wait_XrefMaybe(wait));
    bool proc = kind == lib_x2cli_WaitKind_conn || kind == lib_x2cli_WaitKind_close || kind == lib_x2cli_WaitKind_ckpt;
    if (proc) {
        lib_x2cli::zd_wait_proc_Insert(wait);
    }
    lib_x2cli::WaitDue(wait);
    return wait;
}

// Make a wait for KIND, room or flush, on WRITE, as WaitMake makes one; a flush
// waits for the sync after every publish made so far (FlushStart).
lib_x2cli::FWait &lib_x2cli::WaitMakeWrite(lib_x2cli::WaitKind kind, algo::SchedTime deadline, u64 token, lib_x2cli::FWrite &write) {
    lib_x2cli::FWait &wait = lib_x2cli::WaitMake(kind, deadline, token);
    wait.p_write = &write;
    lib_x2cli::zd_wait_Insert(write, wait);
    wait.nsync = kind == lib_x2cli_WaitKind_flush ? lib_x2cli::FlushStart(write) : 0;
    return wait;
}

// Make a wait for KIND, batch or open, on READ, as WaitMake makes one.
lib_x2cli::FWait &lib_x2cli::WaitMakeRead(lib_x2cli::WaitKind kind, algo::SchedTime deadline, u64 token, lib_x2cli::FRead &read) {
    lib_x2cli::FWait &wait = lib_x2cli::WaitMake(kind, deadline, token);
    wait.p_read = &read;
    lib_x2cli::zd_wait_Insert(read, wait);
    return wait;
}

// Make a wait for the cluster command LINE, as WaitMake makes one.  The command
// goes out now when the main connection is logged in, else it waits on
// zd_wait_cmdheld for the login (CmdStartHeld).
lib_x2cli::FWait &lib_x2cli::WaitMakeCmd(algo::SchedTime deadline, u64 token, algo::strptr line) {
    lib_x2cli::FWait &wait = lib_x2cli::WaitMake(lib_x2cli::WaitKind(lib_x2cli_WaitKind_cmd), deadline, token);
    wait.cmdline = line;
    lib_x2cli::zd_wait_cmdheld_Insert(wait);
    lib_x2cli::CmdStartHeld();
    return wait;
}

// Return the text a wait fails with when the connection has ended.
static tempstr EndedText() {
    tempstr ret;
    ret << "the connection to X2 has ended";
    if (ch_N(lib_x2cli::_db.reason) > 0) {
        ret << ": " << lib_x2cli::_db.reason;
    }
    return ret;
}

// Decide WAIT, a room or flush wait on a writer, into RESULT, with its error: it
// fails once the writer is closed or failed, or the connection has ended.  A room
// wait is ok once the writer holds nothing and the out-buffers hold less than a
// megabyte; a flush wait once the gateway answered the sync it waits for, also
// when the writer was released after the answer.  The failures come first, so a
// wait made after the end fails.
static void DecideWrite(lib_x2cli::FWait &wait, lib_x2cli_WaitResultEnum &result) {
    lib_x2cli::FWrite *write = wait.p_write;
    bool room = write && lib_x2cli::HeldBytes(*write) == 0 && lib_x2cli::OutRoomQ();
    bool flushed = write ? write->nsync_done >= wait.nsync : wait.flushed;
    if (!write && flushed) {
        result = lib_x2cli_WaitResult_ok;
    } else if (!write) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = "the writer is closed";
    } else if (write->state == lib_x2cli_WriteStage_failed) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = write->err;
    } else if (lib_x2cli::_db.ended) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = EndedText();
    } else if (wait.kind == lib_x2cli_WaitKind_room ? room : flushed) {
        result = lib_x2cli_WaitResult_ok;
    } else if (wait.kind == lib_x2cli_WaitKind_room && lib_x2cli::HeldBytes(*write) == 0) {
        // only the out-buffers hold it back, and an outflow with room marks it
        lib_x2cli::zd_wait_room_Insert(wait);
    }
}

// Decide WAIT, a batch or open wait on a read, into RESULT, with its error.  An
// open wait is ok once the open answered, and fails once the read failed.  A batch
// wait is ok while the read holds a batch, a failed read's included, so records
// that arrived before the failure reach the caller; then ok at the read's end, and
// it fails once the read failed with nothing left.  Both fail once the read is
// closed or the connection has ended.  FULL also refuses a batch wait while the
// read holds nothing and the other reads hold readbuf bytes untaken
// (GetReadFullText), since waiting would grow them past the bound.
static void DecideRead(lib_x2cli::FWait &wait, bool full, lib_x2cli_WaitResultEnum &result) {
    lib_x2cli::FRead *read = wait.p_read;
    bool batch = wait.kind == lib_x2cli_WaitKind_batch;
    bool opened = read && (read->state == lib_x2cli_ReadStage_reading || read->state == lib_x2cli_ReadStage_done);
    bool held = read && read->p_batch && lib_x2cli::off_N(*read->p_batch) > 0;
    if (!read) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = "the Reader is closed";
    } else if (batch ? held || read->state == lib_x2cli_ReadStage_done : opened) {
        result = lib_x2cli_WaitResult_ok;
    } else if (read->state == lib_x2cli_ReadStage_failed) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = read->err;
    } else if (lib_x2cli::_db.ended) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = EndedText();
    } else if (batch && full && lib_x2cli::ReadFullQ()) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = lib_x2cli::GetReadFullText();
    }
}

// Decide WAIT, a checkpoint run, into RESULT, with its error: it fails once a
// callback failed, since no further checkpoint may follow the record the program
// failed on, once the connection ended in an error, and once it ended before a
// stop finished; it is ok once the stop that CkptStop or a SIGTERM asked for has
// finished, which ends the main loop.
static void DecideCkpt(lib_x2cli::FWait &wait, lib_x2cli_WaitResultEnum &result) {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    if (!ckpt) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = "the process reads no checkpoint; connect with cut, state, inputs and outputs";
    } else if (ckpt->failed) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = "a callback of this reader failed; restart the program, which resumes from its last checkpoint";
    } else if (lib_x2cli::_db.ended && ch_N(lib_x2cli::_db.reason) > 0) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = EndedText();
    } else if (lib_x2cli::_db.ckpt_stopped) {
        result = lib_x2cli_WaitResult_ok;
    } else if (lib_x2cli::_db.ended) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = EndedText();
    }
}

// Decide WAIT, a cluster command, into RESULT, with its error: ok once it ended
// with status 0; failed once it ended otherwise, its connection dropped or was hung
// up (its effect then unknown), or the connection ended before it went out.
static void DecideCmd(lib_x2cli::FWait &wait, lib_x2cli_WaitResultEnum &result) {
    lib_x2cli::FCmd *cmd = wait.p_cmd;
    if (cmd) {
        lib_x2cli::CmdCheckConn(*cmd);
    }
    if (cmd && cmd->done && ch_N(lib_x2cli::CmdError(*cmd)) == 0) {
        result = lib_x2cli_WaitResult_ok;
    } else if (cmd && cmd->done) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = lib_x2cli::CmdError(*cmd);
    } else if (lib_x2cli::_db.ended) {
        result = lib_x2cli_WaitResult_failed;
        wait.err = EndedText();
    }
}

// Decide WAIT at NOW, and set its result and error.  A wait for the login is ok
// once a connection has logged in, and fails when the connection has ended; a wait
// for the close is ok once the library left and no connection is left, or the
// connection has ended; a wait on a writer is decided by DecideWrite, one on a read
// by DecideRead, which refuses a batch wait on a full readbuf only when FULL, a
// checkpoint run by DecideCkpt, and a command by DecideCmd.  Any wait still undecided at its deadline is late.
static void Decide(lib_x2cli::FWait &wait, algo::SchedTime now, bool full) {
    bool late = wait.deadline.value != 0 && wait.deadline <= now;
    lib_x2cli_WaitResultEnum result = lib_x2cli_WaitResult_pending;
    switch (value_GetEnum(wait.kind)) {
    case lib_x2cli_WaitKind_conn:
        if (lib_x2cli::MainConn() != NULL) {
            result = lib_x2cli_WaitResult_ok;
        } else if (lib_x2cli::_db.ended) {
            result = lib_x2cli_WaitResult_failed;
            wait.err = EndedText();
        }
        break;
    case lib_x2cli_WaitKind_close:
        if ((lib_x2cli::_db.left && lib_x2cli::zd_conn_N() == 0) || lib_x2cli::_db.ended) {
            result = lib_x2cli_WaitResult_ok;
        }
        break;
    case lib_x2cli_WaitKind_room:
    case lib_x2cli_WaitKind_flush:
        DecideWrite(wait, result);
        break;
    case lib_x2cli_WaitKind_batch:
    case lib_x2cli_WaitKind_open:
        DecideRead(wait, full && !late, result);
        break;
    case lib_x2cli_WaitKind_ckpt:
        DecideCkpt(wait, result);
        break;
    case lib_x2cli_WaitKind_cmd:
        DecideCmd(wait, result);
        break;
    default:
        break;
    }
    if (result == lib_x2cli_WaitResult_pending && late) {
        result = lib_x2cli_WaitResult_late;
    }
    wait.result = lib_x2cli::WaitResult(result);
}

// Decide the waits of the round (zd_wait_round) at NOW, in the order they were
// made, FULL as Decide takes it: hand each decided wait to h_settle, and delete it,
// with the command a cmd wait holds.  An undecided wait stays in the round, for
// the round after.
static void DecideRound(algo::SchedTime now, bool full) {
    lib_x2cli::FWait *wait = lib_x2cli::zd_wait_round_First();
    while (wait) {
        lib_x2cli::FWait *next = lib_x2cli::zd_wait_round_Next(*wait);
        Decide(*wait, now, full);
        if (wait->result != lib_x2cli_WaitResult_pending) {
            lib_x2cli::h_settle_Call(*wait);
            algo_lib::bh_timehook_Remove(wait->th);
            // the wait leaves its command first, while the command still exists
            lib_x2cli::FCmd *cmd = wait->p_cmd;
            lib_x2cli::wait_Delete(*wait);
            if (cmd) {
                lib_x2cli::cmd_Delete(*cmd);
            }
        }
        wait = next;
    }
}

// Check, under X2CLI_CHECK, that no wait the due heap left out is decided:
// decide each pending wait again with no deadline, and fail on one that comes out
// decided, since an event changed its subject and marked nothing: print
// lib_x2cli.wait_missed and set the exit code, which ends the loop.  The cost is one
// step per wait; only a test sets it.
static void WaitCheck() {
    ind_beg(lib_x2cli::_db_zd_wait_curs, wait, lib_x2cli::_db) {
        Decide(wait, algo::SchedTime(), true);
        if (wait.result != lib_x2cli_WaitResult_pending) {
            prerr("lib_x2cli.wait_missed"
                  << Keyval("kind", u32(wait.kind.value)) << Keyval("result", u32(wait.result.value))
                  << Keyval("comment", "an event changed the subject of a wait and marked it not due"));
            algo_lib::_db.exit_code = 1;
        }
        wait.result = lib_x2cli::WaitResult(lib_x2cli_WaitResult_pending);
        wait.err = "";
    }ind_end;
}

// Decide the due waits after a pass of the main loop, in two rounds.  The first
// settles what the pass decided, and the batches it hands out leave the reads; the
// second refuses a batch wait that would wait behind a full readbuf, so the
// refusal reads the bytes left untaken once every caller took its batch, whatever
// the order of the waits.  A wait whose deadline has come is late, never refused,
// so a program polls several reads with a timeout of 0.  The end of a checkpoint
// stop, which a clock decides, is read once here (FDb.ckpt_stopped), so the
// decision and its check see one instant, and its edge marks the process waits.
// The due waits leave the heap in the order they were made.  The cost is
// logarithmic per due wait.
void lib_x2cli::WaitDecide() {
    algo::SchedTime now = algo::CurrSchedTime();
    bool stopped = lib_x2cli::CkptStoppedQ();
    if (stopped && !lib_x2cli::_db.ckpt_stopped) {
        lib_x2cli::WaitDueProc();
    }
    lib_x2cli::_db.ckpt_stopped = stopped;
    while (lib_x2cli::FWait *wait = lib_x2cli::bh_wait_due_RemoveFirst()) {
        lib_x2cli::zd_wait_round_Insert(*wait);
    }
    DecideRound(now, false);
    DecideRound(now, true);
    lib_x2cli::zd_wait_round_RemoveAll();
    if (lib_x2cli::_db.check) {
        WaitCheck();
    }
}
