// Copyright (C) 2024,2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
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
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Header: include/atf_unit.h
//

#pragma once

#include "include/algo.h"
#include "include/gen/atf_unit_gen.h"
#include "include/gen/atf_unit_gen.inl.h"

// -----------------------------------------------------------------------------

#define DO_PERF_TEST(name,action) {                             \
        u64 start =algo::get_cycles();                          \
        u64 limit = start + atf_unit::_db.perf_cycle_budget;    \
        u64 end = 0;                                            \
        u64    nloops        = 0;                               \
        do {                                                    \
            frep_(loop_iter,1000) {                             \
                action;                                         \
            }                                                   \
            nloops += 1000;                                     \
            end = algo::get_cycles();                           \
        } while (end<limit);                                    \
        atf_unit::PrintPerfSample(name,nloops,(end-start));     \
    }

// -----------------------------------------------------------------------------

// Evaluate two expressions (possibly with side effects)
// Trigger error if the expressions are not equal
#define TESTCMP(a,b) atf_unit::Testcmp(__FILE__,__LINE__,#a,#b,(a)==(b))

// -----------------------------------------------------------------------------

namespace atf_unit { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/atf_unit/acr.cpp
    //

    // Check selecting a single tuple from file.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_acr_Read1(); // atfdb.unittest:acr.Read1

    // Check that selecting all tuples from a mixed file
    // reorders them in topological order by ctype (i.e. ctype, then field)
    // void unittest_acr_Read2(); // atfdb.unittest:acr.Read2

    // Check that selection on non-pkey attribute works
    // void unittest_acr_Read3(); // atfdb.unittest:acr.Read3

    // Check that -rowid numbers records, but not for relations which are fully sorted
    // void unittest_acr_Rowid1(); // atfdb.unittest:acr.Rowid1

    // Check that with -print:N, nothing is shown
    // void unittest_acr_Read5(); // atfdb.unittest:acr.Read5

    // Test re-writing a single file specified with -in
    // void unittest_acr_Write1(); // atfdb.unittest:acr.Write1

    // Test re-writing a single file back in tree mode
    // void unittest_acr_Write2(); // atfdb.unittest:acr.Write2

    // Test that -insert -trunc removes all existing records of a given type
    // upon first insertion
    // void unittest_acr_Insert1(); // atfdb.unittest:acr.Insert1

    // Insert a single record into file, no truncation
    // void unittest_acr_Insert2(); // atfdb.unittest:acr.Insert2

    // Check that acr detects bad references.
    // void unittest_acr_Check1(); // atfdb.unittest:acr.Check1

    // Check that -unused deselects records that are referred to
    // void unittest_acr_Unused1(); // atfdb.unittest:acr.Unused1

    // Check that -fldfunc expansion operates
    // void unittest_acr_Fldfunc1(); // atfdb.unittest:acr.Fldfunc1

    // Check that selection + -nup selects an appropriate record
    // and not another available record
    // void unittest_acr_Xref1(); // atfdb.unittest:acr.Xref1
    // void unittest_acr_Xref2(); // atfdb.unittest:acr.Xref2
    // void unittest_acr_Field1(); // atfdb.unittest:acr.Field1

    // Construct regx of matching records
    // Input order is preserved, and dots are escaped (to allow interoperability with perl)
    // void unittest_acr_Regx1(); // atfdb.unittest:acr.Regx1

    // Delete a record from a file
    // void unittest_acr_Del1(); // atfdb.unittest:acr.Del1

    // Update a non-primary attribute
    // void unittest_acr_Merge1(); // atfdb.unittest:acr.Merge1

    // Replace a record. Unspecified attributes revert to defaults.
    // void unittest_acr_Replace1(); // atfdb.unittest:acr.Replace1

    // -------------------------------------------------------------------
    // cpp/atf_unit/algo_fmt.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_FmtBufDec(); // atfdb.unittest:algo_lib.FmtBufDec
    // void unittest_algo_lib_CaseConversion(); // atfdb.unittest:algo_lib.CaseConversion
    // void unittest_algo_FileFlags(); // atfdb.unittest:algo.FileFlags

    // Encode and decode base64url.
    // 1. Check that bytes whose base64 holds + and / print with - and _ and no padding.
    // 2. Check that every length to 64 bytes reads back to the same bytes.
    // 3. Check that a value with its padding reads as one without, and that + and / are refused.
    // 4. Check that the text ends at the first '=': AAMAAABk=AAQAAP__, an h2c HTTP2-Settings
    // value, reads as the 6 bytes of one setting.
    // void unittest_algo_Base64Url(); // atfdb.unittest:algo.Base64Url
    // void unittest_algo_Base64(); // atfdb.unittest:algo.Base64
    // void unittest_algo_ReadBase64(); // atfdb.unittest:algo.ReadBase64
    // void unittest_algo_lib_PrintUuid(); // atfdb.unittest:algo_lib.PrintUuid
    // void unittest_algo_lib_ReadUuid(); // atfdb.unittest:algo_lib.ReadUuid

    // strptr formatters in fmt.cpp: SQL/XML/CPP/DOT/URI/TeX quoting, padding,
    // thousands separators, case copy, trailing-zero trim.
    // void unittest_algo_StrptrPrintFmt(); // atfdb.unittest:algo.StrptrPrintFmt

    // Number/quantity formatters in fmt.cpp: hex, base32, 128-bit, pointer, percent,
    // comma grouping, ranges, and the scaled Hz/nsec helpers.
    // void unittest_algo_NumPrintFmt(); // atfdb.unittest:algo.NumPrintFmt

    // Numeric parsers in fmt.cpp: packed-digit fast parse, octal, counts, and the suffix
    // parsers over the merged unit tables.
    // void unittest_algo_ParseNumFmt(); // atfdb.unittest:algo.ParseNumFmt

    // Print/Read round-trips for the time and diff types in fmt.cpp, compared by parsed
    // value.
    // void unittest_algo_TimeRoundtrip(); // atfdb.unittest:algo.TimeRoundtrip

    // Print/Read round-trips for URL and Ipmask in fmt.cpp.
    // void unittest_algo_UrlIpmaskFmt(); // atfdb.unittest:algo.UrlIpmaskFmt

    // Read IPv4 addresses with both readers, and check which text each accepts:
    // 1. Read four octets, the octets 0 and 255, and the empty text, and check that
    // each read succeeds with the expected address and prints back the same.
    // 2. Read text that is no dotted address, and check that each read fails.
    // 3. Check that a failed Ipv4Addr read leaves the address as it was, and a
    // failed Ipv4 read leaves the address at 0.
    // void unittest_algo_Ipv4ReadFmt(); // atfdb.unittest:algo.Ipv4ReadFmt

    // An integer range list round-trips through its text form; a span is inclusive
    // at both ends where the struct behind it is half-open; and the order the list
    // states is the order it keeps.
    // void unittest_algo_lib_RangeAryList(); // atfdb.unittest:algo_lib.RangeAryList

    // The ssim break set "[]{}()\t \r\n:" ends a token without being read, so each such
    // character must become a word of its own.
    // void unittest_algo_CmdlineToArgv(); // atfdb.unittest:algo.CmdlineToArgv

    // -------------------------------------------------------------------
    // cpp/atf_unit/algo_lib.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_PopCnt1(); // atfdb.unittest:algo_lib.PopCnt1
    // void unittest_algo_lib_PopCnt2(); // atfdb.unittest:algo_lib.PopCnt2
    // void unittest_algo_lib_DoTestRounding(); // atfdb.unittest:algo_lib.DoTestRounding

    // CPU should only use the lower 5 bits for shifting
    // void unittest_algo_lib_CheckShiftMask(); // atfdb.unittest:algo_lib.CheckShiftMask
    // void unittest_algo_lib_ReadLine(); // atfdb.unittest:algo_lib.ReadLine
    // void unittest_algo_lib_Ceiling(); // atfdb.unittest:algo_lib.Ceiling
    // void unittest_algo_lib_CSVTokens(); // atfdb.unittest:algo_lib.CSVTokens
    // void unittest_algo_lib_Strfind(); // atfdb.unittest:algo_lib.Strfind
    // void unittest_algo_lib_PrintSsim(); // atfdb.unittest:algo_lib.PrintSsim

    //
    // Min, Max, Floor, Round, Ceiling, UpdateMin, UpdateMax
    //
    //
    //
    //
    // void unittest_algo_lib_MinMax(); // atfdb.unittest:algo_lib.MinMax
    // void unittest_algo_lib_NToh(); // atfdb.unittest:algo_lib.NToh
    // void unittest_algo_lib_ParseNumber_Overflow1(); // atfdb.unittest:algo_lib.ParseNumber_Overflow1
    // void unittest_algo_lib_ParseNumber_Overflow2(); // atfdb.unittest:algo_lib.ParseNumber_Overflow2
    // void unittest_algo_lib_ParseNumber_Overflow3(); // atfdb.unittest:algo_lib.ParseNumber_Overflow3
    // void unittest_algo_lib_PrintDoubleWithCommas(); // atfdb.unittest:algo_lib.PrintDoubleWithCommas
    // void unittest_algo_lib_PrintCppQuoted(); // atfdb.unittest:algo_lib.PrintCppQuoted
    // void unittest_algo_lib_PrintPad(); // atfdb.unittest:algo_lib.PrintPad
    // void unittest_algo_lib_PrintHex(); // atfdb.unittest:algo_lib.PrintHex
    // void unittest_algo_lib_TestString(); // atfdb.unittest:algo_lib.TestString
    // void unittest_algo_lib_TestStringFmt(); // atfdb.unittest:algo_lib.TestStringFmt
    // void unittest_algo_lib_TestStringFmt2(); // atfdb.unittest:algo_lib.TestStringFmt2
    // void unittest_algo_lib_TestStringFmt3(); // atfdb.unittest:algo_lib.TestStringFmt3
    // void unittest_algo_lib_Smallstr(); // atfdb.unittest:algo_lib.Smallstr

    // Check that a cursor that views its text refuses an owning temporary, and sees every
    // word of a function's tempstr result:
    // 1. Check that the Reset of each such cursor refuses a cstring or tempstr rvalue.
    // 2. Bind the eleven words from GetElevenWords to a local.
    // 3. Walk them with Word_curs, allocating a tempstr in each step.
    // 4. Check that the walk counts 11 words and ends at lambda.
    // void unittest_algo_lib_WordCursTempstr(); // atfdb.unittest:algo_lib.WordCursTempstr
    // void unittest_algo_lib_StringIter(); // atfdb.unittest:algo_lib.StringIter
    // void unittest_algo_lib_test_strptr(); // atfdb.unittest:algo_lib.test_strptr

