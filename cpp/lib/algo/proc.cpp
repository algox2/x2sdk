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
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/proc.cpp
//
// algo_lib::FProc spawns an external process from a fully formed argv (args[0] is
// the executable, resolved against PATH) and owns the lifecycle: redirects, timeout,
// pipes, process group, memory limit, CPU mask, wait, kill, status.
// ReaperFork runs a command in a pid namespace of its own, so every descendant dies
// with the namespace: when the command exits, the supervisor dies, or a kill is
// requested.  ProcStart of a proc with the reaper field set, and the generated Start
// of a command with the reaper field set, call it in the child.
// WatchGroupMaybe hands a process group to the watcher, a fork that kills it when the
// starter ends, however it ends.

#include "include/algo.h"
#include <poll.h>
#include <sys/socket.h>
#ifdef __linux__
#include <sys/prctl.h>
#include <sched.h>
#include <sys/syscall.h>
#endif
// the process environment; glibc's unistd.h declares it, macOS's declares nothing
extern char **environ;
#ifdef _COVERAGE
extern "C" void __gcov_dump(void);// gcc coverage runtime: write .gcda for counters accumulated so far
extern "C" void __gcov_reset(void);// gcc coverage runtime: zero the counters and re-enable dumping
#endif

// Write the line counters this process has accumulated to its .gcda files and zero them, so a
// later write or the exit adds only what runs after.  A coverage build writes the counters at exit
// and in its wrapper of each exec call; call this where the process is about to lose the right
// to write them before either (a SIGKILL, a jail's switch of user, Landlock or environment), or
// its lines read as never run.  Compiles to nothing outside a coverage build.
void algo_lib::CovFlush() {
#ifdef _COVERAGE
    __gcov_dump();
    __gcov_reset();
#endif
}

// Build a shell-legible rendering of the command line and redirects, for logging.
// Args are separated by two spaces so a value that itself contains a space stays
// visually distinguishable from the gap between args.
tempstr algo_lib::ProcToCmdline(algo_lib::FProc &proc) {
    tempstr retval;
    ind_beg(algo::StringAry_ary_curs,arg,proc.args) {
        if (ch_N(retval)) {
            retval << "  ";
        }
        retval << strptr_ToBash(arg);
    }ind_end;
    // Show file redirects only; "|" and "<&N"/">&N" are internal plumbing.
    if (algo_lib::RedirectFileQ(proc.fstdin)) {
        retval << " " << proc.fstdin;
    }
    if (algo_lib::RedirectFileQ(proc.fstdout)) {
        retval << " " << proc.fstdout;
    }
    if (algo_lib::RedirectFileQ(proc.fstderr)) {
        retval << " 2" << proc.fstderr;
    }
    return retval;
}

// Return the field of SPAWN that names the descriptor the child gets as DST_FD, which is 0, 1 or 2.
static i32 &SpawnFd(algo_lib::Spawn &spawn, int dst_fd) {
    return dst_fd == 0 ? spawn.fd_stdin : (dst_fd == 1 ? spawn.fd_stdout : spawn.fd_stderr);
}

// Return N when SPEC is a descriptor dup of the form <&N, >&N or >>&N, and -1 otherwise.
static int GetRedirectDupFd(algo::strptr spec) {
    int ret = -1;
    algo::StringIter iter(spec);
    if (SkipChar(iter, '<')) {
        // input redirect operator consumed
    } else if (SkipChar(iter, '>')) {
        (void)SkipChar(iter, '>');// optional second '>' (append)
    }
    if (SkipChar(iter, '&')) {
        ret = ParseI32(iter, -1);
    }
    return ret;
}

// Choose, in the parent, what the child of SPAWN gets as descriptor DST_FD (0, 1 or 2), from the
// redirect string REDIRECT.  Return 0, or -1 with the errno in spawn.err, and then SpawnStart
// makes no child.
//
// An empty REDIRECT keeps the descriptor the child inherits.  `|` makes a pipe: the child gets one
// end, and PIPE_END gets the other, the write end for DST_FD 0 and the read end for 1 and 2.
// `<&N`, `>&N` and `>>&N` with N of 0, 1 or 2 give the child what it gets as N, so a caller that
// redirects 0, 1 and 2 in that order merges stderr into a stdout pipe with `>&1`.  A larger N is
// the parent's own descriptor.  `<file`, `>file` and `>>file` open the file.
//
// Each descriptor this opens closes at exec, and SpawnStart closes the parent's copy of the
// child's end, so neither a later child nor the parent holds it by accident.  The child parses
// nothing, because a child that shares its parent's memory may not allocate.
int algo_lib::SpawnRedirect(algo_lib::Spawn &spawn, strptr redirect, int dst_fd, algo::Fildes &pipe_end) {
    int rc = 0;
    algo::strptr spec = Trimmed(redirect);
    int dup_fd = GetRedirectDupFd(spec);
    int src_fd = -1;
    bool own = false;
    if (spec == "") {
        // the child keeps the descriptor it inherits
    } else if (spec == "|") {
        int fd[2] = {-1, -1};
        rc = algo::Pipe2(fd, O_CLOEXEC);
        src_fd = dst_fd == 0 ? fd[0] : fd[1];
        pipe_end.value = dst_fd == 0 ? fd[1] : fd[0];
        own = rc == 0;
    } else if (dup_fd >= 0 && dup_fd <= 2) {
        src_fd = SpawnFd(spawn, dup_fd) >= 0 ? SpawnFd(spawn, dup_fd) : dup_fd;
    } else {
        src_fd = algo_lib::CreateRedirect(spec);
        rc = src_fd >= 0 ? fcntl(src_fd, F_SETFD, FD_CLOEXEC) : -1;
        own = src_fd >= 0;
    }
    if (own) {
        spawn.fd_own = u8(spawn.fd_own | (1 << dst_fd));
    }
    SpawnFd(spawn, dst_fd) = src_fd;
    if (rc != 0) {
        spawn.err = errno;
    }
    return rc;
}

// Make SPAWN ready for a child to read in place: resolve its path against PATH, and end the path,
// every arg and every environment entry with a zero byte.  SpawnStart calls this in the parent.  A caller that makes the
// child some other way calls it before the fork.
void algo_lib::SpawnPrep(algo_lib::Spawn &spawn) {
    if (spawn.path != "") {
        algo_lib::ResolveExecFname(spawn.path);
    }
    (void)Zeroterm(spawn.path);
    ind_beg(algo::StringAry_ary_curs, arg, spawn.args) {
        (void)Zeroterm(arg);
    }ind_end;
    ind_beg(algo::StringAry_ary_curs, entry, spawn.env) {
        (void)Zeroterm(entry);
    }ind_end;
}

// Give the child of SPAWN the parent's environment with ALGOFATALDIR set to DIR, and have the
// child set ALGOFATALPID to its own pid at the exec (Spawn.pidenv), so the child and a process
// it runs in place write their fatal record in DIR, and a process either one forks, whose pid
// differs, writes none (FatalPidQ).
static void SpawnFatalEnv(algo_lib::Spawn &spawn, algo::strptr dir) {
    algo::strptr name[] = {algo_lib::dev_envvar_ALGOFATALDIR, algo_lib::dev_envvar_ALGOFATALPID};
    ary_RemoveAll(spawn.env);
    for (char **env = environ; *env != NULL; env++) {
        algo::strptr entry(*env);
        algo::strptr key(algo::Pathcomp(entry, "=LL"));
        if (key != name[0] && key != name[1]) {
            ary_Alloc(spawn.env) = entry;
        }
    }
    ary_Alloc(spawn.env) << name[0] << "=" << dir;
    spawn.pidenv = name[1];
}

// Put ENTRY, NAME=VALUE, into ENVP of N entries: in place of the entry with the same NAME, or
// at the end, which grows N.  It writes only ENVP and N, so a spawned child may call it on arrays
// on its stack.
static void SpawnEnvpSet(char **envp, int &n, char *entry) {
    int keylen = 0;
    while (entry[keylen] != 0 && entry[keylen] != '=') {
        keylen++;
    }
    int at = n;
    for (int i = 0; i < n && at == n; i++) {
        if (strncmp(envp[i], entry, keylen + 1) == 0) {
            at = i;
        }
    }
    envp[at] = entry;
    n = at == n ? n + 1 : n;
}

