// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: lib_exec (lib) -- Build and run a dag of subprocesses with N parallel jobs
// Exceptions: NO
// Header: include/lib_exec.h
//

#include "include/gen/lib_exec_gen.h"
#include "include/gen/lib_exec_gen.inl.h"

namespace lib_exec { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib/lib_exec.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // i64 execkey_Get(lib_exec::FSyscmd &cmd);

    // Spawn process associated with command.
    // If the command was started successfully, its pid can be
    // looked up in ind_running, and the command is added to zd_started list.
    void StartCmd(lib_exec::FSyscmd &cmd);

    // Execute all commands in lib_exec::syscmd by fork/exec, in the order of
    // lib_exec::cmddep, keeping MAX_JOBS running at a time.  Return the number of
    // failed commands (0 on success).  Each command's status code stays readable.
    //
    // Each command's stdout/stderr goes to temporary files.  A command that fails or
    // writes stderr has its output printed, and output appears in spawning order, so
    // it is free of races between commands; with complooo, in completion order.
    // Each command's h_complete hook runs once as the command ends, started or not
    // (dry run, failed prerequisite), in completion order, with its status, elapsed time
    // and output files in place and before lib_exec shows its output.  It is a hook
    // because this function blocks until the last command ends, so a caller that reports
    // each command at its end runs inside it.
    // A command with maxtime gets SIGALRM after that many seconds of wall time, and the
    // algo_lib watcher kills its process group then, or once this process ends, however it
    // ends (WatchGroupMaybe); it reads completed with status 1 and signal SIGALRM.
    // A command whose prerequisite failed fails too, with fail_prereq set.  A
    // dependency loop, or a child that never exits, throws.
    //
    // The children inherit an absolute SHELL (AbsoluteShell).
    // Limitation: runs the entire syscmd table.  To reset it before the next use, call
    // syscmd_RemoveAll(), which cleans the table and its indices (ind_running,
    // ind_syscmd, cmddep, bh_syscmd).
    int SyscmdExecute();

    // Return a new command record that starts after START and exits before END.
    // This is the basic building block for creating commands.
    lib_exec::FSyscmd &NewCmd(lib_exec::FSyscmd *start, lib_exec::FSyscmd *end);

    // True if CMD was invoked and exited successfully; false if it never ran.
    bool CompletedOKQ(lib_exec::FSyscmd &cmd);

    // Frees FDs for stdout and stderr
    void RefurbishStd(lib_exec::FSyscmd &cmd);

    // Decide whether an ssh connection must skip connection sharing.  With CONTROLMASTER other than
    // "no" or "false", ssh binds its master socket at CONTROLPATH, and when the directory of CONTROLPATH
    // refuses the socket (a sandbox that guards ~/.ssh), ssh exits 255 before it runs the command.
    // CONTROLMASTER and CONTROLPATH are the values `ssh -G <host>` prints for them.
    // Return true when the caller should pass -o ControlMaster=no -o ControlPath=none.
    // The decision binds and removes a probe socket in that directory (ProbeSockCreate).
    bool ProbeSshFresh(strptr controlmaster, strptr controlpath);

    // Decide connection sharing from CONFIG, the text `ssh -G <host>` prints: read its
    // controlmaster and controlpath lines and return ProbeSshFresh's answer.  A CONFIG with
    // neither line (ssh -G failed) answers false, and the connection shares as ssh decides.
    bool ParseSshFresh(strptr config);

    // Return whether an ssh connection to DEST (a host or user@host) must skip connection
    // sharing: run `ssh -T -G DEST`, which reads the ssh config and connects nowhere, and
    // decide from its output (ParseSshFresh).  The answer depends on the directory of the
    // control path, so a caller asks once per destination per run.
    bool GetSshFresh(strptr dest);

    // Return the ssh options that skip connection sharing, which a caller passes to ssh and scp
    // when GetSshFresh answers true.
    strptr SshFreshOpts();
}
