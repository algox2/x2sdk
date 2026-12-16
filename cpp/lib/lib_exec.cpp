// Copyright (C) 2024,2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2014-2019 NYSE | Intercontinental Exchange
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
// Source: cpp/lib/lib_exec.cpp
//

#include "include/algo.h"
#include "include/lib_exec.h"
#ifndef WIN32
#include <sys/wait.h>
#include <sys/socket.h>
#include <sys/un.h>         // sockaddr_un
#include <sys/resource.h>   // setrlimit()
#ifdef __APPLE__
#include <util.h>           // openpty()
#elif defined(__FreeBSD__)
#include <libutil.h>        // openpty()
#else
#include <pty.h>            // openpty()
#endif
#endif

i64 lib_exec::execkey_Get(lib_exec::FSyscmd &cmd) {
    return (i64(cmd.nprereq) << 32) | (i64(cmd.syscmd) & 0xffffffff);
}

// -----------------------------------------------------------------------------

// If CMD produced an error, print its command line and dump captured stderr.
// If SHOW_OUT is set on CMD, dump captured stdout and stderr.
static void ShowOutput(lib_exec::FSyscmd &cmd) {
    bool print_msg = true;
    bool show_out = cmd.show_out && ValidQ(cmd.stdout_fd.fd);
    bool show_err = cmd.show_out && ValidQ(cmd.stderr_fd.fd);

    // In dry run mode, print commands only.  Otherwise reveal the command name if
    // it failed or wrote stderr.
    bool print_cmd = lib_exec::_db.cmdline.dry_run
        || (show_err && GetFileSize(cmd.stderr_fd.fd) > 0)
        || (show_out && cmd.status != 0);

    print_msg &= !lib_exec::_db.cmdline.q; // determine if we want to show user-supplied message
    print_msg &= ch_N(cmd.message) > 0;    // don't if empty
    print_msg &= !cmd.fail_prereq;         // don't print if pre-requisite command failed
    const char *sep = "\n";
    if (print_msg) {                       // Print command message (supplied by user)
        prlog(sep << cmd.message);
        sep = "";
    }

    print_cmd &= ary_N(cmd.args) > 0;      // don't print if there was no command
    print_cmd &= !cmd.fail_prereq;         // if the command is failing because some prior command failed, don't print
                                           // print command name and status
    if (print_cmd) {
        tempstr pre(lib_exec::_db.cmdline.dry_run ? "dry_run: " : sep);
        tempstr outstr;
        outstr << pre;
        algo::ListSep ls(" ");
        ind_beg(algo::StringAry_ary_curs,arg,cmd.args) {
            outstr << ls << arg;
        }ind_end;
        if (cmd.status != 0) {
            outstr << ": status "<<cmd.status;
        }
        prerr(outstr);
    }

    // Dump stdout and stderr, then remove their files.
    if (show_out) {
        (void)algo::CopyFd(cmd.stdout_fd.fd, Fildes(1));
        algo::Refurbish(cmd.stdout_fd);
    }
    if (show_err) {
        (void)algo::CopyFd(cmd.stderr_fd.fd, Fildes(2));
        algo::Refurbish(cmd.stderr_fd);// delete
    }
}

// -----------------------------------------------------------------------------

static void SetupRedirect(lib_exec::FSyscmd &cmd) {
    // Strip group,other writable bits before creating temp file
    umask(S_IWGRP | S_IWOTH);
    // redirect to a temporary file, skipped if only one node is used
    char buf[128];
    strcpy(buf,"/tmp/execXXXXXX"); // ignore:tmp_name mkstemp template
    cmd.stdout_fd.fd = algo::Fildes(mkstemp(buf));
    unlink(buf);// unlink temporary file from filesystem

    // With MERGE_OUTPUT, stdout and stderr share one file for coherent output
    if (!lib_exec::_db.cmdline.merge_output) {
        strcpy(buf,"/tmp/execXXXXXX"); // ignore:tmp_name mkstemp template
        cmd.stderr_fd.fd = algo::Fildes(mkstemp(buf));
        unlink(buf);// unlink temporary file from filesystem
    }
}

