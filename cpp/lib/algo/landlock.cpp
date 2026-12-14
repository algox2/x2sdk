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
// Source: cpp/lib/algo/landlock.cpp -- Landlock: confine a process's file access
//
// A process confines itself and its descendants in three calls: LandlockCreate
// makes a ruleset that handles every file right this kernel knows,
// LandlockAllowMaybe grants rights beneath each path, and LandlockRestrictMaybe
// applies the ruleset.  A right the ruleset handles and no rule grants is
// refused.  From Landlock version 6 the ruleset also scopes signals and abstract
// unix sockets to the confined processes.  On a kernel or platform without
// Landlock, LandlockCreate returns -1, and the caller refuses to go on
// unconfined.  SeccompMarkMaybe marks a confined process as one whose peers
// refuse it a secret (credd).

#include "include/algo.h"
#ifdef __linux__
#include <sys/syscall.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <linux/landlock.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <fcntl.h>
#include <unistd.h>
#endif

// -----------------------------------------------------------------------------

// Return a Landlock ruleset that handles every file right this kernel's
// Landlock knows, and set ALL to those rights; with NET it also handles TCP
// bind and connect, which no rule grants, so the confined processes bind and
// connect no TCP port.  The attribute is three u64 words: a kernel before
// version 4 is passed the first only, one before version 6 the first two.
// Return -1, with errno set, when the kernel or its seccomp profile offers no
// Landlock, or NET asks for TCP rights a kernel before version 4 lacks
// (EOPNOTSUPP).
int algo::LandlockCreate(u64 &all, bool net) {
    int ret = -1;
    all = 0;
#ifdef __linux__
    long abi = syscall(SYS_landlock_create_ruleset, NULL, 0, LANDLOCK_CREATE_RULESET_VERSION);
    if (abi >= 1 && net && abi < 4) {
        errno = EOPNOTSUPP;
    } else if (abi >= 1) {
        int nright = abi >= 5 ? 16 : abi >= 3 ? 15 : abi >= 2 ? 14 : 13;
        all = (1ULL << nright) - 1;
        u64 tcp = net ? u64(LANDLOCK_ACCESS_NET_BIND_TCP | LANDLOCK_ACCESS_NET_CONNECT_TCP) : 0;
        u64 attr[3] = {all, tcp, abi >= 6 ? u64(1 | 2) : 0};// scope: abstract unix sockets and signals
        size_t attrsize = abi >= 6 ? sizeof(attr) : abi >= 4 ? 2 * sizeof(attr[0]) : sizeof(attr[0]);
        ret = int(syscall(SYS_landlock_create_ruleset, attr, attrsize, 0));
    }
#else
    (void)net;
    errno = ENOSYS;
#endif
    return ret;
}

// Return the rights of ACCESS that Landlock grants on a file, as opposed to a
// directory: execute, write, read, truncate and device ioctl (Landlock 5).
u64 algo::LandlockFileAccess(u64 access) {
    u64 file = 0;
#ifdef __linux__
    file = LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_READ_FILE
        | LANDLOCK_ACCESS_FS_TRUNCATE | (1ULL << 15);// ioctl_dev, which older headers do not name
#endif
    return access & file;
}

// Add to the Landlock ruleset RULESET a rule granting ACCESS beneath PATH, and
// return true; skip an empty or missing PATH.  A PATH that is no directory takes
// only the file rights of ACCESS (LandlockFileAccess).  Return false, with errno set, when the
// kernel refuses the rule.
bool algo::LandlockAllowMaybe(int ruleset, algo::strptr path, u64 access) {
    bool ret = true;
#ifdef __linux__
    int fd = ch_N(path) ? open(Zeroterm(tempstr(path)), O_PATH | O_CLOEXEC) : -1;
    if (fd >= 0) {
        struct stat st;
        bool dir = fstat(fd, &st) == 0 && S_ISDIR(st.st_mode);
        struct landlock_path_beneath_attr rule;
        rule.allowed_access = dir ? access : algo::LandlockFileAccess(access);
        rule.parent_fd = fd;
        ret = syscall(SYS_landlock_add_rule, ruleset, LANDLOCK_RULE_PATH_BENEATH, &rule, 0) == 0;
        int err = errno;
        (void)close(fd);
        errno = err;
    }
#else
    (void)ruleset;
    (void)path;
    (void)access;
#endif
    return ret;
}

// Confine this process and every process it starts later to the Landlock
// ruleset RULESET, close RULESET, and return true.  Return false, with errno
// set, when the kernel refuses.  The process must hold no_new_privs or
// CAP_SYS_ADMIN; this function sets no_new_privs.
bool algo::LandlockRestrictMaybe(int ruleset) {
    bool ret = false;
#ifdef __linux__
    ret = prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0
        && syscall(SYS_landlock_restrict_self, ruleset, 0) == 0;
    int err = errno;
    (void)close(ruleset);
    errno = err;
#else
    (void)ruleset;
    errno = ENOSYS;
#endif
    return ret;
}

// Add to this process and every process it starts later one seccomp filter
// that allows every system call, and return true.  The filter limits nothing:
// it is a mark no process can remove, which /proc/<pid>/status counts as
// Seccomp_filters, and credd refuses a peer that holds more filters than the
// daemon and no_new_privs (a sandbox an unprivileged process made).  The process
// must hold no_new_privs (LandlockRestrictMaybe sets it).  Return false, with
// errno set, when the kernel refuses.
bool algo::SeccompMarkMaybe() {
    bool ret = false;
#ifdef __linux__
    struct sock_filter allow = BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    struct sock_fprog prog;
    prog.len = 1;
    prog.filter = &allow;
    ret = prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog, 0, 0) == 0;
#else
    errno = ENOSYS;
#endif
    return ret;
}
