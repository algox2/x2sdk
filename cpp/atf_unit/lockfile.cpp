// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2018-2019 NYSE | Intercontinental Exchange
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
// Source: cpp/atf_unit/lockfile.cpp
//

#include "include/atf_unit.h"

// --------------------------------------------------------------------------------

static void CheckPid() {
    const char *fname = "temp/lock1";
    tempstr contents = algo::FileToString(fname,algo::FileFlags());
    tempstr shouldbe = tempstr()<<getpid();
    vrfyeq_(contents, shouldbe);
}

// -----------------------------------------------------------------------------

static void CheckFdLeak() {
    int fd = open("/dev/null",O_RDWR);
    vrfy_(fd<50);// check that FDs didn't leak
    if (fd >= 0) {
        close(fd);
    }
}

// -----------------------------------------------------------------------------

static void Lock1() {
    const char *fname = "temp/lock1";
    algo_lib::FLockfile lockfile1;
    algo_lib::FLockfile lockfile2;

    bool ok1 = LockFileInit(lockfile1, fname, FailokQ(true));
    vrfyeq_(ok1, true);
    CheckPid();

    bool ok2 = LockFileInit(lockfile2, fname, FailokQ(true));
    vrfyeq_(ok2, false);

    algo::Refurbish(lockfile1);// give it up
    vrfyeq_(algo::FileQ(fname), false);

    ok2 = LockFileInit(lockfile1, fname, FailokQ(true));
    vrfyeq_(ok2, true);
    CheckPid();
}

// -----------------------------------------------------------------------------

// Check that exception is thrown
static void Lock2() {
    const char *fname = "temp/lock1";
    algo_lib::FLockfile lockfile1;
    algo_lib::FLockfile lockfile2;

    bool ok1 = LockFileInit(lockfile1, fname, FailokQ(false));
    bool ok2 = false;
    bool thrown=false;
    try {
        ok2 = LockFileInit(lockfile2, fname, FailokQ(false));
    } catch(...) {
    }
    vrfyeq_(ok1, true);
    CheckPid();
    vrfyeq_(ok2, false);
    vrfyeq_(thrown, false);
}

// -----------------------------------------------------------------------------

// Repeated locking with exception thrown
static void Lock3() {
    const char *fname = "temp/lock1";
    algo_lib::FLockfile lockfile1;
    int ntry=0;
    int nsuccess=0;
    for (int i=0; i<100; i++) {
        try {
            ntry++;
            nsuccess += LockFileInit(lockfile1, fname, FailokQ(false));
        } catch(...) {
        }
    }
    CheckFdLeak();
    vrfy_(ntry==100);
    vrfy_(nsuccess==1);
}

// -----------------------------------------------------------------------------

// Repeated locking with bad path
static void Lock4() {
    const char *fname = "/non/existent/path";
    algo_lib::FLockfile lockfile1;
    int ntry=0;
    int nsuccess=0;
    for (int i=0; i<100; i++) {
        try {
            ntry++;
            nsuccess += LockFileInit(lockfile1, fname, FailokQ(true));
        } catch(...) {
        }
    }
    CheckFdLeak();
    vrfy_(ntry==100);
    vrfy_(nsuccess==0);
}

// -----------------------------------------------------------------------------

static void Lock5() {// version with timeout
    const char *fname = "temp/lock1";
    algo_lib::FLockfile lockfile1;
    algo_lib::FLockfile lockfile2;

    bool ok1 = LockFileInit(lockfile1, fname, FailokQ(true));
    vrfyeq_(ok1, true);
    CheckPid();

    algo::SchedTime start = algo::CurrSchedTime();
    bool ok1_2 = LockFileInit(lockfile2, fname, FailokQ(true), algo::UnDiffSecs(1));
    vrfyeq_(ok1_2, false); // must timeout
    algo::SchedTime end = algo::CurrSchedTime();
    vrfy_(algo::ElapsedSecs(start,end) >= 0.9); /* at least 90% of time elapsed */
}

// -----------------------------------------------------------------------------

static void Lock6() {// lock twice
    const char *fname = "temp/lock1";
    algo_lib::FLockfile lockfile1;

    bool ok1 = LockFileInit(lockfile1, fname, FailokQ(true));
    vrfyeq_(ok1, true);
    CheckPid();

    // same file
    bool ok2 = LockFileInit(lockfile1, fname, FailokQ(true));
    vrfyeq_(ok2, false);
}

// -----------------------------------------------------------------------------

// Lock path FNAME, which the caller planted over file TARGET, and check that the lock is
// refused and TARGET keeps its content and mode.
static void CheckPlantRefused(strptr fname, strptr target) {
    algo::StringToFile("keep", target);
    (void)chmod(Zeroterm(tempstr(target)), 0600);
    algo_lib::FLockfile lockfile;
    bool ok = LockFileInit(lockfile, fname, FailokQ(true));
    struct stat st;
    vrfy_(stat(Zeroterm(tempstr(target)), &st) == 0);
    vrfyeq_(ok, false);
    vrfyeq_(algo::FileToString(target, algo::FileFlags()), tempstr("keep"));
    vrfyeq_(int(st.st_mode & 0777), 0600);
}

