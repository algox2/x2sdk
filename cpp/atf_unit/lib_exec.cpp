// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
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
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Source: cpp/atf_unit/lib_exec.cpp
//

#include "include/atf_unit.h"
#include "include/lib_exec.h"
#ifndef WIN32
#include <sys/resource.h>
#include <sys/mman.h>
#endif

// Run a command through lib_exec while the heap is hidden from forked children, and check that it
// runs:
// 1. Hide the heap (atf_unit::AdviseHeap).
// 2. Run `true` through SyscmdExecute, and show the heap again.
// 3. Check that the command succeeded.
void atf_unit::unittest_lib_exec_HiddenHeap() {
#ifdef __linux__
    lib_exec::syscmd_RemoveAll();
    lib_exec::FSyscmd &cmd = lib_exec::NewCmd(NULL,NULL);
    cmd.command << "true";
    atf_unit::AdviseHeap(MADV_DONTFORK);
    lib_exec::SyscmdExecute();
    atf_unit::AdviseHeap(MADV_DOFORK);
    vrfyeq_(cmd.status, 0);
#endif
}

// Run ten commands that each wait for all ten to start, and check that lib_exec runs them at once:
// 1. Allow ten jobs, and give the commands one directory to mark their start in.
// 2. Have each command mark its start, and wait until ten marks are in the directory.
// 3. Check that every command succeeds.
// A lib_exec that ran fewer at once leaves the commands waiting until maxtime ends them.
void atf_unit::unittest_lib_exec_Parallel1() {
    int ncmd = 10;
    tempstr dir(tempstr() << "temp/atf_unit.lib_exec.Parallel1." << getpid());
    algo::RemDirRecurse(dir, true);
    lib_exec::_db.cmdline.maxjobs = ncmd;
    lib_exec::syscmd_RemoveAll();
    lib_exec::FSyscmd &glob_start = lib_exec::NewCmd(NULL,NULL);
    lib_exec::FSyscmd &glob_end = lib_exec::NewCmd(&glob_start,NULL);
    for (int i=0; i<ncmd; i++) {
        lib_exec::FSyscmd &cmd = lib_exec::NewCmd(&glob_start,&glob_end);
        cmd.maxtime = 30;
        cmd.command << "mkdir -p " << dir << " && touch " << dir << "/" << i
                    << " && until [ $(ls " << dir << " | wc -l) -ge " << ncmd << " ]; do sleep 0.1; done";
    }
    lib_exec::SyscmdExecute();
    algo::RemDirRecurse(dir, true);
    vrfy(!glob_end.fail_prereq, "parallel execution doesn't work");
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_lib_exec_TooManyFds() {
    struct rlimit rlim;
    getrlimit(RLIMIT_NOFILE, &rlim);
    rlim.rlim_cur = 100;
    setrlimit(RLIMIT_NOFILE, &rlim);

    lib_exec::_db.cmdline.maxjobs = 10;
    lib_exec::syscmd_RemoveAll();
    lib_exec::FSyscmd &glob_start    = lib_exec::NewCmd(NULL,NULL);
    lib_exec::FSyscmd &glob_end      = lib_exec::NewCmd(&glob_start,NULL);
    for (int i=0; i<100; i++) {
        lib_exec::FSyscmd &cmd      = lib_exec::NewCmd(&glob_start,&glob_end);
        cmd.maxtime = 100;// timeout will not fire, but increases coverage
        if (i == 0) {
            cmd.command << "sleep 10";
        } else {
            cmd.command << "echo lib_exec command "<<i;
        }
    }
    lib_exec::SyscmdExecute();
    vrfy(!glob_end.fail_prereq, "execution failed");

    // restore limit
    rlim.rlim_cur = rlim.rlim_max;
    setrlimit(RLIMIT_NOFILE, &rlim);
    // The long-running first command keeps the others behind, because lib_exec retires commands
    // in starting order; the limit on unretired commands keeps us within the FDs.
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_lib_exec_Timeout() {
#ifndef __CYGWIN__
    // run a command with timeout
    algo::SchedTime start(algo::CurrSchedTime());
    lib_exec::syscmd_RemoveAll();
    lib_exec::FSyscmd &glob_start = lib_exec::NewCmd(NULL,NULL);
    lib_exec::FSyscmd &glob_end   = lib_exec::NewCmd(&glob_start,NULL);
    lib_exec::FSyscmd &cmd        = lib_exec::NewCmd(&glob_start,&glob_end);
    cmd.maxtime = 1; // seconds
    cmd.message = "command should exceed time limit";// increases coverage
    cmd.command << "sleep 30";
    lib_exec::SyscmdExecute();
    TESTCMP(cmd.completed, true);
    TESTCMP(cmd.status==0, false);
    // 10 seconds should be enough
    TESTCMP(ElapsedSecs(start,algo::CurrSchedTime()) < 30.0, true);
#endif
}

// Append the end of CMD to the list ENDED: the order commands reach h_complete in.
static void RecordEnd(algo::StringAry &ended, lib_exec::FSyscmd &cmd) {
    ary_Alloc(ended) = cmd.command;
}

// Run a fast and a slow command at once under complooo, and check the order and time each
// reaches h_complete with:
// 1. Run `sleep 2` and `sleep 0.1` at once, each with RecordEnd as its hook.
// 2. Check that the fast one reached the hook first, then the slow one.
// 3. Check that the fast one's elapsed time is below the slow one's, which is at least 2 s.
void atf_unit::unittest_lib_exec_CompleteOrder() {
    algo::StringAry ended;
    lib_exec::_db.cmdline.maxjobs = 2;
    lib_exec::_db.cmdline.complooo = true;
    lib_exec::syscmd_RemoveAll();
    lib_exec::FSyscmd &slow = lib_exec::NewCmd(NULL,NULL);
    slow.command << "sleep 2";
    lib_exec::FSyscmd &fast = lib_exec::NewCmd(NULL,NULL);
    fast.command << "sleep 0.1";
    h_complete_Set2(slow, ended, RecordEnd);
    h_complete_Set2(fast, ended, RecordEnd);
    lib_exec::SyscmdExecute();
    lib_exec::_db.cmdline.complooo = false;
    TESTCMP(ary_N(ended), 2);
    TESTCMP(ary_qFind(ended,0), tempstr("sleep 0.1"));
    TESTCMP(ary_qFind(ended,1), tempstr("sleep 2"));
    TESTCMP(fast.elapsed < slow.elapsed, true);
    TESTCMP(algo::ToSecs(slow.elapsed) >= 2.0, true);
}

// --------------------------------------------------------------------------------

// Run a command that starts a background child and outlives its maxtime, and check that the
// limit ends both and the hook sees the alarm:
// 1. Run a command whose background `sleep 30` writes its pid to a file, then waits, with a
//    maxtime of 1 s and RecordEnd as its hook.
// 2. Check that the hook saw the command once, with signal SIGALRM, status 1 and an elapsed
//    time from 1 s to 10 s.
// 3. Check that the background child is gone: the watcher's group kill reached it.
void atf_unit::unittest_lib_exec_TimeoutGroup() {
#ifdef __linux__
    algo::StringAry ended;
    tempstr pidfile(tempstr() << "temp/atf_unit.lib_exec.TimeoutGroup." << getpid());
    lib_exec::syscmd_RemoveAll();
    lib_exec::FSyscmd &cmd = lib_exec::NewCmd(NULL,NULL);
    cmd.maxtime = 1;
    cmd.command << "sleep 30 & echo $! > " << pidfile << "; wait";
    h_complete_Set2(cmd, ended, RecordEnd);
    lib_exec::SyscmdExecute();
    TESTCMP(ary_N(ended), 1);
    TESTCMP(cmd.signal, SIGALRM);
    TESTCMP(cmd.status, 1);
    TESTCMP(algo::ToSecs(cmd.elapsed) >= 1.0, true);
    TESTCMP(algo::ToSecs(cmd.elapsed) < 10.0, true);
    i32 child = 0;
    (void)i32_ReadStrptrMaybe(child, Trimmed(algo::FileToString(pidfile)));
    unlink(Zeroterm(pidfile));
    TESTCMP(child > 0, true);
    // the reaper of the killed child is init, which reaps at once; allow it a moment
    bool gone = false;
    for (int i = 0; i < 50 && !gone; i++) {
        gone = kill(child, 0) != 0;
        if (!gone) {
            algo::SleepMsec(100);
        }
    }
    TESTCMP(gone, true);
#endif
}

// --------------------------------------------------------------------------------

// Return whether process PID has ended: it is gone, or a zombie its new parent has not reaped.
static bool ExecPidEndedQ(i32 pid) {
    algo::cstring state;
    algo::cstring wchan;
    return !algo_lib::ProcKernelState(pid, state, wchan) || state == "Z";
}

// Kill with SIGKILL a starter running a timed command, as a Ctrl-C or the OOM killer ends a
// tool, and check that the command's group ends with it long before its maxtime:
// 1. Fork a starter, which runs `sleep 600 & echo $! > <file>; wait` through lib_exec with a
//    maxtime of 600 s.
// 2. Wait at most 10 seconds for the background sleep's pid in the file, and check that it runs.
// 3. Kill the starter with SIGKILL and reap it.
// 4. Check that the sleep ends within 10 seconds.
void atf_unit::unittest_lib_exec_StarterGone() {
#ifdef __linux__
    tempstr pidfile(tempstr() << "temp/atf_unit.lib_exec.StarterGone." << getpid());
    unlink(Zeroterm(pidfile));
    int starter = algo_lib::ForkChild();
    if (starter == 0) {
        lib_exec::syscmd_RemoveAll();
        lib_exec::FSyscmd &cmd = lib_exec::NewCmd(NULL,NULL);
        cmd.maxtime = 600;
        cmd.command << "sleep 600 & echo $! > " << pidfile << "; wait";
        (void)lib_exec::SyscmdExecute();
        _exit(1);
    }
    vrfy(starter > 0, "fork failed");
    i32 sleeper = 0;
    ind_beg(algo::retry_curs, retry, 10.0, true) {
        (void)i32_ReadStrptrMaybe(sleeper, Trimmed(algo::FileToString(pidfile)));
        retry.accept = sleeper > 0;
        retry.comment << "the timed command wrote its sleep's pid";
    }ind_end;
    unlink(Zeroterm(pidfile));
    bool runs = sleeper > 0 && !ExecPidEndedQ(sleeper);
    (void)kill(starter, SIGKILL);
    (void)waitpid(starter, NULL, 0);
    vrfy(runs, tempstr() << "the timed command's sleep never ran" << Keyval("sleeper", sleeper));
    bool ended = false;
    ind_beg(algo::retry_curs, retry, 10.0, true) {
        ended = ExecPidEndedQ(sleeper);
        retry.accept = ended;
        retry.comment << "the timed group of the killed starter has ended";
    }ind_end;
    if (!ended) {
        (void)kill(sleeper, SIGKILL);
    }
    TESTCMP(ended, true);
#endif
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_lib_exec_Dependency() {
    // create script with dependencies
    lib_exec::syscmd_RemoveAll();
    lib_exec::FSyscmd &glob_start = lib_exec::NewCmd(NULL,NULL);
    lib_exec::FSyscmd &glob_end   = lib_exec::NewCmd(&glob_start,NULL);
    lib_exec::FSyscmd &cmd1        = lib_exec::NewCmd(&glob_start,&glob_end);
    lib_exec::FSyscmd &cmd2        = lib_exec::NewCmd(&cmd1,&glob_end);
    lib_exec::FSyscmd &cmd3        = lib_exec::NewCmd(&cmd2,&glob_end);
    lib_exec::FSyscmd &cmd4        = lib_exec::NewCmd(&cmd3,&glob_end);
    unlink("temp/lib_exec.dependency");
    // #AL# echo is not portable
    // especially 'echo -n' -- use printf
    cmd1.command = "sleep 1; printf %d 1 >>temp/lib_exec.dependency";
    cmd2.command = "printf %d 2 >>temp/lib_exec.dependency";
    cmd3.command = "printf %d 3 >>temp/lib_exec.dependency";
    cmd4.command = "printf %d 4 >>temp/lib_exec.dependency";
    lib_exec::SyscmdExecute();

    TESTCMP(glob_end.status, 0);
    vrfy_(algo::FileToString("temp/lib_exec.dependency") == "1234");
    unlink("temp/lib_exec.dependency");
}

// --------------------------------------------------------------------------------

// Check that amc-generated _ToArgv forwards -debug to subprocess argv one level lower,
// as -verbose is forwarded.  Reference: amc::tfunc_Exec_ToArgv in cpp/amc/exec.cpp.
void atf_unit::unittest_lib_exec_DebugForward() {
    u8 saved_debug = algo_lib::_db.cmdline.debug;
    u8 saved_verbose = algo_lib::_db.cmdline.verbose;
    algo_lib::_db.cmdline.debug = 3;
    algo_lib::_db.cmdline.verbose = 2;

    command::atf_unit_proc cmd;
    cmd.path = algo::GetExePath();

    lib_exec::syscmd_RemoveAll();
    lib_exec::FSyscmd &syscmd = lib_exec::NewCmd(NULL, NULL);
    atf_unit_ToArgv(cmd, syscmd.args);

    int n_debug = 0;
    int n_verbose = 0;
    ind_beg(algo::StringAry_ary_curs, arg, syscmd.args) {
        if (arg == "-debug") {
            n_debug++;
        }
        if (arg == "-verbose") {
            n_verbose++;
        }
    }ind_end;

    algo_lib::_db.cmdline.debug = saved_debug;
    algo_lib::_db.cmdline.verbose = saved_verbose;
    lib_exec::syscmd_RemoveAll();

    TESTCMP(n_debug, 2);
    TESTCMP(n_verbose, 1);
}

// --------------------------------------------------------------------------------

static tempstr JoinArgv(algo::StringAry &args) {
    tempstr out;
    ind_beg(algo::StringAry_ary_curs, arg, args) {
        if (ch_N(out)) { out << " "; }
        out << arg;
    }ind_end;
    return out;
}

// Check that amc-generated _ToArgv picks -name:value or -name value by whether the
// command has a ccmdline: acr_ed has one, bash does not.  Both forms pass this process's
// -trace on to acr_ed and not to bash.
void atf_unit::unittest_lib_exec_ExecToArgvSyntax() {
    command::acr_ed_proc acr_ed;
    acr_ed.cmd.in = "other";
    acr_ed.cmd.create = true;
    acr_ed.cmd.target = "foo";
    algo::StringAry acr_ed_args;
    command::acr_ed_ToArgv(acr_ed, acr_ed_args);
    TESTCMP(JoinArgv(acr_ed_args), tempstr("bin/acr_ed -in:other -create:Y -target:foo"));

    command::bash_proc bash;
    bash.cmd.c = "echo hi";
    algo::StringAry bash_args;
    command::bash_ToArgv(bash, bash_args);
    TESTCMP(JoinArgv(bash_args), tempstr("bash -c echo hi"));

    // Ctype.ToArgv builds argv from the bare command ctype: args[0] gets the bin/ prefix for an
    // Argv command (acr_ed) and stays a bare PATH name for an ArgvGnu command (bash).
    command::acr_ed acr_ed_cmd;
    acr_ed_cmd.in = "other";
    acr_ed_cmd.create = true;
    acr_ed_cmd.target = "foo";
    algo::StringAry ctype_args;
    command::acr_ed_ToArgv(acr_ed_cmd, ctype_args);
    TESTCMP(JoinArgv(ctype_args), tempstr("bin/acr_ed -in:other -create:Y -target:foo"));

    command::bash bash_cmd;
    bash_cmd.c = "echo hi";
    algo::StringAry bash_ctype_args;
    command::bash_ToArgv(bash_cmd, bash_ctype_args);
    TESTCMP(JoinArgv(bash_ctype_args), tempstr("bash -c echo hi"));

    // a trace given to this process reaches a child that reads it, in both forms
    cstring saved_trace(algo_lib::_db.cmdline.trace);
    algo_lib::_db.cmdline.trace = "slowness";
    command::acr_ed_ToArgv(acr_ed, acr_ed_args);
    command::acr_ed_ToArgv(acr_ed_cmd, ctype_args);
    command::bash_ToArgv(bash, bash_args);
    command::bash_ToArgv(bash_cmd, bash_ctype_args);
    tempstr acr_ed_traced(JoinArgv(acr_ed_args));
    tempstr ctype_traced(JoinArgv(ctype_args));
    tempstr bash_traced(JoinArgv(bash_args));
    tempstr bash_ctype_traced(JoinArgv(bash_ctype_args));
    algo_lib::_db.cmdline.trace = saved_trace;
    TESTCMP(acr_ed_traced, tempstr("bin/acr_ed -in:other -create:Y -target:foo -trace:slowness"));
    TESTCMP(ctype_traced, tempstr("bin/acr_ed -in:other -create:Y -target:foo -trace:slowness"));
    TESTCMP(bash_traced, tempstr("bash -c echo hi"));
    TESTCMP(bash_ctype_traced, tempstr("bash -c echo hi"));
}
// --------------------------------------------------------------------------------

void atf_unit::unittest_lib_exec_PtyIn() {
#ifndef __CYGWIN__
    // with pty_in, the child sees a tty on stdin while stdout and stderr still flow through
    // the capture tmpfiles
    lib_exec::syscmd_RemoveAll();
    lib_exec::FSyscmd &cmd = lib_exec::NewCmd(NULL,NULL);
    cmd.command << "test -t 0 && echo tty_on_stdin";
    cmd.pty_in = true;
    cmd.show_out = false;
    lib_exec::SyscmdExecute();
    TESTCMP(cmd.completed, true);
    TESTCMP(cmd.status, 0);
    tempstr out(Trimmed(algo::FdToString(cmd.stdout_fd.fd)));
    TESTCMP(out, tempstr("tty_on_stdin"));
#endif
}

// -----------------------------------------------------------------------------

// Decide ssh connection sharing for each kind of control path, and check each decision:
// 1. Check that controlpath none, and controlmaster no, share as ssh is told to.
// 2. Make temp/atf_unit.sshfresh/w and check that a control path there shares.
// 3. Make temp/atf_unit.sshfresh/ro with mode 500 and check that a control path there takes
//    its own connection; root ignores the mode, so a run as root skips this check.
// 4. Check that no probe socket stays in either directory.
void atf_unit::unittest_lib_exec_SshFresh() {
    TESTCMP(lib_exec::ProbeSshFresh("auto", "none"), false);
    TESTCMP(lib_exec::ProbeSshFresh("auto", ""), false);
    TESTCMP(lib_exec::ProbeSshFresh("no", "/proc/cm-x"), false);
    algo::RemDirRecurse("temp/atf_unit.sshfresh", true);
    algo::CreateDirRecurse("temp/atf_unit.sshfresh/w");
    algo::CreateDirRecurse("temp/atf_unit.sshfresh/ro");
    TESTCMP(lib_exec::ProbeSshFresh("auto", "temp/atf_unit.sshfresh/w/cm-0123"), false);
    chmod("temp/atf_unit.sshfresh/ro", 0500);
    if (getuid() != 0) {
        TESTCMP(lib_exec::ProbeSshFresh("auto", "temp/atf_unit.sshfresh/ro/cm-0123"), true);
    }
    chmod("temp/atf_unit.sshfresh/ro", 0700);
    int nentry = 0;
    ind_beg(algo::Dir_curs,entry,"temp/atf_unit.sshfresh/*/*") {
        nentry++;
        prlog("atf_unit.sshfresh_leftover"<<Keyval("path",entry.pathname));
    }ind_end;
    TESTCMP(nentry, 0);
    algo::RemDirRecurse("temp/atf_unit.sshfresh", true);
}

// -----------------------------------------------------------------------------

// Decide ssh connection sharing from the text `ssh -G` prints, as lib_exec::GetSshFresh reads it:
// 1. Check that text with no control lines, and text with controlmaster false (ssh's print
//    of ControlMaster no) beside a refusing control path, share.
// 2. Make temp/atf_unit.sshconfig/w and check that controlmaster auto with a control path
//    there shares: the known negative, where a caller keeps sharing.
// 3. Make temp/atf_unit.sshconfig/ro with mode 500 and check that the same text with a control
//    path there takes its own connection; root ignores the mode, so a run as root skips it.
// 4. Check the options a caller passes to take its own connection.
void atf_unit::unittest_lib_exec_SshConfig() {
    algo::RemDirRecurse("temp/atf_unit.sshconfig", true);
    algo::CreateDirRecurse("temp/atf_unit.sshconfig/w");
    algo::CreateDirRecurse("temp/atf_unit.sshconfig/ro");
    chmod("temp/atf_unit.sshconfig/ro", 0500);
    TESTCMP(lib_exec::ParseSshFresh("user dkrusr\nhostname h1\nport 22\n"), false);
    TESTCMP(lib_exec::ParseSshFresh("controlmaster false\ncontrolpath temp/atf_unit.sshconfig/ro/cm-0123\n"), false);
    TESTCMP(lib_exec::ParseSshFresh("user dkrusr\ncontrolmaster auto\ncontrolpath temp/atf_unit.sshconfig/w/cm-0123\ncontrolpersist 600\n"), false);
    if (getuid() != 0) {
        TESTCMP(lib_exec::ParseSshFresh("user dkrusr\ncontrolmaster auto\ncontrolpath temp/atf_unit.sshconfig/ro/cm-0123\ncontrolpersist 600\n"), true);
    }
    chmod("temp/atf_unit.sshconfig/ro", 0700);
    TESTCMP(lib_exec::SshFreshOpts(), strptr("-o ControlMaster=no -o ControlPath=none"));
    algo::RemDirRecurse("temp/atf_unit.sshconfig", true);
}