// Write NAME=<the pid of this process> into BUF of SIZE bytes, zero-terminated, and return BUF.
// It writes only BUF, so a spawned child that shares its parent's memory may call it with a
// buffer on its stack.  u64_FmtBuf writes up to 24 bytes, so a NAME longer than SIZE less 26
// leaves the value empty.
static char *SpawnPidEntry(algo::strptr name, char *buf, int size) {
    int n = 0;
    if (name.n_elems + 26 <= size) {
        memcpy(buf, name.elems, name.n_elems);
        n = name.n_elems;
        buf[n++] = '=';
        n += int(algo::u64_FmtBuf(u64(getpid()), (u8*)buf + n));
    }
    buf[n] = 0;
    return buf;
}

// Fill SET with the CPUs of CPUS and return true; false when a CPU lies outside 0..CPU_SETSIZE-1.
// It writes only SET, so a spawned child that shares its parent's memory may call it.
static bool CpuSetReadMaybe(algo::I32RangeAry &cpus, cpu_set_t &set) {
    bool ok = true;
    CPU_ZERO(&set);
    ind_beg(algo::I32RangeAry_ary_curs, range, cpus) {
        for (i32 cpu = range.beg; ok && cpu < range.end; cpu++) {
            ok = cpu >= 0 && cpu < CPU_SETSIZE;
            if (ok) {
                CPU_SET(cpu, &set);
            }
        }
    }ind_end;
    return ok;
}

// Replace OUT with the CPUs of SET as ascending, merged ranges.
static void CpuSetPrint(cpu_set_t &set, algo::I32RangeAry &out) {
    ary_RemoveAll(out);
    for (i32 cpu = 0; cpu < CPU_SETSIZE; cpu++) {
        if (CPU_ISSET(cpu, &set)) {
            i32 n = ary_N(out);
            if (n > 0 && ary_qLast(out).end == cpu) {
                ary_qLast(out).end = cpu + 1;
            } else {
                algo::i32_Range &range = ary_Alloc(out);
                range.beg = cpu;
                range.end = cpu + 1;
            }
        }
    }
}

// Restrict the calling process to the CPUs of CPUS and return true.  Return false with errno
// set when the kernel refuses the mask (EINVAL: no CPU of it in the cpuset) or a CPU lies past
// CPU_SETSIZE (EINVAL).  It allocates nothing, so a spawned child calls it before its exec.
bool algo_lib::SetAffinityMaybe(algo::I32RangeAry &cpus) {
    cpu_set_t set;
    bool ok = CpuSetReadMaybe(cpus, set);
    if (!ok) {
        errno = EINVAL;
    } else {
        ok = sched_setaffinity(0, sizeof(set), &set) == 0;
    }
    return ok;
}

// Replace OUT with the CPUs the calling process may run on, as ascending ranges; empty where
// the system keeps no affinity (macOS).
void algo_lib::GetAffinity(algo::I32RangeAry &out) {
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) != 0) {
        CPU_ZERO(&set);
    }
    CpuSetPrint(set, out);
}

// Add the CPUs of CPUS to SET, passing over a CPU outside 0..CPU_SETSIZE-1.
static void CpuSetAdd(algo::I32RangeAry &cpus, cpu_set_t &set) {
    ind_beg(algo::I32RangeAry_ary_curs, range, cpus) {
        for (i32 cpu = i32_Max(range.beg, 0); cpu < range.end && cpu < CPU_SETSIZE; cpu++) {
            CPU_SET(cpu, &set);
        }
    }ind_end;
}

// Return how many distinct CPUs CPUS names; a range repeated or overlapping counts once, and a
// CPU past CPU_SETSIZE is not counted.
i32 algo_lib::CpuCount(algo::I32RangeAry &cpus) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CpuSetAdd(cpus, set);
    i32 ret = 0;
    for (i32 cpu = 0; cpu < CPU_SETSIZE; cpu++) {
        ret += CPU_ISSET(cpu, &set) ? 1 : 0;
    }
    return ret;
}

// Replace OUT with the CPUs of FROM that DROP does not name, as ascending ranges.  A CPU past
// CPU_SETSIZE is dropped from the result.
void algo_lib::CpuSubtract(algo::I32RangeAry &from, algo::I32RangeAry &drop, algo::I32RangeAry &out) {
    cpu_set_t keep;
    CPU_ZERO(&keep);
    CpuSetAdd(from, keep);
    cpu_set_t gone;
    CPU_ZERO(&gone);
    CpuSetAdd(drop, gone);
    cpu_set_t left;
    CPU_ZERO(&left);
    for (i32 cpu = 0; cpu < CPU_SETSIZE; cpu++) {
        if (CPU_ISSET(cpu, &keep) && !CPU_ISSET(cpu, &gone)) {
            CPU_SET(cpu, &left);
        }
    }
    CpuSetPrint(left, out);
}

// Replace OUT with the CPUs that A or B names, as ascending, merged ranges.  OUT may be A or
// B.  A CPU past CPU_SETSIZE is dropped from the result.
void algo_lib::CpuUnion(algo::I32RangeAry &a, algo::I32RangeAry &b, algo::I32RangeAry &out) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CpuSetAdd(a, set);
    CpuSetAdd(b, set);
    CpuSetPrint(set, out);
}

// Append the CPUs of CPUS to OUT as the hex mask the kernel reads from
// /proc/irq/default_smp_affinity and /sys/devices/virtual/workqueue/cpumask: 32-bit groups,
// most significant first, separated by commas, as many groups as the highest CPU needs ("0" for
// an empty set).  A CPU past CPU_SETSIZE is dropped.
void algo_lib::CpuMaskPrint(algo::I32RangeAry &cpus, algo::cstring &out) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CpuSetAdd(cpus, set);
    i32 ngroup = 0;
    for (i32 cpu = 0; cpu < CPU_SETSIZE; cpu++) {
        if (CPU_ISSET(cpu, &set)) {
            ngroup = cpu / 32 + 1;
        }
    }
    if (ngroup == 0) {
        out << "0";
    }
    for (i32 group = ngroup - 1; group >= 0; group--) {
        u32 word = 0;
        for (i32 bit = 0; bit < 32; bit++) {
            word |= CPU_ISSET(group * 32 + bit, &set) ? u32(1) << bit : 0;
        }
        algo::u64_PrintHex(word, out, 8, false);
        out << (group > 0 ? "," : "");
    }
}