    // Fixtures avoid library calls: the test condition stays clean, and the library under
    // test cannot interfere.
    // void unittest_algo_lib_ParseOct1(); // atfdb.unittest:algo_lib.ParseOct1
    // void unittest_algo_lib_ParseHex1(); // atfdb.unittest:algo_lib.ParseHex1
    // void unittest_algo_lib_ParseOct3(); // atfdb.unittest:algo_lib.ParseOct3
    // void unittest_algo_lib_ParseHex2(); // atfdb.unittest:algo_lib.ParseHex2
    // void unittest_algo_lib_UnescapeC(); // atfdb.unittest:algo_lib.UnescapeC
    // void unittest_algo_lib_ParseURL1(); // atfdb.unittest:algo_lib.ParseURL1
    // void unittest_algo_lib_PerfParseNum(); // atfdb.unittest:algo_lib.PerfParseNum
    // void unittest_algo_lib_DirBeg(); // atfdb.unittest:algo_lib.DirBeg
    // void unittest_algo_lib_RemDirRecurse(); // atfdb.unittest:algo_lib.RemDirRecurse
    // void unittest_algo_lib_ReadModuleId(); // atfdb.unittest:algo_lib.ReadModuleId
    // void unittest_algo_lib_Tempfile(); // atfdb.unittest:algo_lib.Tempfile
    // void unittest_algo_lib_NextSep(); // atfdb.unittest:algo_lib.NextSep
    // void unittest_algo_lib_I32Dec3Fmt(); // atfdb.unittest:algo_lib.I32Dec3Fmt
    // void unittest_algo_lib_OrderID(); // atfdb.unittest:algo_lib.OrderID

    // DecodeNBytes and DecodeNChars take their length from the wire, so a negative length or
    // one past the bytes left is refused for every integer type a caller passes.  A refused
    // call leaves the buffer and the empty result as they were.
    // void unittest_algo_lib_DecodeNRange(); // atfdb.unittest:algo_lib.DecodeNRange

    // A varint names a value that the fixed-width accumulator may not hold, so the decoder
    // refuses it: a group shifted past the width, or whose top bits fall off, fails.
    // A varint past the width or never terminated leaves the buffer and the result zero.
    // void unittest_algo_lib_DecodeVLCLERange(); // atfdb.unittest:algo_lib.DecodeVLCLERange

    // The Dec reader refuses a string whose scaled value exceeds the field's type, and
    // reads the type's own extremes, the signed minimum included.  Digits past the scale
    // are dropped, and an unsigned field refuses a leading minus.
    // void unittest_algo_lib_DecReadRange(); // atfdb.unittest:algo_lib.DecReadRange

    // SetDoubleMaybe stores the value rounded to the nearest scaled integer, so it accepts
    // half a unit past each end of the range and refuses a value that rounds beyond it.
    // void unittest_algo_lib_DecSetDoubleRange(); // atfdb.unittest:algo_lib.DecSetDoubleRange
    // void unittest_algo_lib_IntPrice(); // atfdb.unittest:algo_lib.IntPrice
    // void unittest_algo_lib_Keyval(); // atfdb.unittest:algo_lib.Keyval
    // void unittest_algo_lib_StringToFile(); // atfdb.unittest:algo_lib.StringToFile

    // Check that a failed rename in SafeStringToFile, forced by making the target a
    // directory, reports failure and removes the mkstemp tempfile.
    // void unittest_algo_lib_SsfRenameFail(); // atfdb.unittest:algo_lib.SsfRenameFail
    // void unittest_algo_lib_U128PrintHex(); // atfdb.unittest:algo_lib.U128PrintHex
    // void unittest_algo_lib_FileToString(); // atfdb.unittest:algo_lib.FileToString
    // void unittest_algo_lib_CheckIpmask(); // atfdb.unittest:algo_lib.CheckIpmask
    // void unittest_algo_lib_TimeConstants(); // atfdb.unittest:algo_lib.TimeConstants
    // void unittest_algo_lib_Datecache(); // atfdb.unittest:algo_lib.Datecache
    // void unittest_algo_lib_Cmp(); // atfdb.unittest:algo_lib.Cmp
    // void unittest_algo_lib_SchedTime(); // atfdb.unittest:algo_lib.SchedTime
    // void unittest_algo_lib_StringSubrange(); // atfdb.unittest:algo_lib.StringSubrange
    // void unittest_algo_lib_Clipped(); // atfdb.unittest:algo_lib.Clipped
    // void unittest_algo_lib_Abs(); // atfdb.unittest:algo_lib.Abs
    // void unittest_algo_lib_PerfMinMaxAvg(); // atfdb.unittest:algo_lib.PerfMinMaxAvg
    // void unittest_algo_lib_PerfIntrinsics(); // atfdb.unittest:algo_lib.PerfIntrinsics
    // void unittest_algo_lib_PerfTruncVsFtol(); // atfdb.unittest:algo_lib.PerfTruncVsFtol
    // void unittest_algo_lib_PerfParseDouble(); // atfdb.unittest:algo_lib.PerfParseDouble
    // void unittest_algo_lib_PerfSort(); // atfdb.unittest:algo_lib.PerfSort
    // void unittest_algo_lib_Replscope(); // atfdb.unittest:algo_lib.Replscope
    // void unittest_algo_lib_ReplscopeSharedPrefix(); // atfdb.unittest:algo_lib.ReplscopeSharedPrefix
    // void unittest_algo_lib_AvlvsMap(); // atfdb.unittest:algo_lib.AvlvsMap
    // void unittest_algo_lib_Sleep(); // atfdb.unittest:algo_lib.Sleep
    // void unittest_algo_lib_strptr_Eq(); // atfdb.unittest:algo_lib.strptr_Eq
    // void unittest_algo_lib_SysEval(); // atfdb.unittest:algo_lib.SysEval
    // void unittest_algo_lib_TrimZerosRight(); // atfdb.unittest:algo_lib.TrimZerosRight
    // void unittest_algo_lib_PrintWithCommas(); // atfdb.unittest:algo_lib.PrintWithCommas
    // void unittest_algo_lib_FTruncate(); // atfdb.unittest:algo_lib.FTruncate
    // void unittest_algo_lib_GetCpuHz(); // atfdb.unittest:algo_lib.GetCpuHz
    // void unittest_algo_lib_flock(); // atfdb.unittest:algo_lib.flock
    // void unittest_algo_lib_u128(); // atfdb.unittest:algo_lib.u128
    // void unittest_algo_lib_Mmap(); // atfdb.unittest:algo_lib.Mmap

    // MountpointQ answers the same with and without a trailing separator: /dev is a mount
    // point, and a directory under temp/ is not.
    // void unittest_algo_lib_MountpointQ(); // atfdb.unittest:algo_lib.MountpointQ
    // void unittest_algo_lib_FileQ(); // atfdb.unittest:algo_lib.FileQ

    // ExportWaitStatus decomposes the raw wait status of _Exec: exit_code is the shell
    // convention (exit N is N, death by signal is 128+signal), exit_signal the signal alone.
    // void unittest_algo_lib_ExitCode(); // atfdb.unittest:algo_lib.ExitCode
    // void unittest_algo_lib_KillRecurse(); // atfdb.unittest:algo_lib.KillRecurse

    // Check that SetupHangupSignal unblocks SIGHUP for a daemon whose parent blocked it:
    // block SIGHUP, install the handler, raise the signal, and check that the flag is set.
    // void unittest_algo_lib_SetupHangupSignal(); // atfdb.unittest:algo_lib.SetupHangupSignal

    // check that all characters print from memptr, and get parsed
    // back as a string
    // void unittest_algo_lib_PrintMemptr(); // atfdb.unittest:algo_lib.PrintMemptr
    bool Smallstr150_Eq(const algo::Smallstr150 & lhs,const algo::Smallstr150 & rhs);
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_SmallstrEq(); // atfdb.unittest:algo_lib.SmallstrEq
    // void unittest_algo_lib_ReverseBits(); // atfdb.unittest:algo_lib.ReverseBits
    // void unittest_algo_lib_Zigzag(); // atfdb.unittest:algo_lib.Zigzag

    // Test that a file opened in append mode always writes at the end
    // regardless of file position
    // void unittest_algo_lib_FileAppend(); // atfdb.unittest:algo_lib.FileAppend
    // void unittest_algo_lib_Url(); // atfdb.unittest:algo_lib.Url
    // void unittest_algo_lib_Blkpool(); // atfdb.unittest:algo_lib.Blkpool

    // Block every signal, start a child through a generated _Start, and check that the
    // child reports no blocked and no ignored signal.
    // The child reads its mask from /proc on Linux, and through perl's POSIX module on
    // macOS.  The parent's mask comes back before any check.
    // void unittest_algo_lib_ResetChildSignal(); // atfdb.unittest:algo_lib.ResetChildSignal

    // Fork children and signal each one at once, and check that no child runs the parent's
    // handler:
    // 1. Install a SIGUSR1 handler that exits with code 99.
    // 2. Fork 200 children with ForkChild, each signaled as soon as the fork returns.
    // 3. Restore the old action, and check that no child exited with code 99.
    // void unittest_algo_lib_ForkChild(); // atfdb.unittest:algo_lib.ForkChild

    // Start reaper commands and ask each one's relay for a group SIGTERM at once, and check
    // that every command dies of it:
    // 1. Start `sleep 2` under a reaper through bash_Start, 50 times.
    // 2. Queue SIGTERM to the incarnation's group as soon as bash_Start returns.
    // 3. Wait for the relay, and check that each one died of SIGTERM.
    // A command dies of a SIGTERM that comes after its start returns, because it takes
    // signals before it reports its pid.
    // void unittest_algo_lib_ReaperStartSignal(); // atfdb.unittest:algo_lib.ReaperStartSignal

    // Give the advice ADVICE to every private anonymous writable mapping of this process but its
    // stack.  MADV_DONTFORK hides the heap from a child made by fork, and MADV_DOFORK shows it again.
    //
    // A process that maps its pools on huge pages has a child that copies such a page on its first
    // write, and the copy needs a free huge page at that instant.  On a host whose pool is drained,
    // the child dies of SIGBUS before it execs.  A test host rarely has a huge-page pool to drain, so
    // the test hides the heap instead.  A forked child that then reads or writes the heap dies of
    // SIGSEGV on every host.  A child that shares the parent's memory never copies a page, and runs.
    // Off Linux there is no such advice, and this does nothing.
    void AdviseHeap(int advice);

    // Start a child through ProcStart while the heap is hidden from forked children, and check that
    // it runs:
    // 1. Hide the heap (AdviseHeap).
    // 2. Start `true` through ProcStart, and show the heap again.
    // 3. Wait for it, and check that it exited 0.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_ProcStartHiddenHeap(); // atfdb.unittest:algo_lib.ProcStartHiddenHeap

