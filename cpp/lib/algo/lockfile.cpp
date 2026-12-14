// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2019 NYSE | Intercontinental Exchange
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
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/lockfile.cpp -- Lock file
//

#include "include/algo.h"
#ifdef __linux__
#include <sys/sysmacros.h>
#endif

// -----------------------------------------------------------------------------

// Attempt to lock FD for up to WAIT_TIMEOUT seconds; return codes are those of flock().
static int FlockTimeout(int fd, algo::UnDiff wait_timeout) {
    // always attempt non-blocking lock
    int flags = LOCK_EX | LOCK_NB;
    algo_lib::_db.clock = algo::CurrSchedTime();
    // calculate timeout
    algo::SchedTime time_limit = algo_lib::_db.clock + algo::ToSchedTime(ToSecs(wait_timeout));
    int rc = -1;
    do {
        rc = flock(fd, flags);
        if (rc != 0 && algo_lib::_db.clock < time_limit) {
            // 10 millisecond sleep should be sufficient
            double sleeptime = double_Min(ElapsedSecs(algo_lib::_db.clock,time_limit), 0.01);
            usleep(u32(sleeptime * 1e6));
        }
        algo_lib::_db.clock = algo::CurrSchedTime();
    } while (rc != 0 && algo_lib::_db.clock < time_limit);
    return rc;
}

// -----------------------------------------------------------------------------

// True when the open file FD is the file the path NAME names now: one device and inode.
static bool SameInodeQ(int fd, strptr name) {
    struct stat fdstat;
    struct stat namestat;
    return fstat(fd, &fdstat) == 0 && stat(Zeroterm(tempstr(name)), &namestat) == 0
        && fdstat.st_dev == namestat.st_dev && fdstat.st_ino == namestat.st_ino;
}

// Return true when an account other than the caller may create entries in the directory
// that holds lock path FNAME: another owner, or write permission for others (a shared slot directory under /tmp).
// A directory that stat cannot read counts as shared.
static bool SharedDirQ(strptr fname) {
    strptr dir = algo::GetDirName(fname);
    struct stat st;
    bool ok = stat(Zeroterm(tempstr(dir == "" ? strptr(".") : dir)), &st) == 0;
    return !ok || st.st_uid != geteuid() || (st.st_mode & S_IWOTH) != 0;
}

// Append to ERR why the lock file locked as FD, which the path FNAME still reaches, may not
// be written: a file of another type, or, in a directory that another account writes
// (SharedDirQ), a file with a second hard link, which that account may have planted over a
// file of the caller.
// O_NOFOLLOW already refused a symlink at the last path component.  A hard link in the
// caller's own directory is accepted, since a wt cow farm hard-links build/*/abt.lock.
// A lock file in a shared directory stays shared, so a regular file of another owner
// is accepted; its content is only a pid.
static void CheckLockFd(int fd, strptr fname, cstring &err) {
    struct stat st;
    if (fstat(fd, &st) != 0) {
        err << "algo_lib.flock_stat"
            <<Keyval("filename",fname)
            <<Keyval("comment",strerror(errno));
    } else if (!S_ISREG(st.st_mode)) {
        err << "algo_lib.flock_notfile"
            <<Keyval("filename",fname)
            <<Keyval("comment","the lock path names something other than a regular file");
    } else if (st.st_nlink != 1 && SharedDirQ(fname)) {
        err << "algo_lib.flock_hardlink"
            <<Keyval("filename",fname)
            <<Keyval("nlink",u64(st.st_nlink))
            <<Keyval("comment","a lock file in a directory that another account writes has another hard link");
    }
}

// -----------------------------------------------------------------------------

