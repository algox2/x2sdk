// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2012 AlgoEngineering LLC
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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/sbrk.cpp -- Sbrk allocator
//

#include "include/amc.h"

void amc::tclass_Sbrk() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    InsVar(R, field.p_ctype, "u64", "$name_huge_limit", "", "Huge page limit in bytes; 0 in a process whose fork runs without exec");
    InsVar(R, field.p_ctype, "u64", "$name_huge_alloc", "", "Huge page bytes allocated");
    InsVar(R, field.p_ctype, "bool", "$name_zeromem", "", "Zero allocated memory");
    InsVar(R, field.p_ctype, "u32", "$name_n_hugerange", "", "Number of address ranges the huge route mapped");
    // the table's one size: the generated guards read it back as _array_count($name_hugelo)
    int nrange = 256;
    InsVar(R, field.p_ctype, "u64", tempstr() << "$name_hugelo[" << nrange << "]", "", "Start address of each huge-route range");
    InsVar(R, field.p_ctype, "u64", tempstr() << "$name_hugehi[" << nrange << "]", "", "End address of each huge-route range");
}

// Emit the base allocator: it serves a block of a granule or more by mapping it,
// preferring huge pages while the process is under its huge-page ceiling.
//
// The ceiling and the kernel's refusal are different answers.  If a process with a 4GB
// ceiling asks for one 12GB block, that block is served on ordinary pages, and if
// that also retired the huge route, every later two-megabyte pool block would map on
// 4K pages too, because of one request the ceiling merely declined.
//
// So retire the route only when the huge route was taken and the kernel refused it
// (no pages left in the pool, a cgroup allowance spent, or the verifying mlock
// failing).  Those answers hold for the life of the process; a block too big to count
// against the ceiling does not say so.
void amc::tfunc_Sbrk_AllocMem() {
    algo_lib::Replscope &R = amc::_db.genctx.R;

    amc::FFunc& allocmem = amc::CreateCurFunc();
    Ins(&R, allocmem.ret     , "void*", false);
    Ins(&R, allocmem.proto   , "$name_AllocMem($Parent, u64 size)", false);
    Ins(&R, allocmem.comment , "Allocate a new piece of memory at least SIZE bytes long.");
    Ins(&R, allocmem.comment , "If out of memory, return NULL");
    Ins(&R, allocmem.comment , "Newly allocated memory is initialized to zeros");
    Ins(&R, allocmem.comment , "Blocks of the 2MB granule size and larger are granule-aligned;");
    Ins(&R, allocmem.comment , "Lpool relies on this to locate a record's blk by address mask.");
    Ins(&R, allocmem.body    , "void *ret;");
    Ins(&R, allocmem.body    , "#if defined(__MACH__) || __FreeBSD__>0 || __CYGWIN__>0 || defined(WIN32)");
    Ins(&R, allocmem.body    , "    u64 bigsize = 1024*2048;");
    Ins(&R, allocmem.body    , "    if (size >= bigsize) { // big block: granule-aligned");
    Ins(&R, allocmem.body    , "        #if defined(WIN32)");
    Ins(&R, allocmem.body    , "        ret = _aligned_malloc(size, bigsize);");
    Ins(&R, allocmem.body    , "        #else");
    Ins(&R, allocmem.body    , "        ret = NULL;");
    Ins(&R, allocmem.body    , "        if (posix_memalign(&ret, bigsize, size) != 0) {");
    Ins(&R, allocmem.body    , "            ret = NULL;");
    Ins(&R, allocmem.body    , "        }");
    Ins(&R, allocmem.body    , "        #endif");
    Ins(&R, allocmem.body    , "    } else {");
    Ins(&R, allocmem.body    , "        ret = malloc(size);");
    Ins(&R, allocmem.body    , "    }");
    Ins(&R, allocmem.body    , "#else");
    Ins(&R, allocmem.body    , "ret = MAP_FAILED;");
    Ins(&R, allocmem.body    , "u64 bigsize = 1024*2048;");
    Ins(&R, allocmem.body    , "if (size >= bigsize) { // big block -- will be registered");
    Ins(&R, allocmem.body    , "    size = (size + bigsize - 1) / bigsize * bigsize;");
    Ins(&R, allocmem.body    , "    int prot = PROT_READ | PROT_WRITE;");
    Ins(&R, allocmem.body    , "    int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE;");
    Ins(&R, allocmem.body    , "    // the huge route needs a free range record: a block whose route goes unrecorded");
    Ins(&R, allocmem.body    , "    // would read as ordinary pages to HugeQ, and ReleasePages would zap it.  A full");
    Ins(&R, allocmem.body    , "    // record sends the block to ordinary pages, counted as a refusal is");
    Ins(&R, allocmem.body    , "    bool huge_room = $parname.$name_huge_alloc + size < $parname.$name_huge_limit;");
    Ins(&R, allocmem.body    , "    bool use_huge = huge_room && $parname.$name_n_hugerange < u32(_array_count($parname.$name_hugelo));");
    Ins(&R, allocmem.body    , "    if (huge_room && !use_huge) {");
    Ins(&R, allocmem.body    , "        ++algo_lib::_db.trace.n_huge_rangefull; // a monitor reads the count as an idle huge pool");
    Ins(&R, allocmem.body    , "    }");
    Ins(&R, allocmem.body    , "    if (use_huge) {");
    Ins(&R, allocmem.body    , "        ret = mmap(0x0, size, prot, flags | MAP_HUGETLB, 0, 0); // try huge pages; granule-aligned by the kernel");
    Ins(&R, allocmem.body    , "    }");
    Ins(&R, allocmem.body    , "    // linux huge page handling is buggy -- MAP_POPULATE doesn't guarantee");
    Ins(&R, allocmem.body    , "    // that pages are there. subsequent page fault may cause a SIGBUS.");
    Ins(&R, allocmem.body    , "    // fortunately there is a way to detect this condition using mlock.");
    Ins(&R, allocmem.body    , "    if (use_huge && ret != MAP_FAILED) {");
    Ins(&R, allocmem.body    , "        int rc = mlock(ret, size);");
    Ins(&R, allocmem.body    , "        if (rc!=0) {");
    Ins(&R, allocmem.body    , "            munmap(ret,size);");
    Ins(&R, allocmem.body    , "            ret=MAP_FAILED;");
    Ins(&R, allocmem.body    , "        } else {");
    Ins(&R, allocmem.body    , "            $parname.$name_huge_alloc += size;");
    Ins(&R, allocmem.body    , "            // record the block's range, extending a range it adjoins: the kernel");
    Ins(&R, allocmem.body    , "            // places successive mappings next to each other, so a few ranges cover the heap");
    Ins(&R, allocmem.body    , "            u64 lo = u64(ret);");
    Ins(&R, allocmem.body    , "            u64 hi = lo + size;");
    Ins(&R, allocmem.body    , "            u32 k = 0;");
    Ins(&R, allocmem.body    , "            while (k < $parname.$name_n_hugerange && $parname.$name_hugelo[k] != hi && $parname.$name_hugehi[k] != lo) {");
    Ins(&R, allocmem.body    , "                k++;");
    Ins(&R, allocmem.body    , "            }");
    Ins(&R, allocmem.body    , "            if (k == $parname.$name_n_hugerange) {");
    Ins(&R, allocmem.body    , "                $parname.$name_n_hugerange++;");
    Ins(&R, allocmem.body    , "                $parname.$name_hugelo[k] = lo;");
    Ins(&R, allocmem.body    , "                $parname.$name_hugehi[k] = hi;");
    Ins(&R, allocmem.body    , "            }");
    Ins(&R, allocmem.body    , "            $parname.$name_hugelo[k] = u64_Min($parname.$name_hugelo[k], lo);");
    Ins(&R, allocmem.body    , "            $parname.$name_hugehi[k] = u64_Max($parname.$name_hugehi[k], hi);");
    Ins(&R, allocmem.body    , "            // a block that fills the gap between two ranges joins them, so the ranges stay");
    Ins(&R, allocmem.body    , "            // as few as the gaps between huge mappings and a full record means a fragmented heap");
    Ins(&R, allocmem.body    , "            u32 j = 0;");
    Ins(&R, allocmem.body    , "            while (j < $parname.$name_n_hugerange && (j == k || ($parname.$name_hugelo[j] != $parname.$name_hugehi[k] && $parname.$name_hugehi[j] != $parname.$name_hugelo[k]))) {");
    Ins(&R, allocmem.body    , "                j++;");
    Ins(&R, allocmem.body    , "            }");
    Ins(&R, allocmem.body    , "            if (j < $parname.$name_n_hugerange) {");
    Ins(&R, allocmem.body    , "                $parname.$name_hugelo[k] = u64_Min($parname.$name_hugelo[k], $parname.$name_hugelo[j]);");
    Ins(&R, allocmem.body    , "                $parname.$name_hugehi[k] = u64_Max($parname.$name_hugehi[k], $parname.$name_hugehi[j]);");
    Ins(&R, allocmem.body    , "                $parname.$name_n_hugerange--;");
    Ins(&R, allocmem.body    , "                $parname.$name_hugelo[j] = $parname.$name_hugelo[$parname.$name_n_hugerange];");
    Ins(&R, allocmem.body    , "                $parname.$name_hugehi[j] = $parname.$name_hugehi[$parname.$name_n_hugerange];");
    Ins(&R, allocmem.body    , "            }");
    Ins(&R, allocmem.body    , "        }");
    Ins(&R, allocmem.body    , "    }");
    Ins(&R, allocmem.body    , "    if (ret == MAP_FAILED) { // regular mmap, trimmed to a granule-aligned block:");
    Ins(&R, allocmem.body    , "        // over-map by one granule and unmap the unaligned head and the tail,");
    Ins(&R, allocmem.body    , "        // so the block costs exactly SIZE bytes of address space, and a");
    Ins(&R, allocmem.body    , "        // granule-aligned region remains eligible for transparent huge pages");
    Ins(&R, allocmem.body    , "        if (use_huge) { // the kernel refused the huge route, so stop asking for it");
    Ins(&R, allocmem.body    , "            $parname.$name_huge_limit = 0;");
    Ins(&R, allocmem.body    , "            ++algo_lib::_db.trace.n_huge_refused; // a monitor reads the count as a short pool");
    Ins(&R, allocmem.body    , "        }");
    Ins(&R, allocmem.body    , "        // The block is mapped unpopulated, advised for transparent huge pages,");
    Ins(&R, allocmem.body    , "        // and only then populated: pages faulted in by MAP_POPULATE are 4K pages");
    Ins(&R, allocmem.body    , "        // before any advice could apply, and a host whose THP mode is madvise");
    Ins(&R, allocmem.body    , "        // gives huge pages to advised regions alone.  A 256 MB block is then");
    Ins(&R, allocmem.body    , "        // 128 faults where it was 65536.");
    Ins(&R, allocmem.body    , "        u8 *base = (u8*)mmap(0x0, size + bigsize, prot, flags & ~MAP_POPULATE, 0, 0);");
    Ins(&R, allocmem.body    , "        if (base != MAP_FAILED) {");
    Ins(&R, allocmem.body    , "            u64 pad = ((u64)base + bigsize - 1) / bigsize * bigsize - (u64)base;");
    Ins(&R, allocmem.body    , "            if (pad) {");
    Ins(&R, allocmem.body    , "                munmap(base, pad);");
    Ins(&R, allocmem.body    , "            }");
    Ins(&R, allocmem.body    , "            munmap(base + pad + size, bigsize - pad);");
    Ins(&R, allocmem.body    , "            ret = base + pad;");
    Ins(&R, allocmem.body    , "            (void)madvise(ret, size, MADV_HUGEPAGE);");
    Ins(&R, allocmem.body    , "            // populating is where a size past what the machine holds fails, so a");
    Ins(&R, allocmem.body    , "            // failure hands the block back and the caller sees out-of-memory.  A");
    Ins(&R, allocmem.body    , "            // kernel before 5.14, or a build without the advice, populates by");
    Ins(&R, allocmem.body    , "            // writing one byte per page instead, which faults the same pages.");
    Ins(&R, allocmem.body    , "            bool populated = false;");
    Ins(&R, allocmem.body    , "            bool refused = false;");
    Ins(&R, allocmem.body    , "            #ifdef MADV_POPULATE_WRITE");
    Ins(&R, allocmem.body    , "            populated = madvise(ret, size, MADV_POPULATE_WRITE) == 0;");
    Ins(&R, allocmem.body    , "            refused = !populated && errno != EINVAL;");
    Ins(&R, allocmem.body    , "            #endif");
    Ins(&R, allocmem.body    , "            if (refused) {");
    Ins(&R, allocmem.body    , "                munmap(ret, size);");
    Ins(&R, allocmem.body    , "                ret = MAP_FAILED;");
    Ins(&R, allocmem.body    , "            } else if (!populated) {");
    Ins(&R, allocmem.body    , "                for (u64 off = 0; off < size; off += 4096) {");
    Ins(&R, allocmem.body    , "                    ((volatile u8*)ret)[off] = 0;");
    Ins(&R, allocmem.body    , "                }");
    Ins(&R, allocmem.body    , "            }");
    Ins(&R, allocmem.body    , "        }");
    Ins(&R, allocmem.body    , "    }");
    Ins(&R, allocmem.body    , "    // Count the block by whichever route mapped it.  A process that cannot");
    Ins(&R, allocmem.body    , "    // get huge pages takes the ordinary route for every block it ever asks");
    Ins(&R, allocmem.body    , "    // for, so a counter that sees only the huge route reads zero for it.");
    Ins(&R, allocmem.body    , "    algo_lib::_db.trace.n_mmap += ret != MAP_FAILED;");
    Ins(&R, allocmem.body    , "} else {");
    Ins(&R, allocmem.body    , "    if (ret == MAP_FAILED) { // default method");
    Ins(&R, allocmem.body    , "        ret = sbrk(size);");
    Ins(&R, allocmem.body    , "        ++algo_lib::_db.trace.n_sbrk; // update global counter");
    Ins(&R, allocmem.body    , "    }");
    Ins(&R, allocmem.body    , "}");
    Ins(&R, allocmem.body    , "if (ret == (void*)-1) { // sbrk returns -1 on error");
    Ins(&R, allocmem.body    , "    ret = NULL;");
    Ins(&R, allocmem.body    , "}");
    Ins(&R, allocmem.body    , "#endif");
    Ins(&R, allocmem.body    , "if (ret && $parname.$name_zeromem) {");
    Ins(&R, allocmem.body    , "    memset(ret,0,size); // touch all bytes in the new memory block");
    Ins(&R, allocmem.body    , "}");
    Ins(&R, allocmem.body    , "return ret;");
}