    // Start a child through a generated Start while the heap is hidden from forked children, and
    // check that it runs:
    // 1. Hide the heap (AdviseHeap).
    // 2. Start `bash -c 'exit 0'` through bash_Start, and show the heap again.
    // 3. Wait for it, and check that it exited 0.
    // void unittest_algo_lib_ExecStartHiddenHeap(); // atfdb.unittest:algo_lib.ExecStartHiddenHeap

    // Spawn a child while this process is not dumpable, and check that the spawn leaves the flag as
    // this process set it:
    // 1. Read the dumpable flag, and turn dumping off.
    // 2. Start `true` through SpawnStart, and wait for it.
    // 3. Read the flag, put the old value back, and check that the flag read 0.
    // The flag belongs to the memory map, which a spawned child shares until its exec, so a child
    // that set it would set it for this process.
    // void unittest_algo_lib_SpawnDumpable(); // atfdb.unittest:algo_lib.SpawnDumpable

    // Spawn a child while this process has no descriptor left, and check that the child still runs:
    // 1. Lower the soft descriptor limit to 64, and fill every free descriptor with a close-at-exec
    // copy of stdin, so the next pipe fails with EMFILE.
    // 2. Start `true` through SpawnStart, and wait for it.
    // 3. Close the copies, put the old limit back, and check that a child was made and exited 0.
    // The parent makes a report pipe for each spawn.  A launcher that runs many commands at once can
    // sit at its limit, and a spawn that needed the pipe would then make no child at all.  The copies
    // close at the exec, so the child has descriptors to load its program with.
    // void unittest_algo_lib_SpawnFdLimit(); // atfdb.unittest:algo_lib.SpawnFdLimit

    // Spawn a program that does not exist, closing every inherited descriptor, and check that the
    // parent learns why the exec failed:
    // 1. Start /nonexistent/spawn through SpawnStart with closefd set, and wait for it.
    // 2. Check that spawn.err is ENOENT, and that the child exited with code 127.
    // The child reports through a pipe that it keeps open while it closes the other descriptors, so
    // the errno reaches the parent whether or not the child shares its memory.
    // void unittest_algo_lib_SpawnExecFail(); // atfdb.unittest:algo_lib.SpawnExecFail

    // Start a child on one CPU through spawn.coreaffinity, and check the mask the kernel gave it:
    // 1. Take the last CPU of this process's own mask, so the test runs inside any cpuset.
    // 2. Start `grep Cpus_allowed_list /proc/self/status` with coreaffinity set to that CPU and
    // stdout in a file, and wait for it; check that it exited 0 and printed that one CPU.
    // 3. Start `true` with coreaffinity set to CPU_SETSIZE, and wait for it; check that spawn.err is
    // EINVAL and that the child exited with code 127.
    // void unittest_algo_lib_SpawnCoreaffinity(); // atfdb.unittest:algo_lib.SpawnCoreaffinity

    // Start a child whose argv fills half of ARG_MAX, and check that it runs:
    // 1. Build an argv of 8-byte args, sized so that the strings and their pointers fill half of
    // ARG_MAX.  SpawnExec builds the pointer array on the child's stack.
    // 2. Start `true` with that argv through SpawnStart, and wait for it.
    // 3. Check that spawn.err is 0 and that the child exited 0.
    // void unittest_algo_lib_SpawnLongArgv(); // atfdb.unittest:algo_lib.SpawnLongArgv

    // Spawn children while a sender signals them without pause, and check that no signal runs the
    // parent's handler in a child before its exec:
    // 1. Fork a worker that leads a process group of its own and handles SIGUSR1.  The handler exits
    // with code 99 in any process but the worker.
    // 2. In the worker, fork a sender that sends SIGUSR1 to the group in a loop, and ignores it.
    // 3. In the worker, spawn two hundred children of `true` into the group through SpawnStart, and
    // wait for each.  A child shares the worker's memory and handler until it resets its signals.
    // 4. Check that no child exited with code 99, and that the sender killed at least one child,
    // so the signals reached the children.
    // void unittest_algo_lib_SpawnSignal(); // atfdb.unittest:algo_lib.SpawnSignal
    // void unittest_algo_lib_FProc(); // atfdb.unittest:algo_lib.FProc

    // Pump data through cat/tee and check that it round-trips through every amc-generated
    // _proc pipe redirect: stdin, stdout, stderr, merged stdout+stderr, and all three.
    // void unittest_algo_lib_ExecPipe(); // atfdb.unittest:algo_lib.ExecPipe

    // Check that algo_lib::_db.hz equals the kernel's exported TSC rate exactly, and that a
    // stated rate is honored only where the kernel exports none.  Equality is exact because
    // a rate derived any other way lands near the kernel's figure.
    // 1. Compare _db.hz with GetCpuHzKernel's rate (tsc_freq_khz on x86, cntfrq_el0 on ARM),
    // and skip with a note where the host exports none.
    // 2. State 2.5GHz through the variable.  Check that it is ignored where the export
    // exists and installed as written otherwise.  Restore the calibration afterwards.
    // 3. Check ConstantTscQ's three answers against written-out cpuinfo text: a constant
    // counter, a variable counter, and no flags line, which passes on non-Linux hosts.
    // void unittest_algo_lib_RequireKernelCpuHz(); // atfdb.unittest:algo_lib.RequireKernelCpuHz

    // Read the kernel state of this process and of a sleeping child, and check each:
    // 1. Read this process, and check that it reads R with no wait channel.
    // 2. Fork a child that sleeps, read it until S, and check that this takes under 5 seconds.
    // 3. Kill and reap the child, and check that its pid and pid 0 read as gone.
    // void unittest_algo_lib_ProcKernelState(); // atfdb.unittest:algo_lib.ProcKernelState

    // Check that CRC32Step agrees with the software CRC32StepSw, because every hash index and
    // store address is a CRC32Step value and builds must read each other's data.  The CRC-32C
    // of "123456789" is 0xe3069283, and every length 0 to 64 at three seeds must agree.
    // void unittest_algo_lib_Crc32cSw(); // atfdb.unittest:algo_lib.Crc32cSw

    // A retry body runs with the verbose log category off, and every exit restores it:
    // accept leaves verbose on, a nested loop leaves it off for the outer body, and a throw
    // restores it in the cursor's destructor.
    // void unittest_algo_lib_RetryMute(); // atfdb.unittest:algo_lib.RetryMute

    // Write two runs of progress dots around a logged line, and check that the log knows the
    // dot line was open after the dots and closed after the line.  Then wait in a retry loop
    // that logs on every attempt, which under -verbose prints each line apart from the dots.
    // void unittest_algo_lib_PrlogDot(); // atfdb.unittest:algo_lib.PrlogDot

    // fallocate reserves space as Linux's call does on every platform: past the end of a 64
    // MB file under FALLOC_FL_KEEP_SIZE it allocates the 1 MB named and keeps the length, and
    // a mode-0 call inside the file leaves the length alone.
    // void unittest_algo_lib_Fallocate(); // atfdb.unittest:algo_lib.Fallocate

    // Allocate 32 MB while a timer interrupts every millisecond, and check that
    // AllocateFileSpace completes:
    // 1. Install a SIGALRM handler without SA_RESTART, and arm a 1 ms interval timer.
    // 2. Call posix_fallocate on 32 MB until one answers EINTR, at most ten times.
    // 3. Allocate 32 MB of a new file with AllocateFileSpace.
    // 4. Restore the timer and handler, check that AllocateFileSpace answered 0 and the
    // file holds 32 MB of blocks.
    // Where the tmpfs takes no signals the retry is unexercised, and the log says exercised:N.
    // void unittest_algo_lib_AllocateFileSpace(); // atfdb.unittest:algo_lib.AllocateFileSpace

    // A read hook on an empty regular file is called back at once, though epoll refuses
    // the file and kqueue would never fire.
    // void unittest_algo_lib_IohookRegularFile(); // atfdb.unittest:algo_lib.IohookRegularFile

    // Resolve pairs of names through the dynamic linker and check which pairs name one
    // loaded object.  This process preloads nothing.
    // 1. Check that epoll_wait and epoll_pwait2 name one object, so the process may wait
    // with epoll_pwait2.
    // 2. Check that a name that resolves to nothing names no object with epoll_wait.
    // 3. Check that epoll_wait (libc) and a libstdc++ function name different objects.
    // 4. Check that a process waiting with epoll_pwait2 resolves the pair to one object.
    // Off Linux, check that no pair names one object.
    // void unittest_algo_lib_SameObject(); // atfdb.unittest:algo_lib.SameObject

    // Register a hook on the read end of a pipe in blocking mode, and then in non-blocking mode:
    // 1. Make a pipe, whose ends start in blocking mode.
    // 2. In a child, register a read hook on the read end.  Check that the child exits nonzero,
    // since IohookAdd stops a process that registers a blocking pipe.
    // 3. Set the read end non-blocking and register the hook here.  Check that the hook is in
    // the poll set.
    // void unittest_algo_lib_IohookBlocking(); // atfdb.unittest:algo_lib.IohookBlocking

    // Poll a registered pipe with IohookPoll, which waits for nothing:
    // 1. Make a non-blocking pipe and register a read hook on its read end.
    // 2. Poll with nothing written.  Check that it returns 0 and runs no hook.
    // 3. Write one byte and poll.  Check that it returns 1 and runs the hook once.
    // 4. Write a second byte and poll.  Check that it returns 1 and runs the hook again.
    // void unittest_algo_lib_IohookPoll(); // atfdb.unittest:algo_lib.IohookPoll

    // A process's own host pid maps to its getpid, and a reaped child maps to 0, which no
    // caller may pass to kill.
    // void unittest_algo_lib_GetLocalPid(); // atfdb.unittest:algo_lib.GetLocalPid

    // Grow a cstring-keyed Thash to 1.2M rows, and check that every row is found:
    // 1. Insert 1.2M rows keyed by 22-byte strings, timing each insert.
    // 2. Check that each row is found by its key, and delete it.
    // 3. Print the slowest insert, the most-rehashed one, the total and the mean.
    // void unittest_algo_lib_ThashRehash(); // atfdb.unittest:algo_lib.ThashRehash

    // Walk an armed mask whose steps arm and disarm others, and check which run in each pass:
    // 1. Put steps E, A, B, C and D at bits 0 to 4 of the work band, and arm A, B and C.
    // 2. Walk once.  A disarms C and arms D, and D arms E.
    // 3. Check that A, B and D ran in bit order, and E, armed below D, waits.
    // 4. Walk again, and check that E, A, B and D ran.
    // 5. Restore the mask and the five table entries.
    // void unittest_algo_lib_ArmedWalk(); // atfdb.unittest:algo_lib.ArmedWalk

