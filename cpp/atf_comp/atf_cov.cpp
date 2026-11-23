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
// Target: atf_comp (exe) -- Component test runner: spawn processes and diff the log against a reference
// Exceptions: yes
// Source: cpp/atf_comp/atf_cov.cpp
//

#include "include/algo.h"
#include "include/atf_comp.h"


// -----------------------------------------------------------------------------

// Run atf_cov over profile data that gcov refuses, and check that atf_cov names the
// failed gcov command and reports the directory lost:
// 1. Create bad.d holding one x.gcda that is garbage, so gcov refuses it and the
//    notes file beside it, exits 2 and produces no .gcov.
// 2. Install a stand-in gcov that refuses every file the way GNU gcov does.
// 3. Run atf_cov with -mergepath:$tempdir/bad.d, and check that it exits 1.
// 4. Read its stderr back from a file, and check that the atf_cov.gcov_fail line
//    carries exit:2 and the lines gcov printed about x.gcda and x.gcno.
// 5. Check that the atf_cov.merge line reports
//    n_gcda:1  n_gcov:0  n_fail:1  success:N.
// The test reads stderr from a file because the harness drops every output line
// that names a .gcda.  It uses a stand-in because LLVM's gcov on macOS words its
// refusal differently and exits 0 on a file it fails to read.
void atf_comp::comptest_atf_cov_GcovFail() {
    CreateDirRecurse(atf_comp::TempPath("bad.d"));
    CreateDirRecurse(atf_comp::TempPath("bin"));
    StringToFile("garbage", atf_comp::TempPath("bad.d/x.gcda"));
    StringToFile("#!/bin/sh\n"
                 "for f in \"$@\"; do\n"
                 "    case \"$f\" in\n"
                 "    *.gcda) echo \"$f:not a gcov data file\"; echo \"${f%.gcda}.gcno:cannot open notes file\";;\n"
                 "    esac\n"
                 "done\n"
                 "exit 2\n", atf_comp::TempPath("bin/gcov"));
    errno_vrfy_(chmod(algo::Zeroterm(atf_comp::TempPath("bin/gcov")), 0755) == 0);
    atf_comp::FProc &atf_cov = atf_comp::ProcStart("PATH=$tempdir/bin:$$PATH $bindir/atf_cov -covdir:$tempdir/cov -logfile:$tempdir/atf_cov.log -mergepath:$tempdir/bad.d -gcov:Y -summary:N 2> $tempdir/stderr.txt");
    atf_comp::ProcWait(atf_cov, 1);
    tempstr fail_line;
    tempstr merge_line;
    ind_beg(algo::FileLine_curs, line, atf_comp::TempPath("stderr.txt")) {
        if (StartsWithQ(line, "atf_cov.gcov_fail")) {
            fail_line = line;
        } else if (StartsWithQ(line, "atf_cov.merge")) {
            merge_line = line;
        }
    }ind_end;
    atf_comp::Check("gcov_fail_exit", tempstr() << Bool(FindStr(fail_line, "  exit:2  ") != -1));
    atf_comp::Check("gcov_fail_names_gcda", tempstr() << Bool(FindStr(fail_line, "x.gcda:not a gcov data file") != -1));
    atf_comp::Check("gcov_fail_names_gcno", tempstr() << Bool(FindStr(fail_line, "x.gcno:cannot open notes file") != -1));
    atf_comp::Check("merge_lost", tempstr() << Bool(FindStr(merge_line, "n_gcda:1  n_gcov:0  n_fail:1  success:N") != -1));
}

// -----------------------------------------------------------------------------

// Run atf_cov over a gcov report whose hit count exceeds the u32 hit field, and check that
// the line still counts as hit:
// 1. Create cov.d holding one x.gcda, and install a stand-in gcov that writes, beside each
//    .gcda it is given, x.gcov: cpp/atf_cov/atf_cov.cpp line 1 run 4294967296 times and
//    line 2 never.
// 2. Run atf_cov with -mergepath:$tempdir/cov.d -gcov -ssim, and check that it exits 0.
// 3. Check the line counts it wrote for the file: line 1 holds hit:4294967295, the most
//    the field holds, and line 2 hit:0.
void atf_comp::comptest_atf_cov_HitMax() {
    CreateDirRecurse(atf_comp::TempPath("cov.d"));
    CreateDirRecurse(atf_comp::TempPath("bin"));
    StringToFile("garbage", atf_comp::TempPath("cov.d/x.gcda"));
    StringToFile("#!/bin/sh\n"
                 "for f in \"$@\"; do\n"
                 "    case \"$f\" in\n"
                 "    *.gcda) printf '%s\\n' '        -:    0:Source:cpp/atf_cov/atf_cov.cpp'"
                 " '4294967296:    1:// Copyright (C) 2026 AlgoX2 Corp' '    #####:    2://'"
                 " > \"$(dirname \"$f\")/x.gcov\";;\n"
                 "    esac\n"
                 "done\n", atf_comp::TempPath("bin/gcov"));
    errno_vrfy_(chmod(algo::Zeroterm(atf_comp::TempPath("bin/gcov")), 0755) == 0);
    atf_comp::FProc &atf_cov = atf_comp::ProcStart("PATH=$tempdir/bin:$$PATH $bindir/atf_cov -covdir:$tempdir/cov -logfile:$tempdir/atf_cov.log -mergepath:$tempdir/cov.d -gcov:Y -ssim:Y -summary:N 2> $tempdir/stderr.txt");
    atf_comp::ProcWait(atf_cov, 0);
    atf_comp::CheckLines("covline", algo::FileToString(atf_comp::TempPath("cov/cpp#atf_cov#atf_cov.cpp.cov.ssim")), "%");
}