// Write the pid to file NAME and lock it with flock(), updating LOCKFILE.  Return
// TRUE on success.  FAIL_OK false makes an error throw with the description in the
// text (the function then always returns true); otherwise
// algo_lib::_db.errtext (DetachBadTags()) holds it.  A nonzero WAIT_TIMEOUT blocks up
// to that many seconds before failing.  The lock holds only on the file NAME names when the
// call returns, so a holder that unlinks NAME at its cleanup (FLockfile.keep false) never
// leaves a waiter on a file nobody else can reach.
// The lock opens no symlink or special file, and in a directory that another account
// writes no hard-linked file, so such a lock path reaches only a file of its own.
bool algo_lib::LockFileInit(algo_lib::FLockfile &lockfile, strptr name, algo::FailokQ fail_ok DFLTVAL(algo::FailokQ(false)), algo::UnDiff wait_timeout DFLTVAL(algo::UnDiff())) {
    cstring &err = algo_lib::ResetErrtext();
    bool was_open = ValidQ(lockfile.fildes.fd);
    if (was_open) {
        err << "algo_lib.flock_reentrant"
            <<Keyval("filename",lockfile.filename)
            <<Keyval("comment","lock already taken");
    }
    if (err == "") {
        lockfile.filename = name;
        // A holder unlinks the file at its cleanup, so a waiter that opened the file before the
        // unlink would lock an inode the name no longer reaches, beside a newcomer that locks a
        // new file of that name.  A lock counts only while NAME still names the locked inode;
        // a stale one reopens NAME and waits again, within what is left of WAIT_TIMEOUT.
        algo::UnTime deadline = algo::CurrUnTime() + wait_timeout;
        bool locked = false;
        for (int ntry = 0; err == "" && !locked; ntry++) {
            int old_mask = umask(0);
            //mode 666 so that different users can try to lock the resource
            int os_flags = O_RDWR | O_CREAT | O_NOFOLLOW | O_NOCTTY;
#ifndef WIN32
            // win32 doesn't seem to support O_CLOEXEC
            os_flags |= O_CLOEXEC;
#endif
            lockfile.fildes.fd.value = open(Zeroterm(lockfile.filename), os_flags, 0666);
            umask(old_mask);
            algo::UnDiff left = deadline - algo::CurrUnTime();
            if (lockfile.fildes.fd.value == -1) {
                err << "algo_lib.flock_open"
                    <<Keyval("filename",lockfile.filename)
                    <<Keyval("comment",strerror(errno));
            } else if (FlockTimeout(lockfile.fildes.fd.value, left.value > 0 ? left : algo::UnDiff()) != 0) {
                err << "algo_lib.flock"
                    <<Keyval("filename",lockfile.filename)
                    <<Keyval("comment",strerror(errno));
            } else if (SameInodeQ(lockfile.fildes.fd.value, lockfile.filename)) {
                // judge the inode the lock holds and the pid write reaches
                CheckLockFd(lockfile.fildes.fd.value, lockfile.filename, err);
                locked = err == "";
            } else {
                close(lockfile.fildes.fd.value);
                lockfile.fildes.fd = algo::Fildes();
                if (ntry >= 1000) {
                    err << "algo_lib.flock_stale"
                        <<Keyval("filename",lockfile.filename)
                        <<Keyval("ntry",ntry+1)
                        <<Keyval("comment","each lock taken was on a file another holder had unlinked");
                }
            }
        }
    }
    if (err == "") {
        // set the mode in case the file existed with a bad mode; only the owner may
        struct stat st;
        if (fstat(lockfile.fildes.fd.value, &st) == 0 && st.st_uid == geteuid()) {
            (void)fchmod(lockfile.fildes.fd.value, 0666);
        }
        // write file -- only after successful lock
        WritePid(lockfile);
    }
    if (err != "") {
        // close a file this call opened on error; leave an already open file alone
        // (an error there is reentrancy)
        if (!was_open && ValidQ(lockfile.fildes.fd)) {
            close(lockfile.fildes.fd.value);
            lockfile.fildes.fd = algo::Fildes();
        }
        vrfy(fail_ok, err);
    }
    return err == "";
}

// -----------------------------------------------------------------------------