    // Run a copy of atf_unit, install another file over the copy while it runs, and check that
    // GetExePath in the copy names the copy's path:
    // 1. Copy this binary to temp/atf_unit.exepath, and start the copy on this test with -arg naming
    // temp/atf_unit.exepath.out and -nofork, so it runs the test in its own process.  The copy is
    // the child; it writes a ready file, and waits for a
    // go file.
    // 2. Wait for the ready file, so the child runs the first copy.  Install a second copy over the
    // first by rename, as a build does, and write the go file.
    // 3. The child writes GetExePath to the out file and exits.  Check that the child exited 0 and
    // that the out file holds the full path of the copy, with no " (deleted)" suffix.
    // void unittest_algo_lib_ExePathReplaced(); // atfdb.unittest:algo_lib.ExePathReplaced

    // Read a quoted word that ends in a backslash, from a window into a longer
    // buffer, and check that the reader stays inside the window.
    // 1. Read "ab\ (the window ends at the backslash; a quote follows outside it).
    // 2. Check that the read fails, keeps "ab", and stops at the window's end.
    // void unittest_algo_lib_ReadCmdargTrailingEscape(); // atfdb.unittest:algo_lib.ReadCmdargTrailingEscape

    // Compile one pattern of about 100 KB in each shape whose compiled form once grew with
    // the square of its length, and check that each is valid, matches what it should, and
    // holds fewer than four states and eight arcs per pattern byte, and that the whole run
    // grows the peak resident memory by under 512 MB.  A form whose arcs, parse lists or
    // matcher front grow with the square of the length holds about 10^9 entries for these
    // patterns.
    // 1. Compile an alternation of 4000 names in sql style; check that it is valid, holds
    // the budget, matches the first and the last name, and not t1.nosuch.
    // 2. Compile 100000 a's; check that it is valid, holds the budget, matches itself, and
    // not 99999 a's.
    // 3. Compile a? 50000 times; check that it is valid, holds the budget, matches the empty
    // string and aaa, and not aab.
    // 4. Compile (a|b)* 16000 times then c; check that it is valid, holds the budget, and
    // matches abbac and not abba.
    // 5. Compile % 50000 times then b in sql style; check that it is valid, holds the budget,
    // and matches xb and not x.
    // 6. Compile a inside 2000 nested groups; check that it matches a and not b.
    // 7. Compile 2000 empty groups then a; check that it matches a and not b.
    // 8. Check that the peak resident memory grew by under 512 MB.
    // void unittest_algo_lib_RegxLongPattern(); // atfdb.unittest:algo_lib.RegxLongPattern

    // Join names into a selection with RegxAltAppend, and check that the patterns stay
    // within 64 KiB, select every name and no other, and that a term that does not compose
    // with the next alternative is refused.
    // 1. Append 3000 names t1.node-with-a-long-name-<i>.n as SQL terms; check that each
    // append returns true, and that the selection holds two patterns, each at most
    // 65536 bytes.
    // 2. Append a 5000-byte term; check that it returns true and joins the last pattern.
    // 3. Compile each pattern as it stands and wrapped in one group; check that each is
    // valid, that every name and the 5000-byte term match one of them, and that
    // t1.nosuch matches none.
    // 4. Append a term of 70000 bytes; check that it returns false.
    // 5. Append each of a)|(b, valid only wrapped in one group, and [a, a( and a\, each of
    // which leaves a class, group or escape open for the next term, to the selection and
    // to an empty one; check that each append returns false, names
    // algo_lib.regx_alt_term, and leaves its selection as it was.
    // void unittest_algo_lib_RegxAltAppend(); // atfdb.unittest:algo_lib.RegxAltAppend

    // Print CPU lists as the kernel's hex mask, and join two lists, and check the text:
    // 1. Check that an empty list prints 0, 0-1 prints 00000003, 31 prints 80000000, 32
    // prints 00000001,00000000, and 0-1,14-15,24-63 prints ffffffff,ff00c003: one
    // group per 32 CPUs, the highest first.
    // 2. Join 0-3,8 with 2-5 into a third list, then into the first, and check that each
    // reads 0-5,8.
    // void unittest_algo_lib_CpuMask(); // atfdb.unittest:algo_lib.CpuMask

    // Search the PATH for a name that the current directory, the top of the tree, holds too,
    // and check that the search finds the PATH directory's file and answers empty on a miss:
    // 1. Make temp/atf_unit.pathsearch holding a file named AGENTS.md.
    // 2. Set the PATH to that directory alone, and check that PathSearch of AGENTS.md
    // names the directory's file.
    // 3. Check that PathSearch of a name no PATH directory holds is empty.
    // 4. Check that ResolveExecFname still takes the current directory's AGENTS.md first.
    // 5. Restore the PATH.
    // void unittest_algo_lib_PathSearch(); // atfdb.unittest:algo_lib.PathSearch

    // -------------------------------------------------------------------
    // cpp/atf_unit/algo_txttbl.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_Txttbl(); // atfdb.unittest:algo_lib.Txttbl

    // -------------------------------------------------------------------
    // cpp/atf_unit/bash.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_PrintBash(); // atfdb.unittest:algo_lib.PrintBash

    // Quote values with strptr_PrintSh and check that /bin/sh reads them back.
    // 1. Check that a quote-safe value prints bare, and that the empty value, a
    // path with + and a value with a single quote print in single quotes.
    // 2. For each value, run printf %s on the quoted word under /bin/sh; check that
    // the output is the value.
    // void unittest_algo_lib_PrintSh(); // atfdb.unittest:algo_lib.PrintSh

    // -------------------------------------------------------------------
    // cpp/atf_unit/charset.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_Charset(); // atfdb.unittest:algo_lib.Charset

    // -------------------------------------------------------------------
    // cpp/atf_unit/decimal.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_Decimal(); // atfdb.unittest:algo_lib.Decimal

    // -------------------------------------------------------------------
    // cpp/atf_unit/lib_cred.cpp
    //

    // Read tokens and credentials from files under a home directory that holds no
    // credd socket, so every read falls through to the file:
    // 1. Point HOME at temp/atf_unit/lib_cred; check that GetTokenPath names
    // .ssh/<token>_token under it, and that GetTokenSourceCmd spells $HOME.
    // 2. Write a token file of the current form; check that GetTokenValue returns
    // its CLOUDFLARE_API_TOKEN.  Write one of the older form; check that it
    // returns its BEARER.
    // 3. Check that EvalVar returns the value a fragment exports, and an empty
    // string for a variable that it does not assign.  Export that variable in
    // this process, and check that EvalVar still returns an empty string.
    // 4. Check that FetchFile reads the file, and that with no file it returns
    // false and names lib_cred.nocred.
    // 5. Check that GetCurlConfigStr escapes a quote and a backslash.
    // 6. Restore HOME.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_lib_cred_Token(); // atfdb.unittest:lib_cred.Token

    // -------------------------------------------------------------------
    // cpp/atf_unit/lib_crypto.cpp
    //

    // Hash "abc" under each hash and check the published values, then hash a file.
    // 1. Check that sha256, sha1 and md5 of "abc" are the FIPS 180 and RFC 1321 values.
    // 2. Check that sha512 of "abc" starts with its FIPS 180 value and is 64 bytes.
    // 3. Check that an unknown hash, or a name in the wrong case, answers false and appends nothing.
    // 4. Check that DigestFile of a file holding "abc" gives the sha256 of step 1.
    // 5. Check that DigestFile of a missing file answers false and appends nothing.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_lib_crypto_Digest(); // atfdb.unittest:lib_crypto.Digest

    // Derive keys with HMAC, PBKDF2 and scrypt and check the published vectors.
    // 1. Check that HMAC-SHA-256 gives RFC 4231 test case 2.
    // 2. Check that PBKDF2-HMAC-SHA-256 of password and salt at one round gives its published value.
    // 3. Check that Pbkdf2 refuses zero rounds, with OUT empty, and an unknown hash.
    // 4. Check that scrypt with an empty password and salt, N 16, r 1, p 1 gives RFC 7914's first vector.
    // void unittest_lib_crypto_Hmac(); // atfdb.unittest:lib_crypto.Hmac

    // Seal a text with AES-256-GCM, open it, and open values that must fail.
    // 1. Check that the sealed value is nonce, ciphertext and tag long and opens to the text.
    // 2. Check that a changed ciphertext byte opens to false, with OUT empty.
    // 3. Check that a key of another value or length, and a value shorter than nonce and tag, open to false.
    // 4. Check that a seal under a short key answers false, with OUT empty.
    // void unittest_lib_crypto_AesGcm(); // atfdb.unittest:lib_crypto.AesGcm

    // Compare strings with SameQ.
    // 1. Check that equal strings, and two empty strings, are the same.
    // 2. Check that strings of one length that differ in the first or the last byte differ.
    // 3. Check that a string and its prefix differ, in either order.
    // void unittest_lib_crypto_SameQ(); // atfdb.unittest:lib_crypto.SameQ

    // Encrypt with raw RSA and sign with RS256, and check values from other tools.
    // 1. Check that RsaRaw of "hi", zero-padded to a 32-bit modulus, gives Python's pow.
    // 2. Check that RsaRaw refuses a text longer than the modulus and a modulus of bad hex, with OUT empty.
    // 3. Check that SignRs256 of "header.claims" under test/crt/rs256.key, a 1024-bit key made
    // for this test alone, gives the signature openssl dgst -sha256 -sign gave.
    // 4. Check that SignRs256 refuses a PEM with no key, with OUT empty and the reason in ERR.
    // 5. Check that SignRs256 refuses test/crt/rs256enc.key, the same key under a
    // passphrase, as no key, with no prompt, since a prompt blocks an unattended caller.
    // 6. Check that SignRs256 refuses test/crt/ec256.key, a P-256 key, as other than RSA.
    // void unittest_lib_crypto_Rsa(); // atfdb.unittest:lib_crypto.Rsa

    // -------------------------------------------------------------------
    // cpp/atf_unit/lib_exec.cpp
    //

    // Run a command through lib_exec while the heap is hidden from forked children, and check that it
    // runs:
    // 1. Hide the heap (atf_unit::AdviseHeap).
    // 2. Run `true` through SyscmdExecute, and show the heap again.
    // 3. Check that the command succeeded.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_lib_exec_HiddenHeap(); // atfdb.unittest:lib_exec.HiddenHeap

    // Run ten commands that each wait for all ten to start, and check that lib_exec runs them at once:
    // 1. Allow ten jobs, and give the commands one directory to mark their start in.
    // 2. Have each command mark its start, and wait until ten marks are in the directory.
    // 3. Check that every command succeeds.
    // A lib_exec that ran fewer at once leaves the commands waiting until maxtime ends them.
    // void unittest_lib_exec_Parallel1(); // atfdb.unittest:lib_exec.Parallel1
    // void unittest_lib_exec_TooManyFds(); // atfdb.unittest:lib_exec.TooManyFds
    // void unittest_lib_exec_Timeout(); // atfdb.unittest:lib_exec.Timeout
    // void unittest_lib_exec_Dependency(); // atfdb.unittest:lib_exec.Dependency

