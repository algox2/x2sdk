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

void atf_comp::comptest_wt_Hook() {
    atf_comp::ProcStart("test/wt-hook $bindir/wt");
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

// Return the branch the git worktree at DIR of the test's tempdir checks out, else empty.
static tempstr WtHead(strptr dir) {
    return tempstr(algo::Trimmed(atf_comp::EvalUnlogged(tempstr() << "git -C $tempdir/" << dir << " branch --show-current")));
}

// Rename a branch worktree of a scratch checkout with wt -rename, and check what moved and
// what refuses:
// 1. Make checkout co on master with branch b, its worktree wt/b, a detached worktree nested
//    at wt/b/temp/sandbox/s1 as a task's sandbox is, a scratch link and the branch file
//    .llt/branch/b.md.
// 2. Run wt b -rename:team/c; check that it prints wt.rename, that wt/team/c checks out branch
//    team/c and wt/b is gone, that git lists the nested worktree at its new path, that the
//    scratch link resolves, and that the branch file moved.
// 3. Make branch d; run wt team/c -rename:d; check that it refuses with wt.exists and that
//    team/c keeps its worktree.
// 4. Run wt b -rename:x; check that it refuses with wt.nomatch, since b is gone.
void atf_comp::comptest_wt_Rename() {
    atf_comp::UnsetEnv(algo_lib::dev_envvar_GIT_DIR);
    atf_comp::UnsetEnv(algo_lib::dev_envvar_GIT_WORK_TREE);
    atf_comp::ProcEval("git init -q -b master $tempdir/co");
    atf_comp::ProcEval("git -C $tempdir/co -c user.name=t -c user.email=t@t commit -q --allow-empty -m init");
    atf_comp::ProcEval("git -C $tempdir/co worktree add -q wt/b -b b");
    atf_comp::ProcEval("git -C $tempdir/co/wt/b worktree add -q --detach temp/sandbox/s1");
    algo::CreateDirRecurse(atf_comp::TempPath("co/scratch"));
    atf_comp::ProcEval("ln -s ../../scratch $tempdir/co/wt/b/scratch");
    algo::CreateDirRecurse(atf_comp::TempPath("co/.llt/branch"));
    algo::StringToFile("Branch b.\n", atf_comp::TempPath("co/.llt/branch/b.md"));
    // atf_comp.onecmd: wt acts on the checkout its current directory lies in
    atf_comp::FProc &rename = atf_comp::ProcStart("cd $tempdir/co && $topdir/$bindir/wt -in:$topdir/data b -rename:team/c");
    atf_comp::ProcWait(rename, 0);
    atf_comp::Check("head", WtHead("co/wt/team/c"));
    atf_comp::CheckFile("old", "co/wt/b");
    tempstr list(atf_comp::EvalUnlogged("git -C $tempdir/co worktree list --porcelain"));
    atf_comp::Check("nested", tempstr() << (algo::FindStr(list, "/co/wt/team/c/temp/sandbox/s1\n") >= 0) << " " << (algo::FindStr(list, "prunable") >= 0));
    atf_comp::Check("scratch", tempstr() << algo::DirectoryQ(atf_comp::TempPath("co/wt/team/c/scratch/")));
    atf_comp::CheckFile("branchfile", "co/.llt/branch/team/c.md");
    atf_comp::CheckFile("oldfile", "co/.llt/branch/b.md");
    atf_comp::ProcEval("git -C $tempdir/co branch d");
    atf_comp::FProc &taken = atf_comp::ProcStart("cd $tempdir/co && $topdir/$bindir/wt -in:$topdir/data team/c -rename:d");
    atf_comp::ProcWait(taken, 1);
    atf_comp::Check("kept", WtHead("co/wt/team/c"));
    atf_comp::FProc &gone = atf_comp::ProcStart("cd $tempdir/co && $topdir/$bindir/wt -in:$topdir/data b -rename:x");
    atf_comp::ProcWait(gone, 1);
}
