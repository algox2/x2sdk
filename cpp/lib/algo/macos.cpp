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
// Source: cpp/lib/algo/macos.cpp -- macOS adaptation layer
//
// The macOS adaptation layer: Darwin implementations of calls that Linux supplies.
// A function macOS lacks gets its Darwin body here.  One `#if defined(__MACH__)` spans the file, so it compiles to nothing elsewhere
// and a single dev.targsrc row can carry a platform-only source.  A conditional that
// picks between two bodies of one function, or one in a header, stays where it is.

#include "include/algo.h"

#if defined(__MACH__)

#include <sys/sysctl.h>
#include <mach/mach.h>

// Create a pipe whose two ends already carry FLAGS, as Linux's pipe2 does.  `pipe`
// then `fcntl` leaves a window where a forking thread hands the child the write end,
// which holds the reader open so a read never sees eof.  Darwin has no atomic form,
// so the window shrinks to the two fcntl calls below.
// FD receives the read end, then the write end.  FLAGS takes O_CLOEXEC and
// O_NONBLOCK on both ends; any other bit fails with EINVAL, because a dropped flag
// reopens the window.  Return 0, or -1 with errno set and no descriptor left open.
int pipe2(int fd[2], int flags) {
    int ret = -1;
    int fdflags = (flags & O_CLOEXEC) != 0 ? FD_CLOEXEC : 0;
    int stflags = flags & O_NONBLOCK;
    if ((flags & ~(O_CLOEXEC | O_NONBLOCK)) != 0) {
        errno = EINVAL;
    } else if (pipe(fd) == 0) {
        ret = 0;
        for (int i = 0; i < 2 && ret == 0; i++) {
            if (fcntl(fd[i], F_SETFD, fdflags) == -1) {
                ret = -1;
            } else if (stflags != 0 && fcntl(fd[i], F_SETFL, stflags) == -1) {
                ret = -1;
            }
        }
        if (ret == -1) {
            int err = errno;
            (void)close(fd[0]);
            (void)close(fd[1]);
            errno = err;
        }
    }
    return ret;
}


// Allocate backing store for FD up to END bytes from the start, without changing the
// file length.  F_PREALLOCATE in F_PEOFPOSMODE counts from the physical end, so the
// call asks for the gap between END and the space held.  It tries contiguous space,
// then any space.  Return 0 or the error number.
// Both requests carry F_ALLOCATEALL: without it a contiguous request would take a
// 32 MB free run for a 64 MB ask, succeed, and skip the fallback.
static int PreallocateTo(int fd, off_t end) {
    int ret = 0;
    struct stat st;
    if (fstat(fd, &st) == -1) {
        ret = errno;
    } else if (end > off_t(st.st_blocks) * 512) {
        fstore_t store;
        store.fst_flags = F_ALLOCATECONTIG | F_ALLOCATEALL;
        store.fst_posmode = F_PEOFPOSMODE;
        store.fst_offset = 0;
        store.fst_length = end - off_t(st.st_blocks) * 512;
        store.fst_bytesalloc = 0;
        if (fcntl(fd, F_PREALLOCATE, &store) == -1) {
            store.fst_flags = F_ALLOCATEALL;
            if (fcntl(fd, F_PREALLOCATE, &store) == -1) {
                ret = errno;
            }
        }
    }
    return ret;
}

// Take LEN bytes of backing store for FD from OFFSET, as Linux's posix_fallocate
// does: extend the file to at least OFFSET+LEN and allocate the space.  Return 0 or
// the error number, not through errno.  A longer file keeps its length.
// A POSIX shared memory object has no filesystem under it, so F_PREALLOCATE refuses
// it with EBADF and Darwin sets its length once, at ftruncate.  An object already
// OFFSET+LEN long has its space, and the call succeeds.
int posix_fallocate(int fd, off_t offset, off_t len) {
    int ret = PreallocateTo(fd, offset + len);
    struct stat st;
    bool sized = ret == EBADF && fstat(fd, &st) == 0 && st.st_size >= offset + len;
    if (sized) {
        ret = 0;
    } else if (ret == 0 && fstat(fd, &st) == -1) {
        ret = errno;
    } else if (ret == 0 && st.st_size < offset + len && ftruncate(fd, offset + len) == -1) {
        ret = errno;
    }
    return ret;
}

