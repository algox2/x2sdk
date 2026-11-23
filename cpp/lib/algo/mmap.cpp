// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2017-2019 NYSE | Intercontinental Exchange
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
// Source: cpp/lib/algo/mmap.cpp -- Mmap wrapper
//

#include "include/algo.h"
#ifdef WIN32
#else
#include <sys/mman.h>// mmap,mlockall
#endif

// -----------------------------------------------------------------------------

// Give the system back the physical pages of the whole pages inside MEM..MEM+SIZE and
// keep the addresses mapped: the process's resident set falls, and a later write to
// the range faults in a zeroed page.  The partial page at either end keeps its bytes.
// A range in a block the base allocator mapped on huge pages (sbrk_HugeQ) keeps its
// pages: Linux 5.18 and later accepts the advice on a hugetlb mapping and zaps the
// pages, and the next write to the block, such as the pool's free-list link, takes a
// fresh huge page from the node's pool and raises SIGBUS when the pool is empty.  A
// block of the same allocator past its huge-page ceiling lies on ordinary pages and
// gives them back.  Advice on part of a transparent huge page splits it, and the small
// pages outside the range stay resident.  A pool that frees the block afterwards writes
// its free-list link into the block's first page, so a caller leaves that page out of
// the range: a write into an advised range on a transparent huge page faults in a whole
// new huge page, and the resident set does not fall.  A call that gives pages back
// counts in trace.n_release_page, one that keeps a huge-page block's in n_release_skip.
// Return the number of bytes given back.
u64 algo_lib::ReleasePages(void *mem, u64 size) {
    u64 ret = 0;
#ifdef WIN32
    (void)mem;
    (void)size;
#else
    u64 page = u64(sysconf(_SC_PAGESIZE));
    u64 lo = (u64(mem) + page - 1) / page * page;
    u64 hi = (u64(mem) + size) / page * page;
#ifdef __MACH__
    int advice = MADV_FREE; // Darwin's MADV_DONTNEED keeps the pages resident
#else
    int advice = MADV_DONTNEED;
#endif
    bool huge = mem && sbrk_HugeQ(mem);
    if (mem && hi > lo && !huge && madvise((void*)lo, hi - lo, advice) == 0) {
        ret = hi - lo;
    }
    // the counters let a test judge the huge-page decision on a host without huge pages
    algo_lib::_db.trace.n_release_skip += huge ? 1 : 0;
    algo_lib::_db.trace.n_release_page += ret > 0 ? 1 : 0;
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// User-defined cleanup function for MMAP.MEM
void algo_lib::mem_Cleanup(algo_lib::Mmap &mmap) {
    if (mmap.mem.elems) {
        (void)munmap(mmap.mem.elems, elems_N(mmap.mem));
    }
}

// -----------------------------------------------------------------------------

// Attach mmapfile MMAPFILE to FD and return success.
// The mapping is MAP_SHARED and PROT_READ, so it tracks writes by another handle.
// MAP_PRIVATE would differ by platform: Linux lets a later file write through, Darwin
// does not.
bool algo_lib::MmapFile_LoadFd(MmapFile &mmapfile, algo::Fildes fd) {
    mmapfile.fd.fd = fd;
    i64 n = GetFileSize(mmapfile.fd.fd);
    // Linux: do not attempt to map zero bytes -- it will fail.
    void *addr = NULL;
    if (n > 0) {
        addr = mmap(NULL,n,PROT_READ,MAP_SHARED,mmapfile.fd.fd.value,0);
    }
    if (addr == (void*)-1) {
        addr = NULL;
    }
    if (addr != NULL) {        // success
        mmapfile.map.mem.n_elems = n;
        mmapfile.map.mem.elems   = (u8*)addr;
        mmapfile.text            = ToStrPtr(mmapfile.map.mem);
    }
    return (n == 0) || (addr != NULL);
}

// -----------------------------------------------------------------------------

// Attach mmapfile MMAPFILE to FNAME and return success.
bool algo_lib::MmapFile_Load(MmapFile &mmapfile, strptr fname) {
    algo::Fildes fildes = OpenRead(fname,algo::FileFlags());
    return ValidQ(fildes) ? MmapFile_LoadFd(mmapfile,fildes) : false;
}