// Turn this process, a child made for SPAWN, into the program that SPAWN names.  On success it
// does not return.  On failure it returns the errno of the step that failed, and the caller exits
// with code 127.
//
// In order, the child resets its signals, sets the death signal, joins its process group, sets
// its alarm, its CPU limit, its memory limit and its CPU affinity, gives descriptors 0, 1 and 2 their sources, closes every other
// descriptor when spawn.closefd asks, and execs.  It makes system calls only, it writes nothing
// but its own stack, and it changes only state that is its own: the memory map, and every flag
// that lives on it, is the parent's.  A child made by SpawnStart shares its parent's memory until the
// exec, so any other write would land in the parent, and an allocation would take a block the
// parent never gets back.  argv and envp are built on this stack from the strings SpawnPrep ended.
//
// A signal sent to the child before the reset waits for it.  The parent blocked every signal
// before the child existed, and ResetChildSignal unblocks them only once each has its default
// disposition or is ignored.  So a parent's handler never runs in the child, where it would run
// the parent's code on the parent's data.  The death signal is bound to the parent that made the
// child.  A parent that died before the child set it leaves the child with another parent, and
// the child then stops with ESRCH.  A spawn.ppid of 0 skips that test.
int algo_lib::SpawnExec(algo_lib::Spawn &spawn) {
    int err = 0;
    algo_lib::ResetChildSignal(spawn.sigign);
#ifdef __linux__
    // the death signal alone.  DieWithParent also sets the dumpable flag, which belongs to the
    // memory map, and the map is the parent's until the exec, which sets the flag anew anyway.
    (void)prctl(PR_SET_PDEATHSIG, SIGKILL);
#else
    algo_lib::DieWithParent();
#endif
    if (spawn.ppid != 0 && getppid() != spawn.ppid) {
        err = ESRCH;
    }
    if (err == 0 && spawn.pgid >= 0) {
        // a group that cannot be joined leaves the child in its parent's group, as a fork did
        (void)setpgid(0, spawn.pgid);
    }
    if (err == 0 && spawn.timeout > 0) {
        (void)alarm(spawn.timeout);
    }
    if (err == 0 && spawn.cputime > 0) {
        struct rlimit rlim;
        rlim.rlim_cur = rlim_t(spawn.cputime);
        rlim.rlim_max = rlim.rlim_cur;
        (void)setrlimit(RLIMIT_CPU, &rlim);
    }
    if (err == 0 && spawn.memlimitmb > 0) {
        // a ceiling on the child's private writable memory, so the shared segments it maps
        // are not charged to it; soft and hard, so a child that drops privileges cannot raise
        // it, and the child sees allocation failure at the limit
        struct rlimit rlim;
        rlim.rlim_cur = rlim_t(spawn.memlimitmb) * 1000000;
        rlim.rlim_max = rlim.rlim_cur;
        (void)setrlimit(RLIMIT_DATA, &rlim);
    }
    if (err == 0 && spawn.corelimitmb > 0) {
        // a ceiling on the child's core file, soft and hard.  The kernel writes a core in
        // address order and stops at the ceiling, and the stacks lie at the top, so a ceiling
        // below the child's memory leaves a core without a backtrace.  An unprivileged
        // process cannot raise its hard limit, so the ceiling stops at the inherited one.
        struct rlimit rlim;
        rlim_t want = rlim_t(spawn.corelimitmb) * 1000000;
        if (getrlimit(RLIMIT_CORE, &rlim) == 0 && rlim.rlim_max != RLIM_INFINITY && rlim.rlim_max < want) {
            want = rlim.rlim_max;
        }
        rlim.rlim_cur = want;
        rlim.rlim_max = want;
        (void)setrlimit(RLIMIT_CORE, &rlim);
    }
    if (err == 0 && ary_N(spawn.coreaffinity) > 0) {
        // a CPU the kernel refuses fails the start, so a child never runs on CPUs nobody asked for
        bool ok = algo_lib::SetAffinityMaybe(spawn.coreaffinity);
        err = ok ? 0 : errno;
    }
    for (int dst_fd = 0; dst_fd < 3; dst_fd++) {
        int src_fd = SpawnFd(spawn, dst_fd);
        // a source already in place still carries its close-at-exec flag, which dup2 would clear
        int rc = src_fd == dst_fd ? fcntl(dst_fd, F_SETFD, 0) : 0;
        if (src_fd >= 0 && src_fd != dst_fd) {
            rc = dup2(src_fd, dst_fd);
        }
        if (err == 0 && src_fd >= 0 && rc == -1) {
            err = errno;
        }
    }
    if (err == 0 && spawn.closefd) {
        algo_lib::CloseInheritedFd(spawn.errfd);
    }
    if (err == 0) {
        char **argv = (char**)alloca((ary_N(spawn.args) + 1) * sizeof(char*));
        ind_beg(algo::StringAry_ary_curs, arg, spawn.args) {
            argv[ind_curs(arg).index] = arg.ch_elems;
        }ind_end;
        argv[ary_N(spawn.args)] = NULL;
        char **envp = environ;
        char pidbuf[128];
        if (ary_N(spawn.env) > 0) {
            envp = (char**)alloca((ary_N(spawn.env) + 3) * sizeof(char*));
            ind_beg(algo::StringAry_ary_curs, entry, spawn.env) {
                envp[ind_curs(entry).index] = entry.ch_elems;
            }ind_end;
            int nenv = ary_N(spawn.env);
            if (spawn.pidenv != "") {
                SpawnEnvpSet(envp, nenv, SpawnPidEntry(spawn.pidenv, pidbuf, int(sizeof(pidbuf))));
            }
#ifndef __linux__
            // off Linux the child is forked, and DieWithParent above set ALGO_DIE_WITH in the
            // child's own environment, which the parent's copy in SPAWN.env lacks
            int keylen = int(strlen(algo_lib::dev_envvar_ALGO_DIE_WITH));
            for (char **env = environ; *env != NULL; env++) {
                if (strncmp(*env, algo_lib::dev_envvar_ALGO_DIE_WITH, keylen) == 0 && (*env)[keylen] == '=') {
                    SpawnEnvpSet(envp, nenv, *env);
                }
            }
#endif
            envp[nenv] = NULL;
        }
#ifdef __linux__
        // the system call itself, because a coverage build turns a call to execv into one
        // that first writes the profile counters, which here are the parent's, and marks
        // them written, so the parent's own counts after this spawn would never be saved
        (void)syscall(SYS_execve, spawn.path.ch_elems, argv, envp);
#else
        (void)execve(spawn.path.ch_elems, argv, envp);
#endif
        err = errno;
    }
    return err;
}

// Close the parent's copies of the descriptors that SpawnRedirect opened for the child of SPAWN.
// SpawnStart calls this once the child has exec'd.  A caller that makes the child some other way
// calls it after the fork.
void algo_lib::SpawnCloseFd(algo_lib::Spawn &spawn) {
    for (int dst_fd = 0; dst_fd < 3; dst_fd++) {
        if ((spawn.fd_own >> dst_fd) & 1) {
            (void)close(SpawnFd(spawn, dst_fd));
        }
    }
    spawn.fd_own = 0;
}

// Run SpawnExec in a child made for the Spawn that ARG points at, write the errno it returns into
// spawn.errfd, and exit with code 127.  A child that exec'd writes nothing, and the pipe closes at
// the exec.
static int SpawnChild(void *arg) {
    algo_lib::Spawn &spawn = *(algo_lib::Spawn*)arg;
    i32 err = algo_lib::SpawnExec(spawn);
    ssize_t nwrite = write(spawn.errfd, &err, sizeof(err));
    (void)nwrite;
    _exit(127);
    return 127;
}