// -----------------------------------------------------------------------------

// Open a pty pair for a command that needs a tty on stdin (session-manager-plugin
// refuses to start without one).  The slave becomes the child's stdin; the master
// stays parked on CMD until the command is reaped, so stdin is a live tty for the
// child's whole life.
static void SetupPtyIn(lib_exec::FSyscmd &cmd, algo_lib::FFildes &pty_slave) {
    int master = -1;
    int slave = -1;
    if (openpty(&master, &slave, NULL, NULL, NULL) == 0) {
        cmd.pty_fd.fd = algo::Fildes(master);
        pty_slave.fd = algo::Fildes(slave);
    } else {
        prerr("lib_exec.openpty_failure"<<Keyval("errno",strerror(errno)));
    }
}

// -----------------------------------------------------------------------------

// Spawn process associated with command.
// If the command was started successfully, its pid can be
// looked up in ind_running, and the command is added to zd_started list.
void lib_exec::StartCmd(lib_exec::FSyscmd &cmd) {
    // if a specific argv array has been provided, create the command string from it
    if (cmd.command != "") {
        ary_Alloc(cmd.args)="/bin/bash";
        ary_Alloc(cmd.args)="-c";
        ary_Alloc(cmd.args)=cmd.command;
    }
    if (lib_exec::_db.cmdline.dry_run || !ary_N(cmd.args) || cmd.fail_prereq) {
        if (cmd.fail_prereq) {
            cmd.status = 1;
        } else {
            ShowOutput(cmd); // for dry_run
        }
    } else {
        if (cmd.redir_out) {
            SetupRedirect(cmd);
        }
        algo_lib::FFildes pty_slave;// parent's copy of the slave; closes on scope exit
        if (cmd.pty_in) {
            SetupPtyIn(cmd, pty_slave);
        }
        bool ok = !cmd.pty_in || ValidQ(pty_slave.fd);
        // The child gets the pty slave as its stdin, and the command's output
        // files as its stdout and stderr, so output by the shell itself becomes
        // part of stderr.  maxtime bounds both its CPU time, and its wall time
        // through an alarm, since RLIMIT_CPU is never hit by a hanging process.
        algo_lib::Spawn spawn;
        spawn.path = ary_qFind(cmd.args, 0);
        spawn.args = cmd.args;
        spawn.fd_stdin = ValidQ(pty_slave.fd) ? pty_slave.fd.value : -1;
        if (cmd.redir_out) {
            spawn.fd_stdout = cmd.stdout_fd.fd.value;
            spawn.fd_stderr = lib_exec::_db.cmdline.merge_output ? cmd.stdout_fd.fd.value : cmd.stderr_fd.fd.value;
        }
        spawn.timeout = cmd.maxtime;
        spawn.cputime = cmd.maxtime;
        // a timed command leads its own process group, which the watcher kills at maxtime or
        // when this process ends, however it ends; it gets no terminal signals
        if (cmd.maxtime > 0) {
            spawn.pgid = 0;
        }
        spawn.closefd = true;
        verblog(cmd.command);
        // the clock starts before the spawn, since the parent resumes only after the child armed
        // its alarm and exec'd (CLONE_VFORK): a command its alarm ends shows at least maxtime
        cmd.start_time = algo::CurrUnTime();
        // if openpty failed, don't spawn a child that would misbehave without its tty
        int pid = ok ? algo_lib::SpawnStart(spawn) : -1;
        if (spawn.err != 0) {
            prerr("lib_exec.execv"
                  <<Keyval("errno",spawn.err)
                  <<Keyval("errstr",strerror(spawn.err))
                  <<Keyval("command",cmd.command));
        }
        if (pid > 0) {// parent, good fork
            cmd.pid = pid;
            if (spawn.pgid == 0) {
                // a group no watcher took is dead already; the reap records its end
                (void)algo_lib::WatchGroupMaybe(pid, cmd.maxtime);
            }
            lib_exec::ind_running_InsertMaybe(cmd);
            lib_exec::zd_started_Insert(cmd);
        } else {// parent, nothing happened
            cmd.start_time = algo::UnTime();
            cmd.status = 1;
        }
    }
}