    // Check that amc-generated _ToArgv forwards -debug to subprocess argv one level lower,
    // as -verbose is forwarded.  Reference: amc::tfunc_Exec_ToArgv in cpp/amc/exec.cpp.
    // void unittest_lib_exec_DebugForward(); // atfdb.unittest:lib_exec.DebugForward

    // Check that amc-generated _ToArgv picks -name:value or -name value by whether the
    // command has a ccmdline: acr_ed has one, bash does not.  Both forms pass this process's
    // -trace on to acr_ed and not to bash.
    // void unittest_lib_exec_ExecToArgvSyntax(); // atfdb.unittest:lib_exec.ExecToArgvSyntax
    // void unittest_lib_exec_PtyIn(); // atfdb.unittest:lib_exec.PtyIn

    // -------------------------------------------------------------------
    // cpp/atf_unit/lib_http.cpp -- Unit tests for lib_http
    //

    // Measure heads that end in each way RFC 7230 3.5 admits, and heads that have
    // not fully arrived, and check each length.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_lib_http_MsgLen(); // atfdb.unittest:lib_http.MsgLen

    // Measure a 1 MB head fed one byte at a time, and check that the scan resumes
    // where the last read stopped:
    // 1. Feed a request line and one 1 MB header a byte at a time.
    // 2. Check that only the last byte completes the head.
    // 3. Check that the scan position returns to 0 once the head is found.
    // Rescanning from byte 0 on each call takes ~10^12 steps here and times out.
    // void unittest_lib_http_TrickleCost(); // atfdb.unittest:lib_http.TrickleCost

    // Decode requests that repeat a header, and check that a repeated list header
    // is joined with a comma, a repeated framing or identity header is refused, and
    // a repeat of another single-valued header keeps the first value.
    // void unittest_lib_http_DuplicateHeader(); // atfdb.unittest:lib_http.DuplicateHeader

    // Read requests from a socket pair, and check that a whole request is taken with its body,
    // and that a body the head states but the client never sends ends at the limit, a body
    // over the cap is refused at once, and a peer that closes before the body is whole is
    // refused rather than answered with a short body.
    // void unittest_lib_http_ReadRequest(); // atfdb.unittest:lib_http.ReadRequest

    // Check that QueryVal decodes a parameter, answers a repeated one with its first non-empty
    // value, and answers empty for a name the query does not carry.
    // void unittest_lib_http_QueryVal(); // atfdb.unittest:lib_http.QueryVal

    // Set every string field of a response, one at a time, to a value carrying CR LF and a
    // header of its own, and check that no encoded head carries that header.
    // 1. For each field id, set the field to the value; skip an id the response lacks.
    // 2. Encode the response; check that its head holds no X-Evil line.
    // 3. Add an extension header with CR LF in its value; check the same.
    // 4. Encode a Location with no control byte; check that it still goes out.
    // void unittest_lib_http_HeaderInject(); // atfdb.unittest:lib_http.HeaderInject

    // -------------------------------------------------------------------
    // cpp/atf_unit/lib_json.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_lib_json_Empty(); // atfdb.unittest:lib_json.Empty
    // void unittest_lib_json_TokenNull(); // atfdb.unittest:lib_json.TokenNull
    // void unittest_lib_json_TokenFalse(); // atfdb.unittest:lib_json.TokenFalse
    // void unittest_lib_json_TokenTrue(); // atfdb.unittest:lib_json.TokenTrue
    // void unittest_lib_json_SimpleNumber(); // atfdb.unittest:lib_json.SimpleNumber
    // void unittest_lib_json_SimpleString(); // atfdb.unittest:lib_json.SimpleString
    // void unittest_lib_json_EmptyArray(); // atfdb.unittest:lib_json.EmptyArray
    // void unittest_lib_json_Emptyobject(); // atfdb.unittest:lib_json.Emptyobject
    // void unittest_lib_json_SecString(); // atfdb.unittest:lib_json.SecString
    // void unittest_lib_json_NumberZero(); // atfdb.unittest:lib_json.NumberZero
    // void unittest_lib_json_NumberManyDigits(); // atfdb.unittest:lib_json.NumberManyDigits
    // void unittest_lib_json_NumberDecimal(); // atfdb.unittest:lib_json.NumberDecimal
    // void unittest_lib_json_NumberExponent1(); // atfdb.unittest:lib_json.NumberExponent1
    // void unittest_lib_json_NumberExponent2(); // atfdb.unittest:lib_json.NumberExponent2
    // void unittest_lib_json_NumberCombined1(); // atfdb.unittest:lib_json.NumberCombined1
    // void unittest_lib_json_NumberCombined2(); // atfdb.unittest:lib_json.NumberCombined2
    // void unittest_lib_json_StringEmpty(); // atfdb.unittest:lib_json.StringEmpty
    // void unittest_lib_json_StringWithEscapes(); // atfdb.unittest:lib_json.StringWithEscapes
    // void unittest_lib_json_ObjFieldTokenNull(); // atfdb.unittest:lib_json.ObjFieldTokenNull
    // void unittest_lib_json_ObjFieldTokenFalse(); // atfdb.unittest:lib_json.ObjFieldTokenFalse
    // void unittest_lib_json_ObjFieldTokenTrue(); // atfdb.unittest:lib_json.ObjFieldTokenTrue
    // void unittest_lib_json_ObjFieldSimpleNumber(); // atfdb.unittest:lib_json.ObjFieldSimpleNumber
    // void unittest_lib_json_ObjFieldSimpleString(); // atfdb.unittest:lib_json.ObjFieldSimpleString
    // void unittest_lib_json_ObjFieldEmptyArray(); // atfdb.unittest:lib_json.ObjFieldEmptyArray
    // void unittest_lib_json_ObjFieldEmptyObject(); // atfdb.unittest:lib_json.ObjFieldEmptyObject
    // void unittest_lib_json_ObjFieldAll(); // atfdb.unittest:lib_json.ObjFieldAll
    // void unittest_lib_json_ArrayTokenNull(); // atfdb.unittest:lib_json.ArrayTokenNull
    // void unittest_lib_json_ArrayTokenFalse(); // atfdb.unittest:lib_json.ArrayTokenFalse
    // void unittest_lib_json_ArrayTokenTrue(); // atfdb.unittest:lib_json.ArrayTokenTrue
    // void unittest_lib_json_ArraySimpleNumber(); // atfdb.unittest:lib_json.ArraySimpleNumber
    // void unittest_lib_json_ArraySimpleString(); // atfdb.unittest:lib_json.ArraySimpleString
    // void unittest_lib_json_ArrayEmptyArray(); // atfdb.unittest:lib_json.ArrayEmptyArray
    // void unittest_lib_json_ArrayEmptyObject(); // atfdb.unittest:lib_json.ArrayEmptyObject
    // void unittest_lib_json_ArrayAll(); // atfdb.unittest:lib_json.ArrayAll
    // void unittest_lib_json_Typical(); // atfdb.unittest:lib_json.Typical
    // void unittest_lib_json_CtrlCharEscape(); // atfdb.unittest:lib_json.CtrlCharEscape

