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
// Source: cpp/lib_x2cli/cmd.cpp
//
// Cluster commands: create a stream, a directory or a partitioned stream, and add
// or remove an ACL entry.  Each command is one command line, as x2cli sends it,
// and ends with its end-of-request.  The gateway ends every command with retcode
// 0, so the verdict is the status of the x2rest.Cmdstat line the command prints,
// and its stderr text is the reason.

#include "include/algo.h"
#include "include/lib_x2cli.h"
#include "include/gen/x2rest_gen.h"
#include "include/gen/x2rest_gen.inl.h"


// One GUCmdOutputMsg MSG of a command: stderr text is kept for the error, and the
// status of an x2rest.Cmdstat line on stdout is the command's verdict.  A footer
// that does not read as a Cmdstat counts as status -1.
void lib_x2cli::ReqIn_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg) {
    lib_x2cli::FCmd *cmd = lib_x2cli::ind_cmd_Find(msg.request_id);
    algo::strptr logcat = logcat_Getary(msg);
    if (cmd && logcat == "stderr") {
        cmd->err << text_Getary(msg);
    } else if (cmd && logcat == "stdout") {
        algo::strptr text = text_Getary(msg);
        ind_beg(algo::Line_curs, line, text) {
            if (algo::StartsWithQ(line, "x2rest.Cmdstat ")) {
                x2rest::Cmdstat cmdstat;
                cmd->status = x2rest::Cmdstat_ReadStrptrMaybe(cmdstat, line) ? cmdstat.status : -1;
            }
        }ind_end;
    }
}

// End the command REQUEST_ID, whose end-of-request arrived, and wake the caller
// that waits for it.  Return true when REQUEST_ID names a command.
bool lib_x2cli::CmdEnd(x2::RequestId request_id) {
    lib_x2cli::FCmd *cmd = lib_x2cli::ind_cmd_Find(request_id);
    if (cmd) {
        cmd->done = true;
        lib_x2cli::WaitDueCmd(*cmd);
        lib_x2cli::Wake();
    }
    return cmd != NULL;
}

// Refuse CMD with TEXT, the gateway's words: an error message answered it, and the
// end-of-request that follows carries retcode 0, so the command must not read as
// a success.  Its status becomes -1 when the command printed none.
void lib_x2cli::CmdRefuse(lib_x2cli::FCmd &cmd, algo::strptr text) {
    cmd.err << text;
    if (cmd.status == 0) {
        cmd.status = -1;
    }
    lib_x2cli::WaitDueCmd(cmd);
    lib_x2cli::Wake();
}

// End CMD as lost: its connection is gone, and its answer with it.
static void CmdLose(lib_x2cli::FCmd &cmd) {
    cmd.done = true;
    cmd.lost = true;
    lib_x2cli::WaitDueCmd(cmd);
}

// The connection CONN retires (ConnRetire, which every connection passes before
// its delete): end each command that went out on it as lost, since its answer went
// with the connection, and unlink it.  The cost is one step per command of CONN.
void lib_x2cli::CmdDisconnect(lib_x2cli::FConn &conn) {
    while (lib_x2cli::FCmd *cmd = lib_x2cli::zd_cmd_First(conn)) {
        if (!cmd->done) {
            CmdLose(*cmd);
        }
        lib_x2cli::zd_cmd_Remove(conn, *cmd);
        cmd->p_conn = NULL;
    }
    lib_x2cli::Wake();
}

// The library hangs up CONN: mark the wait on each of its commands due, since the
// command ends as lost (CmdCheckConn).  The cost is one step per command of CONN.
void lib_x2cli::CmdHangup(lib_x2cli::FConn &conn) {
    ind_beg(lib_x2cli::conn_zd_cmd_curs, cmd, conn) {
        lib_x2cli::WaitDueCmd(cmd);
    }ind_end;
}

// End CMD as lost when the connection it went out on can no longer answer it: the
// library dropped it or is hanging it up.  A hung-up connection, as -gw:lb leaves
// behind when it moves to the hinted gateway, is retired without h_disconnect, and
// the gateway drops the command with it.  A caller waiting on CMD checks it after
// each pass.
void lib_x2cli::CmdCheckConn(lib_x2cli::FCmd &cmd) {
    bool live = cmd.p_conn && !cmd.p_conn->hangup;
    if (!cmd.done && !live) {
        CmdLose(cmd);
    }
}