// Allocate LEN bytes of backing store for FD from OFFSET, as Linux's fallocate does.
// MODE 0 also extends the file to OFFSET+LEN; FALLOC_FL_KEEP_SIZE keeps its length.
// Any other MODE bit fails with EOPNOTSUPP.  Return 0, or -1 with errno set.
int fallocate(int fd, int mode, off_t offset, off_t len) {
    int err = 0;
    if ((mode & ~FALLOC_FL_KEEP_SIZE) != 0) {
        err = EOPNOTSUPP;
    } else if ((mode & FALLOC_FL_KEEP_SIZE) != 0) {
        err = PreallocateTo(fd, offset + len);
    } else {
        err = posix_fallocate(fd, offset, len);
    }
    if (err != 0) {
        errno = err;
    }
    return err == 0 ? 0 : -1;
}

// Write FD's data to the device and wait for it, as Linux's fdatasync does.  Darwin's
// fsync returns before the drive's cache writes, so F_FULLFSYNC waits for the drive.
// A descriptor F_FULLFSYNC rejects gets fsync, whose errno is the answer (a pipe
// gets EINVAL as on Linux).  Any other error is the device's, such as EIO, and
// reaches the caller as is.  Return 0, or -1 with errno set.
int fdatasync(int fd) {
    int ret = fcntl(fd, F_FULLFSYNC);
    if (ret == -1 && (errno == EBADF || errno == EINVAL || errno == ENOTSUP || errno == ENOTTY)) {
        ret = fsync(fd);
    }
    return ret;
}

// Start writeback of NBYTES of FD from OFFSET without waiting, as Linux does.  Every
// Darwin flush blocks until the data is on the device, and the later sync barrier
// writes the same data, so the call does nothing and returns 0 whatever FLAGS asks.
int sync_file_range(int fd, off64_t offset, off64_t nbytes, unsigned int flags) {
    (void)fd;
    (void)offset;
    (void)nbytes;
    (void)flags;
    return 0;
}

// Advise the kernel how FD will be read, as Linux's posix_fadvise does.  Darwin can
// drop no range from its cache, so every ADVICE is accepted and ignored.  Return 0.
int posix_fadvise(int fd, off_t offset, off_t len, int advice) {
    (void)fd;
    (void)offset;
    (void)len;
    (void)advice;
    return 0;
}

// Fill INFO with the host's memory, as Linux's sysinfo does for the fields Darwin
// declares: physical memory from sysctl hw.memsize and free pages from the Mach VM
// statistics, in bytes (mem_unit is 1).  Return 0, or -1 with errno set.
int sysinfo(struct sysinfo *info) {
    int ret = -1;
    u64 memsize = 0;
    size_t len = sizeof(memsize);
    vm_size_t pagesize = 0;
    vm_statistics64_data_t vm;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (sysctlbyname("hw.memsize", &memsize, &len, NULL, 0) != 0) {
        // sysctlbyname set errno
    } else if (host_page_size(mach_host_self(), &pagesize) != KERN_SUCCESS) {
        errno = EIO;
    } else if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &count) != KERN_SUCCESS) {
        errno = EIO;
    } else {
        info->totalram = memsize;
        info->freeram = u64(vm.free_count) * pagesize;
        info->mem_unit = 1;
        ret = 0;
    }
    return ret;
}

// Read the CPUs PID may run on into MASK of SIZE bytes.  Darwin has no CPU affinity,
// so the call returns -1 with ENOSYS.
int sched_getaffinity(int pid, size_t size, cpu_set_t *mask) {
    (void)pid;
    (void)size;
    (void)mask;
    errno = ENOSYS;
    return -1;
}

// Restrict PID to the CPUs in MASK of SIZE bytes.  Darwin has no CPU affinity, so
// the call returns -1 with ENOSYS.
int sched_setaffinity(int pid, size_t size, const cpu_set_t *mask) {
    (void)pid;
    (void)size;
    (void)mask;
    errno = ENOSYS;
    return -1;
}

#endif
