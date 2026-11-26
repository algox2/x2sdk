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
// Source: cpp/atf_comp/wt.cpp
//
// Comptests for wt.  Each runs wt on branch worktrees and branches of a scratch checkout
// that a test/wt-* script or test/scratch-checkout builds.

#include "include/algo.h"
#include "include/atf_comp.h"

void atf_comp::comptest_wt_Del() {
    atf_comp::ProcStart("test/scratch-checkout $bindir/wt test.del.none -del");
}

void atf_comp::comptest_wt_Enter() {
    atf_comp::ProcStart("test/wt-enter $bindir/wt");
}

void atf_comp::comptest_wt_Hook() {
    atf_comp::ProcStart("test/wt-hook $bindir/wt");
}

void atf_comp::comptest_wt_Helper() {
    atf_comp::ProcStart("test/wt-helper $bindir/wt");
}

void atf_comp::comptest_wt_Merged() {
    atf_comp::ProcStart("test/wt-merged $bindir/wt");
}

void atf_comp::comptest_wt_Reclaim() {
    atf_comp::ProcStart("test/wt-reclaim $bindir/wt");
}

// Make a branch worktree in a scratch checkout, and check which tools of the
// checkout's build the new worktree's build links to:
// 1. Give the scratch checkout a build directory with abt, gcache, llmtool, wt, acr_dm
//    and amc.
// 2. Run wt x -create.
// 3. Check that wt/x's build links to abt, gcache, llmtool, wt and acr_dm, and not amc.
// acr_dm is linked because git runs it as the merge driver of every ssimfile.
void atf_comp::comptest_wt_WireBuild() {
    atf_comp::ProcStart("test/wt-wirebuild $bindir/wt");
}