    // Serialize a string holding a stray continuation byte, a valid two-byte sequence and a
    // truncated one, and check that the valid sequence is copied, each bad byte becomes
    // U+FFFD, and the result parses back.
    // void unittest_lib_json_InvalidUtf8(); // atfdb.unittest:lib_json.InvalidUtf8
    // void unittest_lib_json_ErrorBadToken1(); // atfdb.unittest:lib_json.ErrorBadToken1
    // void unittest_lib_json_ErrorBadToken2(); // atfdb.unittest:lib_json.ErrorBadToken2
    // void unittest_lib_json_ErrorBadNumber(); // atfdb.unittest:lib_json.ErrorBadNumber
    // void unittest_lib_json_ErrorBadString1(); // atfdb.unittest:lib_json.ErrorBadString1
    // void unittest_lib_json_ErrorBadString2(); // atfdb.unittest:lib_json.ErrorBadString2
    // void unittest_lib_json_ErrorBadString3(); // atfdb.unittest:lib_json.ErrorBadString3
    // void unittest_lib_json_ErrorBadUString1(); // atfdb.unittest:lib_json.ErrorBadUString1
    // void unittest_lib_json_ErrorBadUString2(); // atfdb.unittest:lib_json.ErrorBadUString2
    // void unittest_lib_json_ErrorBadUString3(); // atfdb.unittest:lib_json.ErrorBadUString3
    // void unittest_lib_json_ErrorBadUString4(); // atfdb.unittest:lib_json.ErrorBadUString4
    // void unittest_lib_json_ErrorBadUString5(); // atfdb.unittest:lib_json.ErrorBadUString5
    // void unittest_lib_json_ErrorBadUString6(); // atfdb.unittest:lib_json.ErrorBadUString6
    // void unittest_lib_json_ErrorBadUString7(); // atfdb.unittest:lib_json.ErrorBadUString7
    // void unittest_lib_json_ErrorBrMismatch1(); // atfdb.unittest:lib_json.ErrorBrMismatch1
    // void unittest_lib_json_ErrorBrMismatch2(); // atfdb.unittest:lib_json.ErrorBrMismatch2
    // void unittest_lib_json_ErrorBrMismatch3(); // atfdb.unittest:lib_json.ErrorBrMismatch3
    // void unittest_lib_json_ErrorBrMismatch4(); // atfdb.unittest:lib_json.ErrorBrMismatch4
    // void unittest_lib_json_ErrorBrMismatch5(); // atfdb.unittest:lib_json.ErrorBrMismatch5
    // void unittest_lib_json_ErrorBrMismatch6(); // atfdb.unittest:lib_json.ErrorBrMismatch6
    // void unittest_lib_json_ErrorBrMismatch7(); // atfdb.unittest:lib_json.ErrorBrMismatch7
    // void unittest_lib_json_ErrorBrMismatch8(); // atfdb.unittest:lib_json.ErrorBrMismatch8
    // void unittest_lib_json_ErrorBrMismatch9(); // atfdb.unittest:lib_json.ErrorBrMismatch9
    // void unittest_lib_json_ErrorBrMismatch10(); // atfdb.unittest:lib_json.ErrorBrMismatch10
    // void unittest_lib_json_ErrorBrMismatch11(); // atfdb.unittest:lib_json.ErrorBrMismatch11
    // void unittest_lib_json_ErrorBrMismatch12(); // atfdb.unittest:lib_json.ErrorBrMismatch12
    // void unittest_lib_json_ErrorBrMismatch13(); // atfdb.unittest:lib_json.ErrorBrMismatch13
    // void unittest_lib_json_ErrorBrMismatch14(); // atfdb.unittest:lib_json.ErrorBrMismatch14
    // void unittest_lib_json_ErrorArrayComma1(); // atfdb.unittest:lib_json.ErrorArrayComma1
    // void unittest_lib_json_ErrorArrayComma2(); // atfdb.unittest:lib_json.ErrorArrayComma2
    // void unittest_lib_json_ErrorArrayComma3(); // atfdb.unittest:lib_json.ErrorArrayComma3
    // void unittest_lib_json_ErrorArrayComma4(); // atfdb.unittest:lib_json.ErrorArrayComma4
    // void unittest_lib_json_ErrorObjectComma1(); // atfdb.unittest:lib_json.ErrorObjectComma1
    // void unittest_lib_json_ErrorObjectComma2(); // atfdb.unittest:lib_json.ErrorObjectComma2
    // void unittest_lib_json_ErrorObjectComma3(); // atfdb.unittest:lib_json.ErrorObjectComma3
    // void unittest_lib_json_ErrorObjectComma4(); // atfdb.unittest:lib_json.ErrorObjectComma4
    // void unittest_lib_json_ErrorBareComma(); // atfdb.unittest:lib_json.ErrorBareComma
    // void unittest_lib_json_ErrorBareValuesWithComma(); // atfdb.unittest:lib_json.ErrorBareValuesWithComma
    // void unittest_lib_json_ErrorObjectNoValue(); // atfdb.unittest:lib_json.ErrorObjectNoValue
    // void unittest_lib_json_ErrorObjectColon1(); // atfdb.unittest:lib_json.ErrorObjectColon1
    // void unittest_lib_json_ErrorObjectColon2(); // atfdb.unittest:lib_json.ErrorObjectColon2
    // void unittest_lib_json_ErrorObjectColon3(); // atfdb.unittest:lib_json.ErrorObjectColon3
    // void unittest_lib_json_ErrorObjectColon4(); // atfdb.unittest:lib_json.ErrorObjectColon4
    // void unittest_lib_json_ErrorObjectColon5(); // atfdb.unittest:lib_json.ErrorObjectColon5
    // void unittest_lib_json_ErrorBareColon(); // atfdb.unittest:lib_json.ErrorBareColon
    // void unittest_lib_json_ErrorArrayColon(); // atfdb.unittest:lib_json.ErrorArrayColon
    // void unittest_lib_json_ErrorBareValuesWithColon(); // atfdb.unittest:lib_json.ErrorBareValuesWithColon
    // void unittest_lib_json_ErrorObjectDupField(); // atfdb.unittest:lib_json.ErrorObjectDupField
    // void unittest_lib_json_FmtJson_u64_0(); // atfdb.unittest:lib_json.FmtJson_u64_0
    // void unittest_lib_json_FmtJson_u64_max(); // atfdb.unittest:lib_json.FmtJson_u64_max
    // void unittest_lib_json_FmtJson_u32_0(); // atfdb.unittest:lib_json.FmtJson_u32_0
    // void unittest_lib_json_FmtJson_u32_max(); // atfdb.unittest:lib_json.FmtJson_u32_max
    // void unittest_lib_json_FmtJson_u16_0(); // atfdb.unittest:lib_json.FmtJson_u16_0
    // void unittest_lib_json_FmtJson_u16_max(); // atfdb.unittest:lib_json.FmtJson_u16_max
    // void unittest_lib_json_FmtJson_u8_0(); // atfdb.unittest:lib_json.FmtJson_u8_0
    // void unittest_lib_json_FmtJson_u8_max(); // atfdb.unittest:lib_json.FmtJson_u8_max
    // void unittest_lib_json_FmtJson_i64_min(); // atfdb.unittest:lib_json.FmtJson_i64_min
    // void unittest_lib_json_FmtJson_i64_max(); // atfdb.unittest:lib_json.FmtJson_i64_max
    // void unittest_lib_json_FmtJson_i32_min(); // atfdb.unittest:lib_json.FmtJson_i32_min
    // void unittest_lib_json_FmtJson_i32_max(); // atfdb.unittest:lib_json.FmtJson_i32_max
    // void unittest_lib_json_FmtJson_i16_min(); // atfdb.unittest:lib_json.FmtJson_i16_min
    // void unittest_lib_json_FmtJson_i16_max(); // atfdb.unittest:lib_json.FmtJson_i16_max
    // void unittest_lib_json_FmtJson_i8_min(); // atfdb.unittest:lib_json.FmtJson_i8_min
    // void unittest_lib_json_FmtJson_i8_max(); // atfdb.unittest:lib_json.FmtJson_i8_max
    // void unittest_lib_json_FmtJson_double_prec(); // atfdb.unittest:lib_json.FmtJson_double_prec
    // void unittest_lib_json_FmtJson_float_prec(); // atfdb.unittest:lib_json.FmtJson_float_prec
    // void unittest_lib_json_FmtJson_bool_true(); // atfdb.unittest:lib_json.FmtJson_bool_true
    // void unittest_lib_json_FmtJson_bool_false(); // atfdb.unittest:lib_json.FmtJson_bool_false
    // void unittest_lib_json_FmtJson_char(); // atfdb.unittest:lib_json.FmtJson_char
    // void unittest_lib_json_FmtJson_TypeA(); // atfdb.unittest:lib_json.FmtJson_TypeA

    // A record standing on a single array field prints as that array, and each element is a
    // string, because Smallstr20 has no Json cfmt and prints through Print.
    // void unittest_lib_json_FmtJson_Ary(); // atfdb.unittest:lib_json.FmtJson_Ary
    // void unittest_lib_json_FmtJson_Object(); // atfdb.unittest:lib_json.FmtJson_Object

    // Parse an object whose nested object repeats a field name, and check that the
    // parser refuses it.
    // 1. Parse {"o":{"k":1,"k":[1,2],"j":3},"z":2}; check that the parse fails.
    // void unittest_lib_json_ErrorNestedDupField(); // atfdb.unittest:lib_json.ErrorNestedDupField

    // Parse arrays nested to the node depth limit and one level past it.
    // 1. Parse 512 nested arrays; check that the parse succeeds.
    // 2. Parse 513 nested arrays; check that the parse fails.
    // 3. Parse 300K open brackets; check that the parse fails and the parser frees its tree.
    // void unittest_lib_json_NestingLimit(); // atfdb.unittest:lib_json.NestingLimit

    // Build a 1M-deep tree of arrays with the node builder, and delete its root.
    // 1. Build the chain; check that the deepest node has depth 1M.
    // 2. Delete the root; check that the process lives on.
    // void unittest_lib_json_DeepTreeDelete(); // atfdb.unittest:lib_json.DeepTreeDelete

    // Build the maps of a tool's -tfwant and -tfread with AddMapValue, and compare
    // them with GetMapDrift.
    // 1. Add a key twice with one value; check that the map holds it once and the
    // exit code stays 0.
    // 2. Add a key a second time with another value; check that the map keeps the
    // first value and the exit code is 1.
    // 3. Build a read that agrees on one key, differs on one, lacks one and holds
    // one more; check that the drift names the last three, in that order.
    // void unittest_lib_json_MapDrift(); // atfdb.unittest:lib_json.MapDrift

    // -------------------------------------------------------------------
    // cpp/atf_unit/lib_llm.cpp
    //

    // Run two turns of a session on the stub claude, and check what each turn ran and read:
    // 1. Point HOME at temp/atf_unit/lib_llm, whose .claude/settings.json routes Claude Code
    // to a proxy at http://127.0.0.1:9 and holds an async Stop hook that records its input and
    // a blocking one, and create a session on model opus that runs the
    // stub.  Check that the session's id is a uuid the index finds.
    // 2. Ask one turn with no schema.  Check that it answered `turn0`, ran with
    // `--session-id <id>`, carried the proxy url in its --settings env, the async hook
    // alone in its --settings hooks, and the session's mark in its environment.  Check that
    // the async Stop hook ran after the turn with the session id and transcript path, and
    // the blocking one did not.
    // 3. Give the session settings that name another url, and ask a turn with a schema.  Check
    // that it ran with `--resume <id>` and that url only, and that the answer is the
    // structured_output.
    // 4. Check that the totals are those of the last answer, counted once: two turns, half a
    // dollar, the tokens of both models of both turns, and the models with the session's
    // own first.
    // 5. Have the stub answer as claude does when logged out, and ask a turn.  Check that the
    // session reads the answer as an error the API refused, though its subtype is success,
    // and that the answer, which names no cost, leaves the totals as they were.
    // 6. Ask a turn while the process limit makes the fork fail.  Check that the turn returns at
    // once and leaves no pid behind, and that the next turn, with the limit restored, answers.
    // 7. Delete the session and restore HOME.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_lib_llm_Eval(); // atfdb.unittest:lib_llm.Eval

    // -------------------------------------------------------------------
    // cpp/atf_unit/lib_prefix.cpp -- Unit tests of lib_prefix: segments, refs and prefixes
    //

    // Write segments, write one again, and read each back:
    // 1. Make the store of MakeStore.
    // 2. Write turn b again, and check that its id is the same.
    // 3. Write a root with the body of turn b and b's parent, and check that its
    // id differs from b's.
    // 4. Read r and b, and check that r's type is root, with no parent, and its
    // system prompt; and that b's type is turn, with parent a, model m1 and two
    // messages.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_lib_prefix_PutGet(); // atfdb.unittest:lib_prefix.PutGet

    // Name segments by refs, ids, id prefixes and parent steps:
    // 1. Make the store of MakeStore, and write the turn d, whose parent is c.
    // Move ref x/demo to d.
    // 2. Check that x/demo reads d, and that a name with ^ or .. is no ref name.
    // 3. Check that x/demo, x/demo^0, x/demo^, x/demo~2 and x/demo~3 resolve to
    // d, d, c, a and r, and that x/demo^2 is refused, since a segment has one
    // parent, as are a ^ and a ~ count past 4294967295.
    // 4. Check that the full id of a and its first eight digits resolve to a.
    // void unittest_lib_prefix_Resolve(); // atfdb.unittest:lib_prefix.Resolve

    // Build the context of a turn, and find segments by prefix key:
    // 1. Make the store of MakeStore.
    // 2. Build the context of c.  Check that the root is r, that the root fields
    // are r's system prompt, and that the messages are a's, then c's, each
    // followed by a comma.
    // 3. Check that the prefix key of r reads r, and the key of r with u1 and a1
    // reads a.  Check that a key nobody wrote reads empty.
    // void unittest_lib_prefix_Prefix(); // atfdb.unittest:lib_prefix.Prefix

