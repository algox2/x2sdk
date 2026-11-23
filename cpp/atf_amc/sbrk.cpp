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
// Target: atf_amc (exe) -- Unit tests for amc (see amctest table)
// Exceptions: yes
// Source: cpp/atf_amc/sbrk.cpp
//
// Tests for the base allocator: what it maps, how it aligns what it maps, and
// what it reports having mapped.

#include "include/algo.h"
#include "include/atf_amc.h"

// The base allocator counts the big blocks it maps, huge-page or ordinary.
// A request of two megabytes or more is mapped by a huge-page attempt first and an
// ordinary mapping when huge pages are unavailable, which is every block in a
// container with no hugetlb controller.  A counter that counted only the first way
// would read zero for such a process.
// The huge-page budget starts at zero and only a runtime raises it; zeroing it
// here keeps the test independent of the machine, and the allocator zeroes it for
// good at its first fallback, so it is not restored.
// The assertions beyond the counter exclude wrong fixes.  A failed request leaves
// the counter alone, which forbids an unconditional increment.  Granule alignment
// is what the variable-length pool depends on, and a multiple of the granule is
// the only size that unmaps exactly what was mapped.  The small-allocation counter
// states which branch ran.  Zeroing is off because the test never reads the block.
// Only some platforms map a big block; the rest take it from the aligned
// allocator, which counts nothing, so the mapping assertions are guarded by that
// one fact.
#ifdef __linux__
static const bool mapped = true;
#else
static const bool mapped = false;
#endif

void atf_amc::amctest_SbrkMmapTrace() {
    u64 granule = 2 * 1024 * 1024;
    u64 size = 2 * granule;
    algo_lib::_db.sbrk_huge_limit = 0;
    algo_lib::_db.sbrk_zeromem = false;
    u64 nmmap = algo_lib::_db.trace.n_mmap;
    u64 nsbrk = algo_lib::_db.trace.n_sbrk;
    void *mem = algo_lib::sbrk_AllocMem(size);
    vrfy_(mem != NULL);
    vrfy_((u64(mem) & (granule - 1)) == 0);
    vrfy_(!mapped || algo_lib::_db.trace.n_sbrk == nsbrk);
    vrfy_(!mapped || algo_lib::_db.trace.n_mmap == nmmap + 1);
    algo_lib::sbrk_FreeMem(mem, size);
    // A request no mapping can serve must not count as a mapping.  The size must exceed the address
    // space, because the map flag faults every page in up front.
    u64 nmmap_served = algo_lib::_db.trace.n_mmap;
    void *unservable = algo_lib::sbrk_AllocMem(1ULL << 60);
    vrfy_(unservable == NULL);
    vrfyeq_(algo_lib::_db.trace.n_mmap, nmmap_served);
}

// A block too big to fit under the huge-page ceiling leaves the ceiling in place.
// A runtime arms each process with the ceiling its proctype declares, four
// gigabytes, and a module's largest request, such as a twelve-gigabyte txn cache,
// exceeds it.  That block takes ordinary pages, and the process keeps huge pages
// for the two-megabyte pool blocks that follow.
// The ceiling is four granules and the block eight, so the allocator declines the
// huge route by arithmetic and never asks the kernel, which keeps the test
// independent of the machine.
void atf_amc::amctest_SbrkHugeCeiling() {
    u64 granule = 2 * 1024 * 1024;
    algo_lib::_db.sbrk_zeromem = false;
    algo_lib::_db.sbrk_huge_alloc = 0;
    algo_lib::_db.sbrk_huge_limit = 4 * granule;
    u64 size = 8 * granule;
    void *mem = algo_lib::sbrk_AllocMem(size);
    vrfy_(mem != NULL);
    vrfy_((u64(mem) & (granule - 1)) == 0);
    vrfy_(!mapped || algo_lib::_db.sbrk_huge_limit == 4 * granule);
    vrfy_(algo_lib::_db.sbrk_huge_alloc == 0);
    algo_lib::sbrk_FreeMem(mem, size);
    algo_lib::_db.sbrk_huge_limit = 0;
}