// -----------------------------------------------------------------------------

static void MarkStopped(lib_exec::FSyscmd *syscmd) {
    ShowOutput(*syscmd);
    algo::Refurbish(syscmd->pty_fd);// close the pty master; the child has exited
    lib_exec::zd_started_Remove(*syscmd);
}

// -----------------------------------------------------------------------------

static void MarkStoppedInorder() {
    // show output of completed commands in the order they were issued
    while (lib_exec::FSyscmd *syscmd = lib_exec::zd_started_First()) {
        bool good = syscmd->completed;
        // skip nodes that exist for dependency only, to keep open file descriptors down
        good |= !ary_N(syscmd->args) && !ch_N(syscmd->message);
        if (good) {
            MarkStopped(syscmd);
        } else {
            break;
        }
    }
}

// -----------------------------------------------------------------------------

// BUGS: this is a copy of the code in abt.cpp. UNIFY??
// This function blocks.  It could use SIGCHLD and a non-blocking step function.
static void SyscmdExecuteStep() {
    // Determine next command that can potentially run
    lib_exec::FSyscmd *potential_cmd = lib_exec::bh_syscmd_First();
    if (potential_cmd && potential_cmd->nprereq > 0) {
        potential_cmd = NULL;
    }
    // limit started but uncompleted commands: they hold fds open and exhaust them
    if (potential_cmd && lib_exec::zd_started_N()/2 > lib_exec::_db.cmdline.maxjobs) {
        potential_cmd = NULL;
    }

    // Determine next command to start (if any).
    lib_exec::FSyscmd *start_cmd = NULL;
    if (lib_exec::ind_running_N() < lib_exec::_db.cmdline.maxjobs && potential_cmd) {
        start_cmd = potential_cmd;
        lib_exec::bh_syscmd_RemoveFirst();
    }

    lib_exec::FSyscmd *compl_cmd = NULL;
    if (start_cmd) {
        lib_exec::StartCmd(*start_cmd);
        if (!lib_exec::zd_started_InLlistQ(*start_cmd)) {
            compl_cmd = start_cmd;
        }
    }

    // Wait for a command to complete.  If ind_running is full, wait blocking.
    if (compl_cmd == NULL && lib_exec::ind_running_N() > 0) {
        int flags  = WNOHANG;
        // if no new command can spawn, the wait blocks
        if (potential_cmd == NULL || lib_exec::ind_running_N() >= lib_exec::_db.cmdline.maxjobs) {
            flags = 0;
        }
        int compl_status=0;
        int compl_pid = waitpid(-1, &compl_status, flags);
        int signal = 0;
        if (WIFSIGNALED(compl_status)) {
            signal = WTERMSIG(compl_status);
        }
        if (WIFSTOPPED(compl_status)) {
            signal = WSTOPSIG(compl_status);
        }
        if (compl_pid > 0) {
            compl_cmd = lib_exec::ind_running_Find(compl_pid);
            if (compl_cmd) {
                // #AL# WEXITSTATUS is valid only if WIFEXITED is true; else a bad child exit would read as success.
                // TODO: add ci test for "bad child"
                compl_cmd->status = WIFEXITED(compl_status) ? WEXITSTATUS(compl_status) : 1;
                compl_cmd->signal = signal;
            }
        }
    }

    // Enable subsequent commands to run, then tell the command's owner it ended
    if (compl_cmd) {
        compl_cmd->completed = true;
        if (compl_cmd->start_time.value != 0) {
            compl_cmd->elapsed = algo::CurrUnTime() - compl_cmd->start_time;
        }
        lib_exec::ind_running_Remove(*compl_cmd);
        ind_beg(lib_exec::syscmd_c_next_curs, dep, *compl_cmd) {
            dep.p_child->fail_prereq |= compl_cmd->status != 0;
            dep.p_child->nprereq--;
            lib_exec::bh_syscmd_Reheap(*dep.p_child);
        }ind_end;
        lib_exec::h_complete_Call(*compl_cmd, *compl_cmd);
        // a command that never started (dry run, failed prerequisite) showed what it had
        // in StartCmd, as in issue order, which shows only started commands
        if (lib_exec::_db.cmdline.complooo && lib_exec::zd_started_InLlistQ(*compl_cmd)) {
            MarkStopped(compl_cmd);
        }
    }
}