    // Pick segments with expressions, in memory and stored, and refuse the bad
    // ones:
    // 1. Make the store of MakeStore, and move ref x/c to c.
    // 2. Check that an empty expression names no segment, and that x/c names c.
    // 3. Resolve b+x/c without storing.  Check that it names a copy whose file is
    // missing, of type turn, with parent b and from c, and that its context is
    // a's, b's, then c's messages.
    // 4. Resolve b+x/c twice with storing.  Check that both give the copy's id,
    // and that its file exists.
    // 5. Resolve b+x/c+x/c.  Check that its parent is the copy of step 3, and
    // that its context ends with c's messages twice.
    // 6. Resolve b+r..x/c, a range operand.  Check that its context is a's and
    // b's messages, then a's and c's, the range picked oldest first.
    // 7. Write a file that holds goal, and resolve b+@file.  Check that the copy
    // is of type text, with parent b, that its from is a text segment with no
    // parent, and that its context ends with goal as one user message.
    // 8. Check that picking the root, b+r or b+..x/c, is refused, and that a
    // range as the first operand, an empty operand, and a ref name with + or a
    // leading @ are each refused.
    // 9. Check that nil, nil+nil, nil^0 and the full id of nil name nil, whose
    // name is nil and whose segment has no parent and no context; that the
    // range x/c..nil names no segment; that x/c+nil names c; and that nil^,
    // an id prefix of zeros, and a ref named nil are refused.
    // 10. Resolve nil+x/c with storing.  Check that it names a copy of c with no
    // parent and from c, whose context is c's messages alone, and that no
    // segment file and no parent index line holds the id of nil.
    // 11. Move ref x/u to nil, an unborn branch.  Check that x/u names nil and
    // that x/u+x/c names the copy of step 10.
    // void unittest_lib_prefix_Expr(); // atfdb.unittest:lib_prefix.Expr

    // Read a segment that an older llt wrote with two parents:
    // 1. Make the store of MakeStore, and write the file of a segment d whose
    // parents are b and c, as an older llt's join wrote it.  Move ref x/d to d.
    // 2. Check that d's parent reads as b, that x/d^ names b, and that x/d^2 is
    // refused.
    // 3. Check that d's context is a's, b's, then d's own messages, c ignored, and
    // that b's name is x/d~1.
    // void unittest_lib_prefix_Legacy(); // atfdb.unittest:lib_prefix.Legacy

    // Build the parent index as segments are written, heal a lost one, and write
    // it again from the segments:
    // 1. Make the store of MakeStore.  Check that index/parent holds one line per
    // segment, in the order of the writes: r alone, then a r, b a and c a.
    // 2. Build the copy of c onto b in memory.  Check that its parent is b and
    // that the index holds no line for it.
    // 3. Remove the index folder and open the repo again.  Check that the parent
    // of c is a, and that the index now holds c's line alone.
    // 4. Write the index again from the segments, and open the repo again.  Check
    // that the index holds four lines and gives each segment its parent.
    // void unittest_lib_prefix_Index(); // atfdb.unittest:lib_prefix.Index

    // Write a snapshot segment on a turn, and write its index again from the
    // segments:
    // 1. Make the store of MakeStore, and write a snapshot whose parent is b,
    // with commit C and dir D.
    // 2. Check that the snapshot's type is snapshot, its parent b, and that it
    // names C and D; that index/snapshot holds the line `b <snapshot>`; and
    // that the snapshot's context is b's.
    // 3. Remove the index folder and write the indexes again.  Check that
    // index/snapshot holds the same line.
    // void unittest_lib_prefix_Snapshot(); // atfdb.unittest:lib_prefix.Snapshot

    // Name refs and segments by their short forms, among folders whose names
    // share long prefixes:
    // 1. Make a store, and set refs a/1234567890abcdef, a/1234567890abXXXX,
    // a/12345678901, a/123456789012, b/1234567890abcdef, c/123456789,
    // x/1111111111aaaa/zzzzzzzzzzzz1 and x/1111111111bbbb/zzzzzzzzzzzz1 to the
    // root.
    // 2. Check the short form of each ref: a component is cut past the
    // characters it shares with a sibling, never below 8, and only when the cut
    // and the % are shorter; a name that starts a sibling's stays whole; b's
    // component is cut to 8, since it has no sibling.  Check that RefPatternQ
    // matches each short form with its own ref alone.
    // 3. Set ref a/1234567890abXYYY.  Check that a/1234567890abXXXX is now cut
    // past abXX, where it was cut past abX, so a ref write rebuilds the index.
    // 4. Check that the root's short id is 8 characters and a %, and that nil's
    // short form is nil.
    // void unittest_lib_prefix_ShortName(); // atfdb.unittest:lib_prefix.ShortName

    // -------------------------------------------------------------------
    // cpp/atf_unit/lib_rl.cpp
    //

    // Tab inserts what every candidate agrees on.  One candidate completes the word, and
    // several advance as far as they are alike.  An empty answer inserts nothing, which
    // keeps a mistyped verb on the line.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_lib_rl_CommonVerbPrefix(); // atfdb.unittest:lib_rl.CommonVerbPrefix

    // A name that needs quotes completes as a plain one does:
    // 1. Check that a unique plain entry completes with a blank, and a directory without one.
    // 2. Check that a directory whose name holds a blank completes quoted, its quote left open for
    // the name typed next, and that the next Tab reads the open word back as the directory
    // (LastWord).
    // 3. Check that two entries sharing a blank complete their shared prefix as one open word,
    // which the next Tab reads back whole.
    // 4. Check that a plain and a quoted candidate still advance by their shared prefix.
    // void unittest_lib_rl_ComplQuoted(); // atfdb.unittest:lib_rl.ComplQuoted

    // A completed name lands as one word, and a line shows its control bytes:
    // 1. Check that a plain name stays as it is, a '|' or '%' in it included, and that names holding
    // a blank (one of them a regx with '|' and '%'), a bracket, a quote, a backslash, a '#', a ':' or a
    // control byte come back quoted, and that each
    // quoted name reads back as one word of the command tokenizer (algo::CmdlineToArgv) and of the
    // tuple reader (algo::Tuple_ReadStrptr), which reads a command's at and verb.
    // 2. Check that the shown line carries each control byte in caret notation.
    // 3. Check that the candidate list a second Tab prints carries an entry name's control bytes in
    // caret notation, its columns padded by the width shown.
    // void unittest_lib_rl_CandWord(); // atfdb.unittest:lib_rl.CandWord

    // A path completion offers an entry of the cwd that starts with a dash as ./<entry>:
    // 1. Check that the cwd's entries -r and -del become ./-r and ./-del, and that ./-r reads back
    // from a command line as a word a verb takes for no option.
    // 2. Check that an entry below a named directory, and a plain cwd entry, keep their spelling.
    // void unittest_lib_rl_PathCand(); // atfdb.unittest:lib_rl.PathCand

    // Split a line being edited into the word being typed and, for a path, the directory
    // and the name.
    // void unittest_lib_rl_Word(); // atfdb.unittest:lib_rl.Word

    // The app names the history file, and it sits in the user's home.
    // void unittest_lib_rl_HistoryFile(); // atfdb.unittest:lib_rl.HistoryFile

    // The editor's keys follow the emacs bindings: motion by character and word, kill
    // and yank, deletion over a multi-byte character, and the escape sequences for the
    // arrows, Home, End and Delete.
    // void unittest_lib_rl_EditKey(); // atfdb.unittest:lib_rl.EditKey

    // ^P and ^N walk history and return to the line being typed.  ^R searches history
    // backward; ^G restores the line the search began with; Enter accepts the match.
    // void unittest_lib_rl_EditHistory(); // atfdb.unittest:lib_rl.EditHistory

    // Complete a quoted name across Tabs, and inside a closed quoted word:
    // 1. Type `ls /public/my` and Tab, and check that the line reads `ls "/public/my dir/`, its quote
    // open.
    // 2. Type `or` and Tab, and check that the typed text completes `"/public/my dir/orders" `.
    // 3. On `ls "/public/my d"` with the cursor before the closing quote, Tab, and check that the
    // line holds one word, `ls "/public/my dir/`.
    // 4. On `ls "/public/my d/x"` with the cursor after `my d`, Tab, and check that the rest of the
    // word stays inside the same quotes, `ls "/public/my dir//x"`, with the cursor after `dir/`.
    // void unittest_lib_rl_EditQuoted(); // atfdb.unittest:lib_rl.EditQuoted

    // Complete at a word's edge as the command tokenizer splits the line, and close an open quote on Enter:
    // 1. On `read -n` with the cursor before `-n`, Tab, and check that the name goes in as a word of
    // its own, `read foo -n`.  Do the same before `f` of `read f`.
    // 2. On `ls "ab"f`, Tab, and check that the query's word is `f`, which the tokenizer reads as a
    // word of its own after the closing quote, and that the line reads `ls "ab"foo `.
    // 3. Type `ls /public/my`, Tab and Enter, and check that the line handed to the app is
    // `ls "/public/my dir/"`, its quote closed, so a word the app appends stays outside it.
    // 4. Type `ls "a b\` and Enter, and check that the line is `ls "a b"`: the backslash, which would
    // escape the closing quote, goes.  Do the same for `ls "a\\\`, which ends `ls "a\\"`.
    // 5. Type `ls -x:"a b`, Tab, and check that the query's word is `-x:"a b`, a value's quote holding
    // the blank.  Press Enter, and check that the line is `ls -x:"a b"`, the value's quote closed.
    // 6. On `ls "q"` with the cursor before `"q"`, Tab, and check that the directory the candidates
    // share goes in closed and a blank apart, `ls "/public/my dir/" "q"`, with the cursor inside
    // its closing quote.  Tab again, and check that the name goes on inside the same quotes.
    // 7. On `ls /pub/x` with the cursor after `/pub`, Tab, and check that the rest of the bare word
    // stays in the same word, `ls "/public/my dir//x"`, with the cursor after `dir/`.
    // void unittest_lib_rl_EditWordEdge(); // atfdb.unittest:lib_rl.EditWordEdge

    // TAB completes the word before the cursor.  A unique candidate lands with a blank
    // after it.  Several candidates put in what they share, and a second TAB lists them.
    // void unittest_lib_rl_EditComplete(); // atfdb.unittest:lib_rl.EditComplete

    // -------------------------------------------------------------------
    // cpp/atf_unit/lib_sql.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_lib_sql_Main(); // atfdb.unittest:lib_sql.Main

    // -------------------------------------------------------------------
    // cpp/atf_unit/lib_ws.cpp
    //