// Start the child that SPAWN describes, and return its pid, or -1 when no child was made.  The
// call returns once the child has exec'd or failed to.  spawn.err then holds the errno of the step
// that failed, or 0, and spawn.pid the pid.  A child that failed after it was made exits with code
// 127, and the caller reaps it as it reaps any other.  A spawn.err that a SpawnRedirect left
// stands, and no child is made.  Either way the parent's copies of the descriptors that
// SpawnRedirect opened for the child are closed before this returns.
//
// Say a process holds its pools on private huge pages and forks to run a command.  The child's
// first write to any pooled byte, such as the pid the fork returned or a zero ending an arg,
// copies a huge page.  The copy needs a free page from the host's pool at that instant, and on a
// host whose pool other processes drained the kernel answers with SIGBUS.  The child dies before
// it execs.  A child that copies no page asks the pool for nothing.  So on Linux the child is made
// with clone(CLONE_VM|CLONE_VFORK).  It runs on a stack of its own in the parent's memory, and the
// parent's thread waits until the child has exec'd or exited.  The stack holds argv and envp, so
// its size is a fixed floor plus a pointer per arg and per environment entry.  Off Linux there are no hugetlb pools, and the child is
// forked.
//
// The child reports a failed step through a pipe that closes at exec, on every platform.  The
// memory it shares with its parent cannot carry the report, because valgrind makes such a clone
// a fork, and the child's write would then land in the child's own copy.  The parent reads the
// pipe once the child has exec'd or exited, so the read finds the errno or the end of the pipe at
// once.  The pipe's write end sits above 2, where no dup2 onto a standard descriptor reaches it,
// and the child keeps it open when it closes every other inherited descriptor.
//
// A launcher that runs many commands at once, each with its output files open, can sit at its
// descriptor limit.  A spawn makes its child there all the same, with no pipe, as a fork did:
// the child needs no descriptor of the parent's to exec, and only a failed exec loses its errno,
// showing as exit code 127 alone.
int algo_lib::SpawnStart(algo_lib::Spawn &spawn) {
    algo_lib::SpawnPrep(spawn);
    spawn.ppid = getpid();
    int err = spawn.err;
    int report[2] = {-1, -1};
    if (err == 0 && algo::Pipe2(report, O_CLOEXEC) != 0) {
        // no pipe: the child starts without a report
        report[0] = -1;
        report[1] = -1;
    }
    if (report[1] >= 0 && report[1] < 3) {
        int high = fcntl(report[1], F_DUPFD_CLOEXEC, 3);
        (void)close(report[1]);
        report[1] = high;
    }
    spawn.errfd = report[1];
    sigset_t all;
    sigset_t old;
    sigfillset(&all);
    (void)sigprocmask(SIG_SETMASK, &all, &old);
    int pid = -1;
#ifdef __linux__
    size_t nbyte = (65536 + (ary_N(spawn.args) + ary_N(spawn.env) + 4) * sizeof(char*) + 4095) & ~size_t(4095);
    void *stack = err == 0 ? mmap(NULL, nbyte, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0) : MAP_FAILED;
    if (stack != MAP_FAILED) {
        pid = clone(SpawnChild, (u8*)stack + nbyte, CLONE_VM | CLONE_VFORK | SIGCHLD, &spawn);
    }
#else
    if (err == 0) {
        pid = fork();
    }
    if (pid == 0) {
        (void)SpawnChild(&spawn);
    }
#endif
    if (err == 0 && pid == -1) {
        err = errno;
    }
#ifdef __linux__
    if (stack != MAP_FAILED) {
        (void)munmap(stack, nbyte);
    }
#endif
    (void)sigprocmask(SIG_SETMASK, &old, NULL);
    if (spawn.errfd >= 0) {
        (void)close(spawn.errfd);
    }
    spawn.errfd = -1;
    if (pid > 0) {
        i32 child_err = 0;
        ssize_t nread = -1;
        do {
            nread = read(report[0], &child_err, sizeof(child_err));
        } while (nread == -1 && errno == EINTR);
        err = nread == ssize_t(sizeof(child_err)) ? child_err : 0;
    }
    if (report[0] >= 0) {
        (void)close(report[0]);
    }
    algo_lib::SpawnCloseFd(spawn);
    spawn.err = err;
    spawn.pid = pid;
    return pid;
}

// Let the descriptor FD, a parent's end of a pipe, reach the children started after this one.
static void KeepAcrossExec(algo::Fildes fd) {
    if (fd.value >= 0) {
        (void)fcntl(fd.value, F_SETFD, 0);
    }
}

// Start the command of SPAWN for PROC under an init that kills every descendant with it.  The
// forked child becomes the incarnation's relay, which never execs; the command that ReaperFork
// forks below it runs SPAWN through SpawnExec.  Return the relay's pid, or -1 with spawn.err
// set.  Set CMDPID to the pid the command reports once its signal dispositions are reset, so a
// signal sent after the read reaches it, or 0 when none reported (namespaces refused, the
// init or the command died first); to the relay's host pid when the report pipe failed.
static int ProcStartReaper(algo_lib::FProc &proc, algo_lib::Spawn &spawn, i32 &cmdpid) {
    int report_pipe[2] = {-1,-1}; // [0]=command pid (read), [1]=command (write)
    if (pipe(report_pipe) != 0) {
        report_pipe[0] = -1; // no report: the command pid reads as the relay's
        report_pipe[1] = -1;
    }
    algo_lib::SpawnPrep(spawn);
    int pid = spawn.err == 0 ? algo_lib::ForkChild() : -1;
    if (pid == 0) {
        algo_lib::DieWithParent();
        if (proc.pgroup) {
            (void)setpgid(0, 0);
        }
        if (report_pipe[0] >= 0) {
            (void)close(report_pipe[0]);
        }
        // the relay and the init never exec, so they take the mask here or keep a pinned
        // parent's core; the command's SpawnExec applies it again and fails on a refused CPU
        if (ary_N(spawn.coreaffinity) > 0) {
            (void)algo_lib::SetAffinityMaybe(spawn.coreaffinity);
        }
        algo_lib::ReaperFork(report_pipe[1], proc.fataldir);
        int err = algo_lib::SpawnExec(spawn);
        prerr("algo_lib.proc_execv"
              <<Keyval("errno",err)
              <<Keyval("errstr",strerror(err))
              <<Keyval("comment","Execv failed"));
        _exit(127); // if failed to start, exit anyway
    } else if (pid == -1 && spawn.err == 0) {
        spawn.err = errno; // failed to fork
    } else if (pid > 0 && proc.pgroup) {
        // mirror the relay's setpgid, so a group kill racing the relay's first quantum finds
        // the group; EACCES (the relay's own setpgid won) is the benign side of the race
        (void)setpgid(pid, pid);
    }
    algo_lib::SpawnCloseFd(spawn);
    cmdpid = pid > 0 ? algo_lib::GetChildHostPid(pid) : pid; // published pids are host pids
    if (report_pipe[1] >= 0) {
        (void)close(report_pipe[1]);
    }
    if (report_pipe[0] >= 0) {
        i32 reported = 0;
        ssize_t nread = -1;
        do {
            nread = pid > 0 ? read(report_pipe[0], &reported, sizeof(reported)) : 0;
        } while (nread == -1 && errno == EINTR);
        cmdpid = nread == ssize_t(sizeof(reported)) ? reported : 0;
        (void)close(report_pipe[0]);
    }
    return pid;
}

// Start the subprocess of PROC if it is not already running and return 0, or the errno when
// no child was made.  The parent describes the whole child (argv, descriptors, group, memory
// limit, CPU mask) in an algo_lib::Spawn, and SpawnStart makes a child that runs it in the
// parent's memory; with PROC.reaper the child runs under an init that kills every descendant
// with it (ProcStartReaper).  PROC.cmdpid gets the host pid of the command.  For each
// redirect set to "|", make a pipe and expose the parent's end on PROC (to_stdin /
// from_stdout / from_stderr).  To merge stderr into the stdout pipe, set fstdout="|" and
// fstderr=">&1".  A child that fails to exec is logged here, in the parent, and exits with
// code 127.  Under _db.watch_pgroup, a child whose group no watcher took is killed
// (WatchGroupMaybe) and reaped, and the return is EPIPE.  Nothing on this path throws: amc
// declares each generated Start and Exec that calls ProcStart nothrow, so a throw here ends the
// process in std::terminate.
int algo_lib::ProcStart(algo_lib::FProc &proc) {
    int retval = 0;
    if (proc.pid == 0) {
        verblog(algo_lib::ProcToCmdline(proc)); // maybe print command
#ifdef WIN32
        tempstr cmdline(algo_lib::ProcToCmdline(proc));
        algo::cstring path;
        algo::cstring *p0 = algo::ary_Find(proc.args, 0);
        if (p0 != NULL) {
            path = *p0;
            algo_lib::ResolveExecFname(path);
        }
        proc.pid = dospawn(Zeroterm(path),Zeroterm(cmdline),proc.timeout,proc.fstdin,proc.fstdout,proc.fstderr);
#else
        algo_lib::Spawn spawn;
        algo::cstring *exe = algo::ary_Find(proc.args, 0);
        if (exe != NULL) {
            spawn.path = *exe;
        }
        spawn.args = proc.args;
        // own process group: a kill by the child's pid alone would orphan its descendants alive
        spawn.pgid = proc.pgroup && !proc.reaper ? 0 : -1;
        spawn.timeout = proc.timeout;
        spawn.memlimitmb = proc.memlimitmb;
        spawn.corelimitmb = proc.corelimitmb;
        spawn.coreaffinity = proc.coreaffinity;
        spawn.closefd = proc.closefd;
        if (proc.fataldir != "") {
            SpawnFatalEnv(spawn, proc.fataldir);
        }
        // stdout is redirected before stderr, so fstderr=">&1" merges stderr into the stdout pipe
        (void)algo_lib::SpawnRedirect(spawn, proc.fstdin, 0, proc.to_stdin);
        (void)algo_lib::SpawnRedirect(spawn, proc.fstdout, 1, proc.from_stdout);
        (void)algo_lib::SpawnRedirect(spawn, proc.fstderr, 2, proc.from_stderr);
        if (proc.reaper) {
            proc.pid = ProcStartReaper(proc, spawn, proc.cmdpid);
        } else {
            // SpawnStart returns once the child has exec'd, so its process group already exists
            proc.pid = algo_lib::SpawnStart(spawn);
            proc.cmdpid = proc.pid > 0 ? algo_lib::GetChildHostPid(proc.pid) : proc.pid; // published pids are host pids
        }
        bool watched = true;
        if (algo_lib::_db.watch_pgroup && spawn.pgid == 0 && proc.pid > 0) {
            watched = algo_lib::WatchGroupMaybe(proc.pid, 0);
        }
        if (!watched) {
            algo_lib::ProcWait(proc);
        }
        if (!proc.cloexec) {
            KeepAcrossExec(proc.to_stdin);
            KeepAcrossExec(proc.from_stdout);
            KeepAcrossExec(proc.from_stderr);
        }
        if (spawn.err != 0) {
            prerr("algo_lib.proc_execv"
                  <<Keyval("errno",spawn.err)
                  <<Keyval("errstr",strerror(spawn.err))
                  <<Keyval("comment","Execv failed"));
        }
        retval = proc.pid == -1 ? spawn.err : watched ? 0 : EPIPE;
#endif
    }
    proc.status = proc.pid > 0 ? 0 : -1; // if didn't start, set error status
    return retval;
}