// Write the pid of the calling process, the one that took the lock on LOCKFILE, to
// LOCKFILE.  On error set the error text and return false.
// NOTE: the pid in the file stays the lock taker's: GetLockHolderPid trusts the file only
// where it agrees with the taker that /proc/locks records, so a forked child that
// rewrote it would make a stop signal nothing.
bool algo_lib::WritePid(algo_lib::FLockfile &lockfile) {
    cstring &err = algo_lib::ResetErrtext();
    TruncateFile(lockfile.fildes.fd, 0);
    algo::SeekFile(lockfile.fildes.fd, 0);
    tempstr str;
    str << algo_lib::GetHostPid();
    // write pid to file
    if (!WriteFile(lockfile.fildes.fd, (u8*)str.ch_elems, str.ch_n)) {
        err << "algo_lib.write_lockfile"
            <<Keyval("filename",lockfile.filename)
            <<Keyval("comment",strerror(errno));
    }
    return err == "";
}

// -----------------------------------------------------------------------------

// Return the pid stored in lock file FNAME, or 0 on failure.
pid_t algo_lib::LockFileRead(strptr fname) {
    return algo::ParseU32(FileToString(fname, algo::FileFlags()), 0);
}

// -----------------------------------------------------------------------------

// Return true when some process holds the flock that LockFileInit takes on the
// file NAME.  The test takes a shared lock without waiting and drops it at once,
// so it disturbs no holder.  A missing file is held by nobody.
bool algo_lib::LockHeldQ(strptr name) {
    bool ret = false;
    int fd = open(Zeroterm(tempstr() << name), O_RDONLY | O_CLOEXEC);
    if (fd != -1) {
        ret = flock(fd, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK;
        close(fd);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Append to PIDS the pid of each process that holds an flock on file NAME, in
// the order of /proc/locks, which lists a lock by its file's device and inode
// under the pid of the process that took it; a forked child sharing the lock
// adds no pid, and a waiter holds nothing.  Off Linux, or when NAME is
// missing, PIDS gets nothing.
void algo_lib::ListFlockPid(strptr name, algo::U32Ary &pids) {
#ifdef __linux__
    struct stat st;
    if (stat(Zeroterm(tempstr() << name), &st) == 0) {
        char key[64];
        snprintf(key, sizeof(key), "%02x:%02x:%lu", major(st.st_dev), minor(st.st_dev), (unsigned long)st.st_ino);
        ind_beg(algo::FileLine_curs, line, "/proc/locks") {
            // a lock's line is `<n>: FLOCK  ADVISORY  WRITE <pid> <maj>:<min>:<ino> <start> <end>`;
            // a waiter's line has `->` after the number and holds nothing
            algo::StringIter iter(line);
            algo::GetWordCharf(iter);
            strptr kind = algo::GetWordCharf(iter);
            algo::GetWordCharf(iter);
            algo::GetWordCharf(iter);
            strptr pid = algo::GetWordCharf(iter);
            strptr inode = algo::GetWordCharf(iter);
            u32 value = u32(algo::ParseI32(pid, 0));
            if (kind == "FLOCK" && inode == strptr(key) && value > 0) {
                ary_Alloc(pids) = value;
            }
        }ind_end;
    }
#else
    (void)name;
    (void)pids;
#endif
}

// Return the pid of the live process that holds the flock on the file NAME, as
// the procfs mounted at /proc numbers it, or 0 when nobody holds the lock or the
// holder cannot be named for certain.  A pid this returns is safe to signal.
//
// Both records that name a holder speak in the pid namespace of a procfs mount,
// and each can be wrong alone.  The file holds the pid that LockFileInit wrote,
// which is GetHostPid: the writer's pid as the procfs at its /proc numbered it.
// Say two containers share a directory, each with its own /proc, and the first
// one's supervisor holds a lock file there with pid 41 in it: pid 41 in the
// second container is an unrelated process.  The kernel's /proc/locks lists each
// flock under the pid of the process that took it, translated into the pid
// namespace of the procfs mount being read.  When that namespace is the host's
// initial one, which it is for any process that mounts the host's /proc, the
// table keeps the taker's pid after the taker exited and the pid went to another
// process.  In a child namespace's own procfs, a taker the namespace cannot see,
// or one that has exited, has no line.  A process that forks after it locks a
// file leaves the lock with its child and its own pid in the table, so the table
// can name a dead or reused pid.
//
// So on Linux the holder is named only when both records agree: the pid of the
// /proc/locks line whose device and inode are NAME's equals the pid in the file,
// and that pid runs.  The process then took the lock itself and recorded itself,
// in the same procfs's numbering.  Off Linux there are no pid namespaces, and the
// holder is the pid in the file while the lock is held.
i32 algo_lib::GetLockHolderPid(strptr name) {
    i32 ret = 0;
    i32 file_pid = i32(algo_lib::LockFileRead(name));
#ifdef __linux__
    i32 table_pid = 0;
    algo::U32Ary pids;
    algo_lib::ListFlockPid(name, pids);
    if (ary_N(pids) > 0) {
        table_pid = i32(ary_qLast(pids));
    }
    bool agree = table_pid > 0 && table_pid == file_pid;
    if (agree && !algo_lib::HostPidGoneQ(table_pid)) {
        ret = table_pid;
    }
#else
    if (file_pid > 0 && algo_lib::LockHeldQ(name)) {
        ret = file_pid;
    }
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Return true when the process PID is proven to be one particular process: its
// program's file is named EXE, its arguments carry the flag FLAG with the value
// VALUE, and the directory it runs on is DIR.  The directory it runs on is the
// value of its flag DIRFLAG, resolved against its working directory, or the
// working directory itself when it has no such flag.  A flag counts in either
// form ReadArgv takes, `-flag:value` or `-flag value`.  Return false when any of
// these cannot be read, as for a process in another pid or mount namespace, or
// off Linux.
//
// A pid read from a file names a process only while that process lives, and the
// kernel hands the number to whatever starts next.  A name alone does not prove
// it either, since a host runs many programs of one name.  The arguments and the
// directory do: a server that runs with -name:alpha on this directory is this
// directory's alpha, and the same server run as another name, or another program
// that got the pid, fails the check.
bool algo_lib::ProcRunsQ(i32 pid, strptr exe, strptr flag, strptr value, strptr dirflag, strptr dir) {
    bool ret = false;
#ifdef __linux__
    tempstr procdir;
    procdir << "/proc/" << pid;
    tempstr exe_path(algo::ReadProcLink(tempstr() << procdir << "/exe"));
    tempstr cwd(algo::ReadProcLink(tempstr() << procdir << "/cwd"));
    algo_lib::FFildes fd;
    fd.fd = algo::OpenRead(tempstr() << procdir << "/cmdline", algo::FileFlags());
    tempstr argv;
    if (pid > 0 && ValidQ(fd.fd)) {
        argv << algo::FdToString(fd.fd);
    }
    bool has_value = false;
    tempstr dir_value;
    tempstr prev;
    tempstr flag_colon(tempstr() << flag << ":");
    tempstr dirflag_colon(tempstr() << dirflag << ":");
    ind_beg(algo::Sep_curs, word, argv, '\0') {
        has_value = has_value || word == strptr(tempstr() << flag_colon << value) || (prev == flag && word == value);
        if (ch_N(dirflag) > 0 && algo::StartsWithQ(word, dirflag_colon)) {
            dir_value = algo::ch_RestFrom(word, ch_N(dirflag_colon));
        } else if (ch_N(dirflag) > 0 && prev == dirflag) {
            dir_value = word;
        }
        prev = word;
    }ind_end;
    tempstr target;
    if (ch_N(dir_value) == 0) {
        target << cwd;
    } else if (dir_value.ch_elems[0] == '/') {
        target << dir_value;
    } else {
        target << algo::DirFileJoin(cwd, dir_value);
    }
    bool same_dir = ch_N(cwd) > 0 && algo::GetFullPath(target) == algo::GetFullPath(dir);
    ret = ch_N(exe_path) > 0 && algo::Pathcomp(exe_path, "/RR") == exe && has_value && same_dir;
#else
    (void)pid;
    (void)exe;
    (void)flag;
    (void)value;
    (void)dirflag;
    (void)dir;
#endif
    return ret;
}
