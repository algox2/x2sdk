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
// Source: cpp/atf_comp/abt.cpp -- The comptests of abt
//

#include "include/algo.h"
#include "include/atf_comp.h"


// -----------------------------------------------------------------------------

// Print the identity abt stamps into a tree's binaries, from the tree's own
// dev.gitinfo row and from git, and check where each comes from:
// 1. Copy data/, and insert into the copy a dev.gitinfo row, as apm -build
//    writes one into a release tree.
// 2. Run abt -gitinfo -in on the copy.  Check that it prints the row's commit,
//    which outranks git.
// 3. Run abt -gitinfo on this checkout, whose dev/gitinfo.ssim holds no row.
//    Check that it prints the commit git names as HEAD.
// The commit date prints in the local timezone, America/New_York in every comptest,
// and the git row names this checkout's HEAD, so each check records a verdict rather
// than the line.
void atf_comp::comptest_abt_Gitinfo() {
    atf_comp::CopyDir("data", "$tempdir/d");
    atf_comp::WriteSsimRow("$tempdir/d", "-insert", "dev.gitinfo  gitinfo:2026-01-02.0123456789  gitref:0123456789abcdef0123456789abcdef01234567  commitdate:2026-01-02T03:04:05");
    tempstr row = atf_comp::ProcEval("$bindir/abt -gitinfo -report:N -in:$tempdir/d");
    atf_comp::Check("row", atf_comp::CountMatch(row, "dev.gitinfo  gitinfo:2026-01-02.0123456789.abt  %gitref:0123456789abcdef0123456789abcdef01234567  commitdate:2026-01-02T03:04:05-05:00  %") == 1 ? "stamped" : "absent");
    tempstr head(algo::Trimmed(atf_comp::EvalUnlogged("git rev-parse HEAD")));
    tempstr git = atf_comp::ProcEval("$bindir/abt -gitinfo -report:N");
    atf_comp::Check("git", atf_comp::CountMatch(git, tempstr() << "dev.gitinfo  gitinfo:%.abt  %gitref:" << head << "  %") == 1 ? "stamped" : "absent");
}