// Plant a symlink, a hard link and a FIFO at a lock path, and check that the lock refuses each.
// 1. Link temp/lock_sym to temp/lock_target; check that the lock is refused and the target kept.
// 2. Make temp/lock_shared mode 1777 and hard-link temp/lock_shared/hard to temp/lock_target;
//    check the same.
// 3. Hard-link temp/lock_own to temp/lock_target in the caller's own temp/; check that the
//    lock is taken, as a wt cow farm's hard-linked abt.lock is.
// 4. Make temp/lock_fifo a FIFO; check that the lock is refused.
static void LockPlant() {
    (void)unlink("temp/lock_sym");
    (void)unlink("temp/lock_shared/hard");
    (void)unlink("temp/lock_own");
    (void)unlink("temp/lock_fifo");
    algo::StringToFile("keep", "temp/lock_target");
    vrfy_(symlink("lock_target", "temp/lock_sym") == 0);
    CheckPlantRefused("temp/lock_sym", "temp/lock_target");
    algo::CreateDirRecurse("temp/lock_shared", true, 0777);
    vrfy_(chmod("temp/lock_shared", 01777) == 0);
    vrfy_(link("temp/lock_target", "temp/lock_shared/hard") == 0);
    CheckPlantRefused("temp/lock_shared/hard", "temp/lock_target");
    vrfy_(link("temp/lock_target", "temp/lock_own") == 0);
    {
        algo_lib::FLockfile own;
        vrfyeq_(LockFileInit(own, "temp/lock_own", FailokQ(true)), true);
    }
    vrfy_(mkfifo("temp/lock_fifo", 0600) == 0);
    algo_lib::FLockfile lockfile;
    vrfyeq_(LockFileInit(lockfile, "temp/lock_fifo", FailokQ(true)), false);
    (void)unlink("temp/lock_sym");
    (void)unlink("temp/lock_shared/hard");
    (void)rmdir("temp/lock_shared");
    (void)unlink("temp/lock_own");
    (void)unlink("temp/lock_fifo");
    (void)unlink("temp/lock_target");
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Lockfile() {
    Lock1();
    Lock2();
    Lock3();
    Lock4();
    Lock5();
    Lock6();
    LockPlant();
}

// -----------------------------------------------------------------------------

// True when process PID holds an open descriptor on the file the path NAME names now.
static bool ChildOpenQ(pid_t pid, strptr name) {
    struct stat want;
    bool ret = false;
    if (stat(Zeroterm(tempstr(name)), &want) == 0) {
        ind_beg(algo::Dir_curs, entry, tempstr()<<"/proc/"<<pid<<"/fd/*") {
            struct stat have;
            if (stat(Zeroterm(entry.pathname), &have) == 0 && have.st_dev == want.st_dev && have.st_ino == want.st_ino) {
                ret = true;
            }
        }ind_end;
    }
    return ret;
}

// Take a lock, let a child wait on the file, release the lock, which unlinks the file, and
// lock the name again as a newcomer.  Check that exactly one of the two waiters holds it:
// 1. Lock temp/lock_unlink as the holder.
// 2. Fork a waiter that closes the descriptor it inherits from the holder and reports that on
//    a pipe, then waits up to 10 seconds for the lock and holds it for 2 seconds.  Read the
//    report, and check that the waiter has the holder's file open before the holder lets go.
// 3. Release the holder's lock, which unlinks the file.  Wait until the waiter reports its
//    lock on the pipe.
// 4. Lock the name without waiting, as a newcomer, and check that the lock is refused,
//    since the waiter holds the file the name names.
// 5. Reap the waiter, check that it exited 0, and check that the newcomer now takes the lock.
void atf_unit::unittest_algo_lib_LockfileUnlink() {
    const char *fname = "temp/lock_unlink";
    (void)unlink(fname);
    algo_lib::FLockfile holder;
    vrfy_(LockFileInit(holder, fname, FailokQ(true)));
    int fds[2];
    vrfy_(pipe(fds) == 0);
    pid_t pid = fork();
    if (pid == 0) {
        close(fds[0]);
        // the holder's descriptor would read as the waiter's open; the holder's own keeps the lock
        close(holder.fildes.fd.value);
        char closed = 'C';
        (void)!write(fds[1], &closed, 1);
        algo_lib::FLockfile waiter;
        bool ok = LockFileInit(waiter, fname, FailokQ(true), algo::UnDiffSecs(10));
        char c = ok ? 'Y' : 'N';
        (void)!write(fds[1], &c, 1);
        usleep(2000000);
        _exit(ok ? 0 : 1);
    }
    close(fds[1]);
    vrfy_(pid > 0);
    char closed = 0;
    vrfyeq_(read(fds[0], &closed, 1), 1);
    vrfyeq_(closed, 'C');
    algo::SchedTime limit = algo::CurrSchedTime() + algo::ToSchedTime(10);
    while (!ChildOpenQ(pid, fname) && algo::CurrSchedTime() < limit) {
        usleep(1000);
    }
    vrfy_(ChildOpenQ(pid, fname));
    // let the waiter reach its flock loop before the holder lets go
    usleep(50000);
    algo_lib::FLockfile_Uninit(holder);
    char c = 0;
    vrfyeq_(read(fds[0], &c, 1), 1);
    vrfyeq_(c, 'Y');
    close(fds[0]);
    algo_lib::FLockfile newcomer;
    vrfyeq_(LockFileInit(newcomer, fname, FailokQ(true)), false);
    int status = 0;
    vrfyeq_(waitpid(pid, &status, 0), pid);
    vrfy_(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    vrfyeq_(LockFileInit(newcomer, fname, FailokQ(true)), true);
}
