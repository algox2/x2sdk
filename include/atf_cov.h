// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2023 Astra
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
// Target: atf_cov (exe) -- Line coverage
// Exceptions: yes
// Header: include/atf_cov.h
//

#include "include/algo.h"
#include "include/gen/atf_cov_gen.h"
#include "include/gen/atf_cov_gen.inl.h"

namespace atf_cov { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/atf_cov/atf_cov.cpp
    //
    void MergeCovline(dev::Covline &covline_in);

    // Run gcov over every .gcda file in COVDIR and merge the line counts it prints.  The
    // coverage build names a profile file relative to the checkout (-fprofile-prefix-path),
    // so build#coverage#cpp.acr.check.gcda reads backwards to its .gcno, which a build
    // symlink in COVDIR resolves.  A directory holds about a thousand files and the kernel
    // refuses an argument over 128K, so the gcov commands are cut at about 64K each.
    void RunGcov(strptr covdir);
    void WriteCovSsim();
    void ComputeCoverage();
    void GenerateSsimReport();
    void GenerateTxtReport();
    void Summary();
    void XmlIndent(algo::cstring &out, strptr text, int indent);
    void GenerateCoberturaReport();

    // Judge the run first, and its targets only if the run is whole.  A run that lost data
    // measures the reached targets below their real coverage, and judging it per target
    // prints dozens of floor breaches that the author reads as regressions of the branch.
    // So a run that lost data fails once, naming what went missing; the answer is to run the
    // job again.  A whole run judges each target against its floor, and a breach is a
    // regression of the diff under test.
    void Main_Check();

    // Write each target's measurement into dev.tgtcov as its new floor, and the functions no
    // test reached into dev.uncovfunc.  A run that lost a merge directory would write the
    // loss into the floors and lower the gate silently, and a capture has no undo short of a
    // revert.  So a run showing any sign of loss is refused, and the floors keep the values
    // of an earlier whole run.
    void Main_Capture();
    void SaveCov();

    // Build the dev.uncovfunc backlog: every in-scope function whose executable lines are
    // all unhit across the suite.  Function extents come from src_ed's func blocks, from the
    // first line of a function through the last line of its body, and line hits from the
    // Covline pool.  Only functions in target sources count, as in the coverage report.
    void ComputeUncovfunc();

    // Dump the uncovfunc pool to PATH in dev.uncovfunc ssim format.
    void WriteUncovfunc(strptr path);

    // Persist the uncovfunc pool to its committed ssimfile, replacing prior contents, as
    // SaveCov does for tgtcov.
    void SaveUncovfunc();

    // Merge the line counts another run wrote into DIR, and say what DIR gave.  The
    // directory holds the output of a job that ran elsewhere, so an empty one means that
    // job's measurement never arrived, and every target only its tests exercise would read
    // as uncovered.  An empty directory is an error, and -check judges the run lost.
    void MergeSsimDir(strptr dir);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:atf_cov
}