// Check that algo_lib::ReleasePages leaves the pages of a block the huge route mapped
// alone and gives back the pages of an ordinary block.  A huge-route block is
// MAP_HUGETLB and mlocked; Linux 5.18 and later zaps it on the advice, and a later
// write SIGBUSes when the node's huge-page pool is empty.  A released page reads as
// zero, a kept one keeps its bytes, so the test reads the bytes back.
// 1. Map a block past the huge-page ceiling, fill it, release it; check that the call
//    gives back the whole block, that the block reads as zero, and that HugeQ reads false.
// 2. Map an ordinary block, record its range as the huge route does, fill it, release it;
//    check that the call gives back nothing and the bytes stay; free it and check that
//    the record is gone.
// 3. Raise the ceiling and map a block; on a host with huge pages, check that the block
//    came from the huge route and that a release keeps its bytes; on a host without,
//    say that this step was skipped.
void atf_amc::amctest_SbrkHugeRelease() {
    if (mapped) {
        u64 granule = 2 * 1024 * 1024;
        u64 limit = algo_lib::_db.sbrk_huge_limit;
        u64 alloc = algo_lib::_db.sbrk_huge_alloc;
        algo_lib::_db.sbrk_zeromem = false;
        // 1. past the ceiling: ordinary pages, released
        algo_lib::_db.sbrk_huge_limit = 0;
        u8 *mem = (u8*)algo_lib::sbrk_AllocMem(granule);
        vrfy_(mem != NULL);
        vrfy_(!algo_lib::sbrk_HugeQ(mem));
        memset(mem, 0xab, granule);
        vrfyeq_(algo_lib::ReleasePages(mem, granule), granule);
        vrfyeq_(mem[0] + mem[granule - 1], 0);
        algo_lib::sbrk_FreeMem(mem, granule);
        // 2. a recorded range keeps its pages
        mem = (u8*)algo_lib::sbrk_AllocMem(granule);
        vrfy_(mem != NULL);
        u32 n = algo_lib::_db.sbrk_n_hugerange;
        algo_lib::_db.sbrk_hugelo[n] = u64(mem);
        algo_lib::_db.sbrk_hugehi[n] = u64(mem) + granule;
        algo_lib::_db.sbrk_n_hugerange = n + 1;
        vrfy_(algo_lib::sbrk_HugeQ(mem + granule / 2));
        memset(mem, 0xab, granule);
        vrfyeq_(algo_lib::ReleasePages(mem, granule), u64(0));
        vrfyeq_(mem[0] + mem[granule - 1], 0xab + 0xab);
        algo_lib::sbrk_FreeMem(mem, granule);
        vrfyeq_(algo_lib::_db.sbrk_n_hugerange, n);
        // 3. the huge route itself, where the host has huge pages
        algo_lib::_db.sbrk_huge_limit = 4 * granule;
        mem = (u8*)algo_lib::sbrk_AllocMem(granule);
        vrfy_(mem != NULL);
        if (algo_lib::sbrk_HugeQ(mem)) {
            memset(mem, 0xab, granule);
            vrfyeq_(algo_lib::ReleasePages(mem, granule), u64(0));
            vrfyeq_(mem[0] + mem[granule - 1], 0xab + 0xab);
        } else {
            prlog("atf_amc.SbrkHugeRelease  skipped:hugetlb"
                  << Keyval("comment", "the host gave no huge page; only the recorded-range step ran"));
        }
        algo_lib::sbrk_FreeMem(mem, granule);
        algo_lib::_db.sbrk_huge_limit = limit;
        algo_lib::_db.sbrk_huge_alloc = alloc;
    }
}

// -----------------------------------------------------------------------------

// Return the kilobytes of this process's anonymous memory held in transparent
// huge pages, from /proc/self/smaps_rollup; zero where the file is absent.
static u64 AnonHugeKb() {
    u64 ret = 0;
    ind_beg(algo::FileLine_curs, line, "/proc/self/smaps_rollup") {
        if (StartsWithQ(line, "AnonHugePages:")) {
            ret = strtoull(Trimmed(Pathcomp(line, ":LR")).elems, NULL, 10);
        }
    }ind_end;
    return ret;
}

// Big-block benchmark: map one 256 MB block on the ordinary route, the one a
// process past its huge-page ceiling takes, and report how long the map took and
// how much of the block transparent huge pages back.  The block is populated
// before the call returns; on a host whose THP mode is madvise, only an advised
// block gets huge pages.
void atf_amc::amctest_PerfSbrkBig() {
    u64 size = 256ULL << 20;
    algo_lib::_db.sbrk_zeromem = false;
    algo_lib::_db.sbrk_huge_limit = 0;
    u64 thp0 = AnonHugeKb();
    u64 t0 = algo::get_cycles();
    void *mem = algo_lib::sbrk_AllocMem(size);
    u64 t1 = algo::get_cycles();
    vrfy_(mem != NULL);
    u64 thp1 = AnonHugeKb();
    algo_lib::sbrk_FreeMem(mem, size);
    prlog("atf_amc.PerfSbrkBig"
          << Keyval("mb", size >> 20)
          << Keyval("map_ms", double(t1 - t0) / algo::get_cpu_hz_int() * 1e3)
          << Keyval("thp_mb", (thp1 - u64_Min(thp0, thp1)) >> 10));
}