void amc::tfunc_Sbrk_FreeMem() {
    algo_lib::Replscope &R = amc::_db.genctx.R;

    amc::FFunc& freemem = amc::CreateCurFunc();
    Ins(&R, freemem.ret  , "void", false);
    Ins(&R, freemem.proto, "$name_FreeMem($Parent, void *mem, u64 size)", false);
    Ins(&R, freemem.body, "#if defined(WIN32)");
    Ins(&R, freemem.body, "    if (size >= 1024*2048) { // big blocks come from _aligned_malloc");
    Ins(&R, freemem.body, "        _aligned_free(mem);");
    Ins(&R, freemem.body, "    } else {");
    Ins(&R, freemem.body, "        free(mem);");
    Ins(&R, freemem.body, "    }");
    Ins(&R, freemem.body, "#elif defined(__MACH__) || __FreeBSD__>0");
    Ins(&R, freemem.body, "    free(mem);");
    Ins(&R, freemem.body, "    (void)size;");
    Ins(&R, freemem.body, "#else");
    Ins(&R, freemem.body, "u64 bigsize = 1024*2048;");
    Ins(&R, freemem.body, "if (size >= bigsize) {");
    Ins(&R, freemem.body, "    munmap((void*)mem, size);");
    Ins(&R, freemem.body, "    // cut the block out of the huge-route range that holds it; a cut in the middle");
    Ins(&R, freemem.body, "    // with no free record left keeps the range whole, which only stops ReleasePages");
    Ins(&R, freemem.body, "    // from advising a later ordinary block mapped at those addresses");
    Ins(&R, freemem.body, "    u64 lo = u64(mem);");
    Ins(&R, freemem.body, "    u64 hi = lo + size;");
    Ins(&R, freemem.body, "    u32 k = 0;");
    Ins(&R, freemem.body, "    while (k < $parname.$name_n_hugerange && !($parname.$name_hugelo[k] <= lo && hi <= $parname.$name_hugehi[k])) {");
    Ins(&R, freemem.body, "        k++;");
    Ins(&R, freemem.body, "    }");
    Ins(&R, freemem.body, "    if (k < $parname.$name_n_hugerange) {");
    Ins(&R, freemem.body, "        u64 rlo = $parname.$name_hugelo[k];");
    Ins(&R, freemem.body, "        u64 rhi = $parname.$name_hugehi[k];");
    Ins(&R, freemem.body, "        if (rlo == lo && rhi == hi) { // the whole range: the last record takes its place");
    Ins(&R, freemem.body, "            $parname.$name_n_hugerange--;");
    Ins(&R, freemem.body, "            $parname.$name_hugelo[k] = $parname.$name_hugelo[$parname.$name_n_hugerange];");
    Ins(&R, freemem.body, "            $parname.$name_hugehi[k] = $parname.$name_hugehi[$parname.$name_n_hugerange];");
    Ins(&R, freemem.body, "        } else if (rlo == lo) {");
    Ins(&R, freemem.body, "            $parname.$name_hugelo[k] = hi;");
    Ins(&R, freemem.body, "        } else if (rhi == hi) {");
    Ins(&R, freemem.body, "            $parname.$name_hugehi[k] = lo;");
    Ins(&R, freemem.body, "        } else if ($parname.$name_n_hugerange < u32(_array_count($parname.$name_hugelo))) {");
    Ins(&R, freemem.body, "            $parname.$name_hugehi[k] = lo;");
    Ins(&R, freemem.body, "            $parname.$name_hugelo[$parname.$name_n_hugerange] = hi;");
    Ins(&R, freemem.body, "            $parname.$name_hugehi[$parname.$name_n_hugerange] = rhi;");
    Ins(&R, freemem.body, "            $parname.$name_n_hugerange++;");
    Ins(&R, freemem.body, "        }");
    Ins(&R, freemem.body, "    }");
    Ins(&R, freemem.body, "}");
    Ins(&R, freemem.body, "#endif");
}