// Wait for the subprocess to exit.  Close to_stdin first so the child sees EOF; wait
// (restarting on EINTR), store the status, clear the pid, close the read ends.  Drain
// from_stdout / from_stderr before calling, to avoid deadlock.
void algo_lib::ProcWait(algo_lib::FProc &proc) {
    algo_lib::Close(proc.to_stdin);
    if (proc.pid > 0) {
        int wait_flags = 0;
        int wait_status = 0;
        int rc = -1;
        do {
            rc = waitpid(proc.pid,&wait_status,wait_flags);
        } while (rc==-1 && errno==EINTR);
        if (rc == proc.pid) {
            proc.status = wait_status;
            proc.pid = 0;
        }
    }
    algo_lib::Close(proc.from_stdout);
    algo_lib::Close(proc.from_stderr);
}

// Reap the subprocess if it already exited, without waiting.  TRUE when it is no
// longer running, and then its status is stored and its pid cleared so ProcExitCode
// answers for it; FALSE while it runs.  A step calls this because a step may not
// block and ProcWait does.  A never-started proc reads as not running; proc.status is
// -1 when ProcStart failed to fork or exec.  The caller drains pipes; this closes none.
bool algo_lib::ProcReapQ(algo_lib::FProc &proc) {
    bool ret = proc.pid == 0;
    if (proc.pid > 0) {
        int wait_status = 0;
        int rc = -1;
        do {
            rc = waitpid(proc.pid,&wait_status,WNOHANG);
        } while (rc==-1 && errno==EINTR);
        if (rc == proc.pid) {
            proc.status = wait_status;
            proc.pid    = 0;
            ret         = true;
        }
    }
    return ret;
}

// Kill the subprocess with SIGKILL and reap it; no-op when not running.  A pgroup
// child dies with its descendants; a reaper child's init kills every descendant.
void algo_lib::ProcKill(algo_lib::FProc &proc) {
    if (proc.pid > 0) {
        if (proc.reaper) {
            (void)algo_lib::ReaperSignal(proc.pid, 9, true);
        } else {
            kill(proc.pgroup ? -proc.pid : proc.pid, 9);
        }
        algo_lib::ProcWait(proc);
    }
}

// Replace this process with the program of PROC.args, searching PATH for a relative args[0],
// as a tool that hands its process over does.  Return -1 only when the exec fails; errno says why.
// The process keeps its own descriptors, limits and process group.
int algo_lib::ProcExecv(algo_lib::FProc &proc) {
    char **argv = (char**)alloca((ary_N(proc.args)+1)*sizeof(*argv));
    ind_beg(algo::StringAry_ary_curs,arg,proc.args) {
        argv[ind_curs(arg).index] = Zeroterm(arg);
    }ind_end;
    argv[ary_N(proc.args)] = NULL;
    algo::cstring path;
    algo::cstring *exe = algo::ary_Find(proc.args, 0);
    if (exe != NULL) {
        path = *exe;
    }
    algo_lib::ResolveExecFname(path);
    return execv(Zeroterm(path),argv);
}

// Start the subprocess and wait for it; return its wait() status.
int algo_lib::ProcExec(algo_lib::FProc &proc) {
    algo_lib::ProcStart(proc);
    algo_lib::ProcWait(proc);
    return proc.status;
}

// Execute the subprocess; throw an algo_lib.exec error when the child exits nonzero
// (DescribeWaitStatus supplies the comment).
void algo_lib::ProcExecX(algo_lib::FProc &proc) {
    int rc = algo_lib::ProcExec(proc);
    vrfy(rc==0, tempstr() << "algo_lib.exec"
         << Keyval("cmd", algo_lib::ProcToCmdline(proc))
         << Keyval("comment", algo::DescribeWaitStatus(proc.status)));
}

// Decode the last wait() status into the child's exit code, or -1 if a signal killed
// it or it is not reaped.
int algo_lib::ProcExitCode(algo_lib::FProc &proc) {
    int ret = -1;
    if (proc.pid == 0 && WIFEXITED(proc.status)) {
        ret = WEXITSTATUS(proc.status);
    }
    return ret;
}