// -----------------------------------------------------------------------------

// Give the children an absolute SHELL.  ssh runs a `Match exec` command through
// $SHELL and refuses a relative name such as `bash` with `Shell "bash" is not
// executable`, so every ssh to such a host exits 255.  A name PATH does not hold
// is removed, and ssh then takes /bin/sh.  The call edits the tool's own
// environment, so a later SysCmd of the same process inherits the change too.
static void AbsoluteShell() {
    strptr shell(getenv(algo_lib::dev_envvar_SHELL));
    if (shell != "" && !algo::AbsolutePathQ(shell)) {
        algo::cstring path(shell);
        algo_lib::ResolveExecFname(path);
        if (algo::AbsolutePathQ(path)) {
            (void)setenv(algo_lib::dev_envvar_SHELL, Zeroterm(path), 1);
        } else {
            (void)unsetenv(algo_lib::dev_envvar_SHELL);
        }
    }
}

// -----------------------------------------------------------------------------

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
int lib_exec::SyscmdExecute() {
    AbsoluteShell();
    // compute the execution heap
    ind_beg(lib_exec::_db_syscmd_curs, syscmd,lib_exec::_db) {
        syscmd.nprereq = c_prior_N(syscmd);
        lib_exec::bh_syscmd_Insert(syscmd);
    }ind_end;

    while (lib_exec::bh_syscmd_N() > 0 || lib_exec::ind_running_N() > 0) {
        SyscmdExecuteStep();
        MarkStoppedInorder();
    }
    int nfail = 0;
    ind_beg(lib_exec::_db_syscmd_curs, syscmd,lib_exec::_db) {
        nfail += syscmd.status != 0 && !syscmd.fail_prereq;
    }ind_end;
    return nfail;
}

// -----------------------------------------------------------------------------

// Return a new command record that starts after START and exits before END.
// This is the basic building block for creating commands.
lib_exec::FSyscmd &lib_exec::NewCmd(lib_exec::FSyscmd *start, lib_exec::FSyscmd *end) {
    u64 idx = lib_exec::syscmd_N();
    lib_exec::FSyscmd &syscmd = lib_exec::syscmd_Alloc();
    syscmd.syscmd = idx;// same as rowid...
    syscmd_XrefMaybe(syscmd);
    if (start) {
        lib_exec::syscmddep_InsertMaybe(dev::Syscmddep(syscmd.syscmd, start->syscmd));
    }
    if (end) {
        lib_exec::syscmddep_InsertMaybe(dev::Syscmddep(end->syscmd, syscmd.syscmd));
    }
    return syscmd;
}

// -----------------------------------------------------------------------------

// True if CMD was invoked and exited successfully; false if it never ran.
bool lib_exec::CompletedOKQ(lib_exec::FSyscmd &cmd) {
    return cmd.status==0
        && cmd.completed
        && !cmd.fail_prereq;
}

// -----------------------------------------------------------------------------