    // Roundtrip a small frame (payload <= 125), unmasked (byte1 < 0x80) and masked
    // (byte1 >= 0x80): byte1's low 7 bits hold the length.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_lib_ws_SmallFrame(); // atfdb.unittest:lib_ws.SmallFrame

    // Roundtrip Frame16 / FrameMasked16 (payload in [126..65535]): byte1 is 126 or 254,
    // followed by a u16 big-endian length.
    // void unittest_lib_ws_Frame16(); // atfdb.unittest:lib_ws.Frame16

    // Roundtrip Frame64 / FrameMasked64 (payload >= 65536): byte1 is 127 or 255,
    // followed by a u64 big-endian length.
    // void unittest_lib_ws_Frame64(); // atfdb.unittest:lib_ws.Frame64

    // Check that the rsv1/rsv2/rsv3 setters land in byte0 at bits 6, 5 and 4 (RFC 6455
    // §5.2).  A frame parser rejects unsupported extensions through these getters.
    // void unittest_lib_ws_RsvBits(); // atfdb.unittest:lib_ws.RsvBits

    // -------------------------------------------------------------------
    // cpp/atf_unit/line.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_FileLine_curs(); // atfdb.unittest:algo_lib.FileLine_curs

    // -------------------------------------------------------------------
    // cpp/atf_unit/lockfile.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_Lockfile(); // atfdb.unittest:algo_lib.Lockfile

    // Take a lock, let a child wait on the file, release the lock, which unlinks the file, and
    // lock the name again as a newcomer.  Check that exactly one of the two waiters holds it:
    // 1. Lock temp/lock_unlink as the holder.
    // 2. Fork a waiter that closes the descriptor it inherits from the holder and reports that on
    // a pipe, then waits up to 10 seconds for the lock and holds it for 2 seconds.  Read the
    // report, and check that the waiter has the holder's file open before the holder lets go.
    // 3. Release the holder's lock, which unlinks the file.  Wait until the waiter reports its
    // lock on the pipe.
    // 4. Lock the name without waiting, as a newcomer, and check that the lock is refused,
    // since the waiter holds the file the name names.
    // 5. Reap the waiter, check that it exited 0, and check that the newcomer now takes the lock.
    // void unittest_algo_lib_LockfileUnlink(); // atfdb.unittest:algo_lib.LockfileUnlink

    // -------------------------------------------------------------------
    // cpp/atf_unit/main.cpp
    //
    void AdjustDebugPath(algo::cstring &path);

    // Compare the contents of file OUTFNAME with the reference file.  Any difference is
    // an error.
    void CompareOutput(strptr outfname);

    // Run specified test (called both with -nofork and without)
    void Main_StartTest(atf_unit::FUnittest &test, lib_exec::FSyscmd *start, lib_exec::FSyscmd *end);
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_amc_Unit(); // atfdb.unittest:amc.Unit

    // usage:
    // DO_PERF_TEST("Testing XYZ",xyz());
    // The expression runs for 2 seconds, then the average speed prints.
    void PrintPerfSample(const strptr& action, u64 nloops, u64 clocks);
    void Testcmp(const char *file, int line, strptr value, strptr expect, bool eq);
    void Testcmp(const char *file, int line, const char *value, const char *expect, bool eq);
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_atf_unit_Outfile(); // atfdb.unittest:atf_unit.Outfile
    // void Main(); // dmmeta.main:atf_unit

    // -------------------------------------------------------------------
    // cpp/atf_unit/parsenum.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_ParseNumber(); // atfdb.unittest:algo_lib.ParseNumber

    // -------------------------------------------------------------------
    // cpp/atf_unit/regx.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_Regx(); // atfdb.unittest:algo_lib.Regx

    // Test that matching a huge string with a regex that ends in .* is fast.
    // void unittest_algo_lib_RegxShortCircuit(); // atfdb.unittest:algo_lib.RegxShortCircuit

    // A dot consumes exactly one character, and end of input is not one.  The sql
    // pattern acr_% reads as acr..*, so a subject of exactly "acr" leaves nothing for the
    // dot and must not match.
    // void unittest_algo_lib_RegxDotEof(); // atfdb.unittest:algo_lib.RegxDotEof
    // void unittest_algo_lib_RegxReadTwice(); // atfdb.unittest:algo_lib.RegxReadTwice
    // void unittest_algo_lib_RegxReadTwice2(); // atfdb.unittest:algo_lib.RegxReadTwice2

    // Match every amcdb.regxcase row and compare the answer with the row's.  A vitest
    // matches the same rows with the TypeScript translators in ts/gen/algo_lib_regx.ts,
    // so a row that passes in both is a pattern that algo_lib and the browser read alike.
    // The test refuses an empty table, since a table that failed to load would pass.
    // void unittest_algo_lib_RegxCase(); // atfdb.unittest:algo_lib.RegxCase

    // -------------------------------------------------------------------
    // cpp/atf_unit/string.cpp
    //

    // Select numbered separators, and check both sides and chained expressions:
    // 1. Check that L/R selectors return each side of the first or last separator.
    // 2. Check that selectors 2 through 9 select each occurrence from the left.
    // 3. Check that missing occurrences reach the end, including empty input.
    // 4. Chain numeric and directional selectors, and check that each uses its slice.
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_Pathcomp(); // atfdb.unittest:algo_lib.Pathcomp

    // Replace placeholders, blanks inside included, and keep redirects:
    // 1. Check that a placeholder of one word, and one of several words, each become x.
    // 2. Check that a redirect stays: a blank right after < or right before >, and a
    // bracketed text whose words a command would hold (an option, a pipe).
    // void unittest_algo_lib_SubstPlaceholder(); // atfdb.unittest:algo_lib.SubstPlaceholder

    // Split command lines into stages, one table of cases:
    // 1. Keywords, nohup, stdbuf, bash -c, a quoted $(, arithmetic, ssh's bash -c.
    // 2. Chains, quotes, heredocs, keywords, substitutions, sudo and timeout options, and
    // comments that hold a quote.
    // 3. Redirections, xargs, watch, eval, env, sh -lc, subshells, <( ), ${ }, (( )).
    // 4. A substitution inside ${ } or an arithmetic expression, a quoted or escaped command
    // word, a cluster of wrapper options whose last takes the next word, env -S, and a
    // function's body.
    // 5. Case patterns, array assignments, a $(( that bash reads as $( ( ), a
    // backslash-newline, and a heredoc that let x=1<<2 opens, as bash does.
    // 6. A quoted case word, command -v and -V, which run nothing, array-element
    // assignments, and heredoc delimiters that match only exactly, or after tabs under <<-.
    // 7. A here-string, whose word ends no line and may hold a substitution, $'...' with an
    // escaped quote, the ( ) | and newline of a [[ ]] test, a ; or newline inside a
    // substitution in a test, which ends only the substitution's command, a test nested in
    // one, a ; that ends a test bash refuses, and the substitutions in the body of a
    // heredoc with a bare delimiter, which a quoted delimiter keeps as text.
    // 8. The table of what ends a [[ ]] test, and an esac before a redirection.
    // void unittest_algo_lib_GetShellStages(); // atfdb.unittest:algo_lib.GetShellStages
    // void unittest_algo_lib_SubstringIndex(); // atfdb.unittest:algo_lib.SubstringIndex
    // void unittest_algo_lib_Aligned(); // atfdb.unittest:algo_lib.Aligned
    // void unittest_algo_lib_CString(); // atfdb.unittest:algo_lib.CString
    // void unittest_algo_lib_StringFind(); // atfdb.unittest:algo_lib.StringFind
    // void unittest_algo_lib_ReplaceIdent(); // atfdb.unittest:algo_lib.ReplaceIdent
    // void unittest_algo_lib_StringCase(); // atfdb.unittest:algo_lib.StringCase
    // void unittest_algo_lib_Tabulate(); // atfdb.unittest:algo_lib.Tabulate
    // void unittest_algo_lib_StringSepCurs(); // atfdb.unittest:algo_lib.StringSepCurs
    // void unittest_algo_lib_LongStr(); // atfdb.unittest:algo_lib.LongStr

    // -------------------------------------------------------------------
    // cpp/atf_unit/time.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_TimeConversion(); // atfdb.unittest:algo_lib.TimeConversion
    // void unittest_algo_lib_TstampCache(); // atfdb.unittest:algo_lib.TstampCache

    // Print times in one zone and read them in another, and check that each text names
    // the instant it came from on every host:
    // 1. In GMT, check that an UnTime 4 ns past the epoch prints with its fraction and +00:00.
    // 2. Check that the zero UnTime and the zero UnixTime print as the empty string.
    // 3. In America/New_York, print the zero UnTime, a winter and a summer instant; in UTC
    // read each text back, and check that each reads to its instant and the zero to zero.
    // void unittest_algo_lib_PrintUnTime(); // atfdb.unittest:algo_lib.PrintUnTime
    // void unittest_algo_lib_ParseUnTime(); // atfdb.unittest:algo_lib.ParseUnTime

    // Print and read local times across the clock changes of 2026, and check that every
    // text reads back to its instant whatever mktime() converted before:
    // 1. In America/New_York, print both passes of 01:30 on 2026-11-01, and check that
    // each carries its own offset and reads back to its instant.
    // 2. Check that 00:30 and 02:30 on that night print with the offset in force.
    // 3. Read 01:30 with no offset after priming mktime with each pass, and check that
    // it reads as the first pass both times.
    // 4. Read 02:30 on 2026-03-08, a time the clocks skip, after priming mktime with each
    // side of the jump, and check that it reads as 03:30 EDT.
    // 5. Check that LocalDate finds midnight on the 25-hour and 23-hour days.
    // 6. Print and read every quarter hour of 2026 in five zones, and check that each
    // carries its offset and reads back.
    // void unittest_algo_lib_LocalTimeJump(); // atfdb.unittest:algo_lib.LocalTimeJump
    // void unittest_algo_lib_DayName(); // atfdb.unittest:algo_lib.DayName
    // void unittest_algo_lib_CurrentTime(); // atfdb.unittest:algo_lib.CurrentTime
    // void unittest_algo_lib_TimeConvert(); // atfdb.unittest:algo_lib.TimeConvert

    // -------------------------------------------------------------------
    // cpp/atf_unit/tuple.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void unittest_algo_lib_Tuple1(); // atfdb.unittest:algo_lib.Tuple1
    // void unittest_algo_lib_Tuple2(); // atfdb.unittest:algo_lib.Tuple2

    // Check Attr_curs
    // void unittest_algo_lib_Tuple(); // atfdb.unittest:algo_lib.Tuple

    // An unterminated quote fails the parse on either side of a colon: bare-token, name
    // and value positions all reject the line, and a properly closed quote in any
    // position stays accepted.
    // void unittest_algo_lib_TupleBadQuote(); // atfdb.unittest:algo_lib.TupleBadQuote
}