#ifdef __linux__
// Write TEXT to the file at PATH in one write and return whether all of it was
// written.  The /proc files that map ids refuse a second write.
static bool ReaperFileWrite(algo::strptr path, algo::strptr text) {
    tempstr name(path);
    int fd = open(algo::Zeroterm(name), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    bool ret = fd >= 0 && write(fd, text.elems, text.n_elems) == ssize_t(text.n_elems);
    if (fd >= 0) {
        (void)close(fd);
    }
    return ret;
}

// Close every descriptor except KEEP, put /dev/null on 0, 1 and 2, and return the
// number KEEP has now.  KEEP moves above 2 first, so a pipe on a standard descriptor
// survives.  This keeps the relay and init off the supervisor's sockets and its
// output pipe.
static int ReaperCloseAllBut(int keep) {
    int high = fcntl(keep, F_DUPFD, 3);
    if (high > 3) {
        (void)close_range(3, high - 1, 0);
    }
    (void)close_range(high + 1, ~0U, 0);
    int devnull = open("/dev/null", O_RDWR);
    (void)dup2(devnull, 0);
    (void)dup2(devnull, 1);
    (void)dup2(devnull, 2);
    if (devnull > 2) {
        (void)close(devnull);
    }
    return high;
}

// Exit with wait status STATUS, dying of its signal or exiting with its code, so the
// parent's wait reads what the original process would have given.
static void ReaperExitAs(int status) {
    if (WIFSIGNALED(status)) {
        int termsig = WTERMSIG(status);
        struct rlimit nocore;
        nocore.rlim_cur = 0;
        nocore.rlim_max = 0;
        (void)setrlimit(RLIMIT_CORE, &nocore);
        (void)signal(termsig, SIG_DFL);
        sigset_t one;
        sigemptyset(&one);
        sigaddset(&one, termsig);
        (void)sigprocmask(SIG_UNBLOCK, &one, NULL);
        (void)kill(getpid(), termsig);
        _exit(128 + termsig);
    }
    _exit(WEXITSTATUS(status));
}

// Run pid 1 of the incarnation's namespace until COMMAND exits, then write its wait
// status to STATUS_FD and exit.  Orphans reparent to pid 1, so the loop reaps whatever
// exits.  The exit ends the incarnation: the kernel SIGKILLs every process left in
// the namespace.  The relay queues a group signal, and pid 1 sends it with kill(-1),
// which reaches every other process, including one that left the group.
static void ReaperInitRun(pid_t command, int status_fd) {
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigaddset(&mask, SIGRTMIN + 1);
    int command_status = 0;
    bool done = false;
    while (!done) {
        siginfo_t info;
        int sig = sigwaitinfo(&mask, &info);
        if (sig == SIGRTMIN + 1 && info.si_code == SI_QUEUE) {
            (void)kill(-1, info.si_value.sival_int & 0xff);
        }
        int wstatus = 0;
        pid_t pid = 0;
        do {
            pid = waitpid(-1, &wstatus, WNOHANG);
            if (pid == command) {
                command_status = wstatus;
                done = true;
            }
        } while (pid > 0);
    }
    ssize_t nwrite = write(status_fd, &command_status, sizeof(command_status));
    (void)nwrite;
    _exit(0);
}

// Run the relay of an incarnation until its INIT exits, then exit as the command did.
// CMDPID is the command's host pid; STATUS_FD is where the init leaves its wait
// status.  The relay is the process the supervisor forked, signals and reaps, and it
// carries out ReaperSignal's requests: SIGKILL goes to the init and takes the whole
// namespace, a group signal goes to the init to send on, any other signal goes to the
// command by its pid in the relay's namespace.  It never signals a group it is in, so
// a SIGSTOP leaves it free to serve the SIGCONT or SIGKILL.  An init that exits
// without a status was killed, and the relay reports SIGKILL.  The relay renames the
// command's death record and core directory in DIR to its own host pid, which the supervisor
// reads.
static void ReaperRelayRun(pid_t init, pid_t cmdpid, int status_fd, algo::strptr dir) {
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigaddset(&mask, SIGRTMIN + 1);
    pid_t command = algo_lib::GetLocalPid(cmdpid);
    bool done = false;
    while (!done) {
        siginfo_t info;
        int sig = sigwaitinfo(&mask, &info);
        if (sig == SIGRTMIN + 1 && info.si_code == SI_QUEUE) {
            int req = info.si_value.sival_int & 0xff;
            bool group = (info.si_value.sival_int & 0x100) != 0;
            if (req == SIGKILL) {
                (void)kill(init, SIGKILL);
            } else if (group) {
                (void)sigqueue(init, SIGRTMIN + 1, info.si_value);
            } else if (command != 0) {
                // pid 0 would signal the relay's own group: the command is already gone
                (void)kill(command, req);
            }
        }
        int wstatus = 0;
        done = waitpid(init, &wstatus, WNOHANG) == init;
    }
    int command_status = SIGKILL;
    ssize_t nread = read(status_fd, &command_status, sizeof(command_status));
    if (nread != ssize_t(sizeof(command_status))) {
        command_status = SIGKILL;
    }
    // DIR is the directory the spawner gave the command (algo_lib.FProc.fataldir); a spawner
    // that gave none moves nothing
    if (ch_N(dir) > 0) {
        // the command's record and core directory move to the relay's pid, which the supervisor
        // reaps (lib_ams::DeathCause, lib_ams::KeepCore)
        algo::strptr ext[] = {"fatal", "core"};
        for (int i = 0; i < 2; i++) {
            tempstr from(algo_lib::GetDeathFile(dir, cmdpid, ext[i]));
            tempstr to(algo_lib::GetDeathFile(dir, algo_lib::GetHostPid(), ext[i]));
            (void)rename(algo::Zeroterm(from), algo::Zeroterm(to));
        }
    }
    ReaperExitAs(command_status);
}

// Enter a pid namespace of its own, and return whether every step succeeded.  The pid
// namespace applies at the next fork.  Root that holds CAP_SYS_ADMIN creates it in the
// host's user namespace, where it keeps the power to switch a confined command to its slot
// user (ams_bridge::JailExec).  Any other process first enters a user namespace, mapping
// UID and GID to themselves, which lets it create the pid namespace; there a slot user has
// no id, so a root supervisor without CAP_SYS_ADMIN runs no confined command (JailExec says so).
static bool ReaperUnshare(uid_t uid, gid_t gid) {
    bool ok = geteuid() == 0 && unshare(CLONE_NEWPID) == 0;
    if (!ok) {
        ok = unshare(CLONE_NEWUSER | CLONE_NEWPID) == 0;
        ok = ok && ReaperFileWrite("/proc/self/setgroups", "deny");
        ok = ok && ReaperFileWrite("/proc/self/uid_map", tempstr() << uid << " " << uid << " 1");
        ok = ok && ReaperFileWrite("/proc/self/gid_map", tempstr() << gid << " " << gid << " 1");
    }
    return ok;
}

#endif

// Return whether this process runs in a container: /.dockerenv marks docker,
// /run/.containerenv podman, and the kubelet sets KUBERNETES_SERVICE_HOST in a pod.
bool algo_lib::ContainerQ() {
    return access("/.dockerenv", F_OK) == 0
        || access("/run/.containerenv", F_OK) == 0
        || getenv("KUBERNETES_SERVICE_HOST") != NULL;
}

// Return the remedy for a host that refused an incarnation's namespaces; CONTAINER
// says whether the process runs in a container (ContainerQ).
// Docker's default seccomp profile refuses `unshare` without CAP_SYS_ADMIN, and a
// host whose AppArmor restricts unprivileged user namespaces refuses the namespace.
// The sysctl for the second does nothing in a container, where seccomp applies first.
// So in a container the remedy names a profile that allows only the one unshare an
// incarnation makes.  A call lltui confines with Landlock cannot write
// /proc/self/uid_map, and every process it starts inherits the confinement, so
// either remedy says that only a person, from a terminal, runs the command there.
algo::strptr algo_lib::GetReaperRemedy(bool container) {
    return container
        ? algo::strptr("run the container under a seccomp profile that allows unshare(CLONE_NEWUSER|CLONE_NEWPID);"
                       " a call lltui confines cannot map the ids, and nothing it starts leaves the confinement, so a person runs the command from a terminal, e.g. lltui -sh:<command> -confine:N")
        : algo::strptr("allow unprivileged user namespaces, e.g. sysctl kernel.apparmor_restrict_unprivileged_userns=0;"
                       " a call lltui confines cannot map the ids, and nothing it starts leaves the confinement, so a person runs the command from a terminal, e.g. lltui -sh:<command> -confine:N");
}

// Fork a child that creates an incarnation's user and pid namespaces, as ReaperFork's
// relay does, wait for it, and return whether it succeeded.  Off Linux return true.
// A host that refuses the namespaces runs no userproc, and the relay learns it after
// the create was answered.  So a supervisor calls this once at boot, and the cluster
// places userprocs only where it is true.
bool algo_lib::ProbeReaper() {
    bool ok = true;
#ifdef __linux__
    uid_t uid = getuid();
    gid_t gid = getgid();
    pid_t pid = fork();
    if (pid == 0) {
        _exit(ReaperUnshare(uid, gid) ? 0 : 1);
    }
    int status = 0;
    pid_t done = -1;
    do {
        done = pid > 0 ? waitpid(pid, &status, 0) : -1;
    } while (done == -1 && errno == EINTR);
    ok = done == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
    return ok;
}

// Make this freshly forked child the relay of a new incarnation, and return in a
// grandchild, the command, which goes on to exec.  The relay never returns.
// A command may fork descendants that leave its process group with setsid or are
// adopted by the host's init, which a group kill and the first child's death signal
// miss.  So the incarnation runs in its own pid namespace.  The relay creates it and
// its first child, the init, is pid 1.  When pid 1 exits, the kernel SIGKILLs every
// process left, and none can leave.  Death signals chain the namespace to the
// supervisor: its death kills the relay, and the relay's kills the init.  The init
// forks the command as pid 2, because pid 1 ignores signals it has no handler for.
// The relay leads its own process group and ignores every signal it can.  The command
// restores default dispositions, then writes its host pid to REPORT_FD, a pipe the
// parent reads, and returns.  Until the reset the command ignores what the relay
// ignores, so the report marks the moment a signal can reach it.  The relay and init
// close every other descriptor.  A host that refuses the namespaces
// gets no incarnation: the relay writes the reason to its death record in FATALDIR, the
// directory the spawner gave the command, and exits 127,
// as a failed exec does, and the parent's read sees EOF.
// Off Linux this child is the command: it reports its own pid and returns at once.
void algo_lib::ReaperFork(int report_fd, algo::strptr fataldir) {
#ifdef __linux__
    uid_t uid = getuid();
    gid_t gid = getgid();
    // the relay's host pid names its death record, and the init tests the relay's liveness by it in the host's procfs
    int relay_host = algo_lib::GetHostPid();
    // the incarnation's group is the relay's, and never the supervisor's
    (void)setpgid(0, 0);
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigaddset(&mask, SIGRTMIN + 1);
    (void)sigprocmask(SIG_BLOCK, &mask, NULL);
    for (int sig = 1; sig < NSIG; sig++) {
        // an ignored signal is discarded even while blocked, so the two the relay waits on keep theirs
        if (sig != SIGCHLD && sig != SIGRTMIN + 1) {
            (void)signal(sig, SIG_IGN);
        }
    }
    int status_pipe[2] = {-1, -1};
    bool ok = pipe(status_pipe) == 0 && ReaperUnshare(uid, gid);
    int err = errno;
    pid_t init = ok ? fork() : -1;
    if (!ok) {
        tempstr reason;
        reason << "algo_lib.reaper_namespace" << Keyval("errno", err) << Keyval("errstr", strerror(err))
               << Keyval("remedy", algo_lib::GetReaperRemedy(algo_lib::ContainerQ())) << eol;
        // a death record is named by the host pid, which is the pid the supervisor reads it by
        if (ch_N(fataldir) > 0) {
            (void)ReaperFileWrite(algo_lib::GetDeathFile(fataldir, relay_host, "fatal"), reason);
        }
        ssize_t nwrite = write(2, reason.ch_elems, reason.ch_n);
        (void)nwrite;
        _exit(127);
    } else if (init == 0) {
        (void)prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (algo_lib::HostPidGoneQ(relay_host)) {
            _exit(127);
        }
        pid_t command = fork();
        if (command == 0) {
            // the report comes after the reset, so a signal the parent sends once it reads the pid finds default dispositions
            algo_lib::ResetChildSignal();
            i32 self = algo_lib::GetHostPid();
            ssize_t nreport = write(report_fd, &self, sizeof(self));
            (void)nreport;
            (void)close(status_pipe[0]);
            (void)close(status_pipe[1]);
            (void)close(report_fd);
        } else if (command > 0) {
            // the init sees its children by host pid in the host's procfs
            int self = algo_lib::GetHostPid();
            tempstr path;
            path << "/proc/" << self << "/task/" << self << "/children";
            i32 cmdpid = i32(algo::ParseI64(algo::Trimmed(algo::FileToString(path, algo::FileFlags())), 0));
            ssize_t nstatus = write(status_pipe[1], &cmdpid, sizeof(cmdpid));
            (void)nstatus;
            int status_fd = ReaperCloseAllBut(status_pipe[1]);
            ReaperInitRun(command, status_fd);
        } else {
            _exit(127);
        }
    } else if (init > 0) {
        (void)close(status_pipe[1]);
        (void)close(report_fd);
        int status_fd = ReaperCloseAllBut(status_pipe[0]);
        i32 cmdpid = 0;
        ssize_t nread = read(status_fd, &cmdpid, sizeof(cmdpid));
        (void)nread;
        ReaperRelayRun(init, cmdpid, status_fd, fataldir);
    } else {
        _exit(127);
    }
#else
    // no namespace here: this child is the command, and it reports its own pid; no relay
    // writes a death record, so FATALDIR goes unused
    (void)fataldir;
    i32 self = algo_lib::GetHostPid();
    ssize_t nreport = write(report_fd, &self, sizeof(self));
    (void)nreport;
    (void)close(report_fd);
#endif
}

// Ask the relay of an incarnation, process PID, to send SIG to its command.  Return
// 0, or -1 with errno set.  GROUP sends SIG to every process of the incarnation;
// otherwise to the command alone.  SIGKILL ends the whole namespace whatever GROUP
// says: the relay kills the init and waits, so its reap says the incarnation is gone.
// A SIGSTOP to the group stops the relay too, so a SIGKILL request is preceded by a
// SIGCONT to the relay.  Without a relay, SIG goes to PID or its group.
int algo_lib::ReaperSignal(int pid, int sig, bool group) {
    int ret = 0;
#ifdef __linux__
    union sigval value;
    value.sival_int = sig | (group ? 0x100 : 0);
    if (sig == SIGKILL) {
        (void)kill(pid, SIGCONT);
    }
    ret = sigqueue(pid, SIGRTMIN + 1, value);
#else
    ret = kill(group ? -pid : pid, sig);
#endif
    return ret;
}

// On destruction of an FProc, kill and reap the child for forward progress.
void algo_lib::pid_Cleanup(algo_lib::FProc &proc) {
    algo_lib::ProcKill(proc);
}

// -----------------------------------------------------------------------------

// Return the parent pid of process PID, or 0 when it cannot be read.  Linux reads
// /proc/<pid>/stat, whose fourth field follows the command name in parentheses; another host
// asks ps.
i32 algo_lib::GetParentPid(i32 pid) {
    i32 ret = 0;
#ifdef __linux__
    algo_lib::FFildes fd;
    fd.fd = algo::OpenRead(tempstr() << "/proc/" << pid << "/stat", algo::FileFlags());
    tempstr stat(ValidQ(fd.fd) ? tempstr(algo::FdToString(fd.fd)) : tempstr());
    // the command name may hold ')', so the name ends at the last one
    algo::i32_Range close(algo::ch_FindLast(stat, ')'));
    if (close.end > 0) {
        ret = algo::ParseI32(Pathcomp(Trimmed(ch_RestFrom(stat, close.end)), " LR LL"), 0);
    }
#else
    ret = algo::ParseI32(Trimmed(algo::SysEval(tempstr() << "ps -o ppid= -p " << pid << " 2>/dev/null", algo::FailokQ(true))), 0);
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Return one line per path a running process holds: pid, tab, path.  A process holds its
// current directory and executable, and with OPENFILE its open files too.  Linux reads the
// links under /proc; another host asks lsof, whose -F lines name a pid (p) and its paths (n).
tempstr algo_lib::GetProcPath(bool openfile) {
    tempstr ret;
#ifdef __linux__
    ind_beg(algo::Dir_curs, proc, "/proc/*") if (algo::ParseI32(proc.filename, 0) > 0) {
        tempstr link;
        link << proc.pathname << "/cwd\n" << proc.pathname << "/exe\n";
        if (openfile) {
            ind_beg(algo::Dir_curs, fd, tempstr() << proc.pathname << "/fd/*") {
                link << fd.pathname << "\n";
            }ind_end;
        }
        ind_beg(algo::Line_curs, path, link) {
            tempstr target(path != "" ? algo::ReadProcLink(path) : tempstr());
            if (target != "") {
                ret << proc.filename << "\t" << target << eol;
            }
        }ind_end;
    }ind_end;
#else
    tempstr lsof(algo::SysEval(tempstr() << "lsof -nP -w " << (openfile ? "" : "-d cwd,txt ") << "-Fpn 2>/dev/null", algo::FailokQ(true)));
    tempstr pid;
    ind_beg(algo::Line_curs, line, lsof) {
        if (StartsWithQ(line, "p")) {
            pid = ch_RestFrom(line, 1);
        } else if (StartsWithQ(line, "n")) {
            ret << pid << "\t" << ch_RestFrom(line, 1) << eol;
        }
    }ind_end;
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// True when PATH is DIR or lies inside it; both are absolute.
bool algo_lib::PathInsideQ(strptr path, strptr dir) {
    return path == dir || (StartsWithQ(path, dir) && ch_N(path) > ch_N(dir) && path[ch_N(dir)] == '/');
}

// -----------------------------------------------------------------------------

// Return the pids, separated by commas, of the processes whose path in PROCPATH (lines of
// pid, tab, path, as GetProcPath prints them) lies inside the absolute directory DIR, each
// once, leaving out those in SKIP (pids separated by spaces, with a space at either end).
tempstr algo_lib::GetPathPid(strptr procpath, strptr dir, strptr skip) {
    tempstr ret;
    algo::ListSep sep(",");
    ind_beg(algo::Line_curs, line, procpath) {
        strptr pid(Pathcomp(line, "\tLL"));
        bool inside = PathInsideQ(Pathcomp(line, "\tLR"), dir);
        bool skipped = FindStr(skip, tempstr() << " " << pid << " ") >= 0;
        bool seen = FindStr(tempstr() << "," << ret << ",", tempstr() << "," << pid << ",") >= 0;
        if (inside && !skipped && !seen) {
            ret << sep << pid;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return one line per process working in the directory at DIR, as pid, ppid, age and cmd, or
// "" when none.  A process works there when its current directory or executable lies inside
// DIR.  With SKIP_CALLER, the calling process and every process above it are left out, since
// they asked for the removal.  wt and sandbox call it before they delete a directory.
tempstr algo_lib::GetHolder(strptr dir, bool skip_caller) {
    tempstr ret;
    tempstr abs(algo::DirectoryQ(dir) ? algo::GetFullPath(dir) : tempstr());
    tempstr chain(" ");
    for (i32 pid = getpid(); skip_caller && pid > 1; pid = GetParentPid(pid)) {
        chain << pid << " ";
    }
    tempstr pids(abs != "" ? GetPathPid(GetProcPath(false), abs, chain) : tempstr());
    tempstr ps(pids != "" ? algo::SysEval(tempstr() << "ps -o pid=,ppid=,etime=,args= -p " << pids, algo::FailokQ(true)) : tempstr());
    ind_beg(algo::Line_curs, line, ps) {
        tempstr word;
        algo::ListSep space(" ");
        ind_beg(algo::Word_curs, part, line) {
            word << space << part;
        }ind_end;
        if (word != "") {
            ret << Keyval("pid",Pathcomp(word," LL"))
                << Keyval("ppid",Pathcomp(word," LR LL"))
                << Keyval("age",Pathcomp(word," LR LR LL"))
                << Keyval("cmd",Pathcomp(word," LR LR LR"))
                << eol;
        }
    }ind_end;
    return ret;
}

// Kill each group of _db.watchgroup that is due: every live one once EXITED (the starter is
// gone), else each past its deadline.  Drop a killed group and one with no process left,
// so a pgid the kernel hands out again is never signaled.
static void SweepWatchgroup(bool exited) {
    algo::SchedTime now = algo::CurrSchedTime();
    for (i64 i = algo_lib::watchgroup_N() - 1; i >= 0; i--) {
        algo_lib::Watchgroup &grp = algo_lib::watchgroup_qFind(i);
        bool gone = kill(-grp.pgid, 0) != 0 && errno == ESRCH;
        bool due = exited || (grp.deadline.value > 0 && now.value >= grp.deadline.value);
        if (!gone && due) {
            (void)kill(-grp.pgid, SIGKILL);
        }
        if (gone || due) {
            algo_lib::watchgroup_Remove(i);
        }
    }
}

// Return the milliseconds the watcher may sleep: until the nearest deadline of
// _db.watchgroup, and at most one second, the period of the check for gone groups.
static int GetWatchWaitMsec() {
    algo::SchedTime now = algo::CurrSchedTime();
    double ret = 1000;
    ind_beg(algo_lib::_db_watchgroup_curs, grp, algo_lib::_db) {
        if (grp.deadline.value > 0) {
            double left = grp.deadline.value > now.value ? algo::ToSecs(algo::SchedTime(grp.deadline.value - now.value)) * 1000 : 0;
            ret = left < ret ? left : ret;
        }
    }ind_end;
    return int(ret) + 1;
}

// The watcher: read Watchgroup records from socket FD into _db.watchgroup and kill each
// group at its deadline; at EOF, which comes however the starter ends, a SIGKILL included,
// kill every group left and exit.  It never returns.
static void RunWatcher(int fd) {
    algo_lib::Watchgroup rec;
    u32 nbyte = 0;
    bool exited = false;
    while (!exited) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int rc = poll(&pfd, 1, GetWatchWaitMsec());
        ssize_t got = rc > 0 ? recv(fd, (u8*)&rec + nbyte, sizeof(rec) - nbyte, 0) : -1;
        nbyte += got > 0 ? u32(got) : 0;
        if (nbyte == sizeof(rec)) {
            algo_lib::watchgroup_Alloc() = rec;
            nbyte = 0;
        }
        exited = got == 0 || (rc > 0 && got < 0 && errno != EINTR && errno != EAGAIN);
        SweepWatchgroup(exited);
    }
    _exit(0);
}

// Start the watcher, a fork of the calling process (the starter) in a session of its own,
// so no signal to the starter's group or terminal reaches it, holding only its end of a
// socket pair; keep the other end in _db.watcher_write, close-on-exec, so no child of the
// starter holds it open.  A start that fails leaves the hand-over in WatchGroupMaybe to fail:
// without a socket _db.watcher_write stays invalid, and without a fork the socket has no reader.
static void StartWatcher() {
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0) {
        // Darwin has no SOCK_CLOEXEC; fcntl marks both ends before anything forks.
        (void)fcntl(fds[0], F_SETFD, FD_CLOEXEC);
        (void)fcntl(fds[1], F_SETFD, FD_CLOEXEC);
        if (algo_lib::ForkChild() == 0) {
            (void)setsid();
            // a signal to every process (a CI cancel) leaves the watcher to kill the groups at its
            // end of file; the starter's handlers (atf_x2's EnvTeardownSignal) are not the watcher's
            (void)signal(SIGTERM, SIG_IGN);
            (void)signal(SIGINT, SIG_IGN);
            (void)signal(SIGHUP, SIG_IGN);
            int nul = open("/dev/null", O_RDWR);
            (void)dup2(nul, 0);
            (void)dup2(nul, 1);
            (void)dup2(nul, 2);
            algo_lib::CloseInheritedFd(fds[0]);
#ifdef __linux__
            (void)prctl(PR_SET_NAME, "algo_lib.watch");
#endif
            RunWatcher(fds[0]);
        }
        (void)close(fds[0]);
        algo_lib::_db.watcher_write = algo::Fildes(fds[1]);
    }
}

// Have the watcher kill process group PGID BUDGET seconds from now, or, with a BUDGET of
// 0, only once the calling process is gone, however it ends (_exit and SIGKILL included).
// The group's own processes need no cooperation: a shell's background child, or a server
// a shell forked, ends with its group.  A daemon that leaves the group (setsid) is the
// caller's to end.  Return whether the watcher took the group.  When no watcher did (it failed
// to start or is gone), kill the group now, so no started group runs unwatched, and drop the
// socket, so the next call forks a fresh watcher; the process then exits nonzero, since a caller
// may ignore the result.
bool algo_lib::WatchGroupMaybe(i32 pgid, double budget) {
    if (!ValidQ(algo_lib::_db.watcher_write)) {
        StartWatcher();
    }
    algo_lib::Watchgroup rec;
    rec.pgid = pgid;
    rec.deadline = budget > 0 ? algo::SchedTime(algo::CurrSchedTime().value + algo::ToSchedTime(budget).value) : algo::SchedTime();
    bool ok = send(algo_lib::_db.watcher_write.value, &rec, sizeof(rec), MSG_NOSIGNAL) == ssize_t(sizeof(rec));
    if (!ok) {
        prerr("algo_lib.watch_group" << Keyval("pgid", pgid) << Keyval("errtext", strerror(errno))
              << Keyval("comment", "no watcher took the group, so it is killed now, and the groups the gone watcher held lost their backstop: find what ended the process algo_lib.watch (dmesg for the OOM killer, a kill by name) and rerun"));
        (void)kill(-pgid, SIGKILL);
        algo_lib::Close(algo_lib::_db.watcher_write);
        if (algo_lib::_db.exit_code == 0) {
            algo_lib::_db.exit_code = 1;
        }
    }
    return ok;
}