// Frees FDs for stdout and stderr
void lib_exec::RefurbishStd(lib_exec::FSyscmd &cmd) {
    if (ValidQ(cmd.stdout_fd.fd)){
        algo::Refurbish(cmd.stdout_fd);
    }
    if (ValidQ(cmd.stderr_fd.fd)){
        algo::Refurbish(cmd.stderr_fd);
    }
}

// -----------------------------------------------------------------------------

// Return whether this process may create a unix socket in directory DIR: bind a probe socket
// there, as ssh binds its master socket, then remove it.  Permission bits alone cannot answer,
// since a sandbox (Landlock) refuses a create that access(2) allows.
static bool ProbeSockCreate(strptr dir) {
    tempstr path;
    path << (dir == "" ? strptr("./") : dir) << "sshprobe." << getpid();
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    bool fits = ch_N(path) < i32(sizeof(addr.sun_path));
    bool ok = false;
    if (fits) {
        memcpy(addr.sun_path, path.ch_elems, ch_N(path));
        algo_lib::FFildes sock;
        sock.fd = algo::Fildes(socket(AF_UNIX, SOCK_STREAM, 0));
        if (ValidQ(sock.fd)) {
            ok = bind(sock.fd.value, (struct sockaddr*)&addr, sizeof(addr)) == 0;
        }
        if (ok) {
            unlink(Zeroterm(path));
        }
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Decide whether an ssh connection must skip connection sharing.  With CONTROLMASTER other than
// "no" or "false", ssh binds its master socket at CONTROLPATH, and when the directory of CONTROLPATH
// refuses the socket (a sandbox that guards ~/.ssh), ssh exits 255 before it runs the command.
// CONTROLMASTER and CONTROLPATH are the values `ssh -G <host>` prints for them.
// Return true when the caller should pass -o ControlMaster=no -o ControlPath=none.
// The decision binds and removes a probe socket in that directory (ProbeSockCreate).
bool lib_exec::ProbeSshFresh(strptr controlmaster, strptr controlpath) {
    // ssh -G prints ControlMaster no as "false"
    bool share = controlmaster != "no" && controlmaster != "false" && controlpath != "" && controlpath != "none";
    bool fresh = false;
    if (share) {
        fresh = !ProbeSockCreate(algo::GetDirName(controlpath));
    }
    return fresh;
}

// -----------------------------------------------------------------------------

// Decide connection sharing from CONFIG, the text `ssh -G <host>` prints: read its
// controlmaster and controlpath lines and return ProbeSshFresh's answer.  A CONFIG with
// neither line (ssh -G failed) answers false, and the connection shares as ssh decides.
bool lib_exec::ParseSshFresh(strptr config) {
    tempstr controlmaster;
    tempstr controlpath;
    ind_beg(algo::Line_curs, line, config) {
        strptr key = Pathcomp(line, " LL");
        if (key == "controlmaster") {
            controlmaster = Pathcomp(line, " LR");
        } else if (key == "controlpath") {
            controlpath = Pathcomp(line, " LR");
        }
    }ind_end;
    return ProbeSshFresh(controlmaster, controlpath);
}

// -----------------------------------------------------------------------------

// Return whether an ssh connection to DEST (a host or user@host) must skip connection
// sharing: run `ssh -T -G DEST`, which reads the ssh config and connects nowhere, and
// decide from its output (ParseSshFresh).  The answer depends on the directory of the
// control path, so a caller asks once per destination per run.
bool lib_exec::GetSshFresh(strptr dest) {
    // -T: with no command ssh asks for a tty, and with no tty on stdin it warns on stderr
    tempstr config(algo::SysEval(tempstr() << "ssh -T -G " << strptr_ToBash(dest), algo::FailokQ(true), 1 << 16));
    return ParseSshFresh(config);
}

// -----------------------------------------------------------------------------

// Return the ssh options that skip connection sharing, which a caller passes to ssh and scp
// when GetSshFresh answers true.
strptr lib_exec::SshFreshOpts() {
    return "-o ControlMaster=no -o ControlPath=none";
}