// Send the command LINE on CONN, the main connection, and return its record, which
// ends when its end-of-request arrives (done) or its connection drops (lost).
lib_x2cli::FCmd &lib_x2cli::CmdStart(lib_x2cli::FConn &conn, algo::strptr line) {
    lib_x2cli::FCmd &cmd = lib_x2cli::cmd_Alloc();
    cmd.request_id = lib_x2cli::NextAppRequestId();
    cmd.p_conn = &conn;
    cmd.line = line;
    vrfy_(lib_x2cli::cmd_XrefMaybe(cmd));
    if (lib_x2cli::UGCmdMsg_FmtByteAry(lib_x2cli::_db.msgbuf, cmd.request_id, ams::ProcId(), line)) {
        lib_x2cli::SendMsg(conn, ary_Getary(lib_x2cli::_db.msgbuf));
    } else {
        // no frame goes out, so no end-of-request comes: the command ends here
        lib_x2cli::CmdRefuse(cmd, "the command line does not fit in one frame");
        cmd.done = true;
    }
    return cmd;
}

// Send the command line of each cmd wait on zd_wait_cmdheld, once the main
// connection is logged in: a caller may ask before the login, and its command goes
// out at it.  The cost is one step per held command.
void lib_x2cli::CmdStartHeld() {
    lib_x2cli::FConn *conn = lib_x2cli::MainConn();
    while (lib_x2cli::FWait *wait = conn ? lib_x2cli::zd_wait_cmdheld_First() : NULL) {
        lib_x2cli::zd_wait_cmdheld_Remove(*wait);
        wait->p_cmd = &lib_x2cli::CmdStart(*conn, wait->cmdline);
        (void)lib_x2cli::c_wait_InsertMaybe(*wait->p_cmd, *wait);
        lib_x2cli::WaitDue(*wait);
    }
}

// Return the error of CMD, which has ended, or an empty string when its status is
// 0: a lost connection leaves the effect unknown, and any other status names the
// line, the status and the command's stderr text.
tempstr lib_x2cli::CmdError(lib_x2cli::FCmd &cmd) {
    tempstr ret;
    if (cmd.lost) {
        ret << cmd.line << ": the connection dropped before the command ended; its effect is unknown";
    } else if (cmd.status != 0) {
        ret << cmd.line << ": status " << cmd.status << ": " << algo::Trimmed(cmd.err);
    }
    return ret;
}

// Return the command line that creates the stream PATH.  A stream that exists is
// no error for a token that may create.
tempstr lib_x2cli::CmdLineCreateStream(algo::strptr path) {
    return tempstr() << "path " << algo::strptr_ToSsimWord(path) << " -create";
}

// Return the command line that creates the keyed stream PATH.
tempstr lib_x2cli::CmdLineCreateKeyedStream(algo::strptr path) {
    return tempstr() << "path " << algo::strptr_ToSsimWord(path) << " -create -keyed";
}

// Return the command line that creates the directory PATH, which holds streams.
tempstr lib_x2cli::CmdLineCreateDir(algo::strptr path) {
    return tempstr() << "path " << algo::strptr_ToSsimWord(path) << " -create -t:dir";
}

// Return the command line that creates the directory PATH holding NPART partition
// streams, which a directory open reads as one partitioned stream.
tempstr lib_x2cli::CmdLineCreatePart(algo::strptr path, u32 npart) {
    return tempstr() << "path " << algo::strptr_ToSsimWord(path) << " -create -npart:" << npart;
}

// Return the command line that sets the rule of principal USER on PATH to PERM,
// which adds bits with + and takes them away with -, as "+rw" or "-c".
tempstr lib_x2cli::CmdLineAclAdd(algo::strptr path, algo::strptr user, algo::strptr perm) {
    tempstr entry;
    entry << user << ":" << perm;
    return tempstr() << "acl " << algo::strptr_ToSsimWord(path) << " -addperm:" << algo::strptr_ToSsimWord(entry);
}

// Return the command line that removes the rule of principal USER from PATH.
tempstr lib_x2cli::CmdLineAclDel(algo::strptr path, algo::strptr user) {
    return tempstr() << "acl " << algo::strptr_ToSsimWord(path) << " -delperm:" << algo::strptr_ToSsimWord(user);
}