// Emit $name_HugeQ: whether an address lies in a block the huge route mapped.
// A huge-route block is MAP_HUGETLB and mlocked, and Linux 5.18 and later zaps its pages
// on MADV_DONTNEED; the next write then takes a fresh page from a node pool that the deployment
// sized to the procs' sum, and SIGBUSes when the pool is empty.  So algo_lib::ReleasePages
// asks this before it advises a range.  The answer comes from the range AllocMem
// recorded for the block itself, so a block past the huge-page ceiling, which takes
// ordinary pages, reads false.
void amc::tfunc_Sbrk_HugeQ() {
    algo_lib::Replscope &R = amc::_db.genctx.R;

    amc::FFunc& func = amc::CreateCurFunc();
    Ins(&R, func.ret    , "bool", false);
    Ins(&R, func.proto  , "$name_HugeQ($Parent, void *mem)", false);
    Ins(&R, func.body   , "u64 addr = u64(mem);");
    Ins(&R, func.body   , "bool ret = false;");
    Ins(&R, func.body   , "for (u32 k = 0; k < $parname.$name_n_hugerange && !ret; k++) {");
    Ins(&R, func.body   , "    ret = $parname.$name_hugelo[k] <= addr && addr < $parname.$name_hugehi[k];");
    Ins(&R, func.body   , "}");
    Ins(&R, func.body   , "return ret;");
}

void amc::tfunc_Sbrk_Init() {
    algo_lib::Replscope &R = amc::_db.genctx.R;

    amc::FFunc& init = amc::CreateCurFunc();
    init.inl = false;
    Ins(&R, init.body, "$parname.$name_huge_limit = 0;");
    Ins(&R, init.body, "$parname.$name_huge_alloc = 0;");
    Ins(&R, init.body, "$parname.$name_zeromem = false;");
    Ins(&R, init.body, "$parname.$name_n_hugerange = 0;");
}
