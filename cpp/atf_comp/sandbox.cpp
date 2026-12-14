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
// Source: cpp/atf_comp/sandbox.cpp
//
// Comptests for sandbox.  Each runs a real sandbox operation in a scratch checkout that
// test/scratch-checkout builds, so a sandbox copies a small tree.  sandbox.List feeds the
// registry on stdin and touches no directory, so it runs sandbox directly.

#include "include/algo.h"
#include "include/atf_comp.h"

void atf_comp::comptest_sandbox_Anon() {
    atf_comp::ProcStart("test/scratch-checkout $bindir/sandbox test.anon.12345 -cow -q 'echo hi' -del");
}

// Strip a sandbox with -clean in a scratch checkout, and check what stays (test/sandbox-clean
// numbers the steps).
void atf_comp::comptest_sandbox_Clean() {
    atf_comp::ProcStart("test/sandbox-clean $bindir/sandbox");
}

void atf_comp::comptest_sandbox_Command() {
    atf_comp::ProcStart("test/scratch-checkout $bindir/sandbox test.command.xyz -cow -q -del -- echo hello world");
}

void atf_comp::comptest_sandbox_Create() {
    atf_comp::ProcStart("test/scratch-checkout $bindir/sandbox test.create.xyz -create -cow -q -del true");
}

void atf_comp::comptest_sandbox_Del() {
    atf_comp::ProcStart("test/scratch-checkout $bindir/sandbox test.del.none -del");
}

void atf_comp::comptest_sandbox_Diff() {
    atf_comp::ProcStart("test/scratch-checkout $bindir/sandbox test.diff.xyz -cow -q -diff -del true");
}

void atf_comp::comptest_sandbox_List() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/sandbox -in:- -list test%");
    atf_comp::ProcWrite(proc, "dev.sandbox  sandbox:test1  comment:\"Test sandbox 1\"");
    atf_comp::ProcWrite(proc, "dev.sandbox  sandbox:test2  cow:Y  comment:\"Test sandbox 2\"");
}

void atf_comp::comptest_sandbox_Reset() {
    atf_comp::ProcStart("test/scratch-checkout $bindir/sandbox test.reset.xyz -cow -reset -q 'echo done' -del");
}

// Reset a sandbox holding stale git locks and rebase state in its admin dir, and check the
// reset clears them (test/sandbox-reset-stale numbers the steps).
void atf_comp::comptest_sandbox_ResetStale() {
    atf_comp::ProcStart("test/sandbox-reset-stale $bindir/sandbox");
}

// Reset a sandbox under a fake rsync that exits 24, then 23, and check which reset succeeds
// (test/sandbox-reset-vanish numbers the steps).
void atf_comp::comptest_sandbox_ResetVanish() {
    atf_comp::ProcStart("test/sandbox-reset-vanish $bindir/sandbox");
}

// Reset a worktree sandbox in a scratch checkout with a dataset attached under run/, and check
// that each reset links it and -del leaves it (test/sandbox-run-link numbers the steps).
void atf_comp::comptest_sandbox_RunLink() {
    atf_comp::ProcStart("test/sandbox-run-link $bindir/sandbox");
}

void atf_comp::comptest_sandbox_StdinMulti() {
    atf_comp::FProc &proc = atf_comp::ProcStart("test/scratch-checkout $bindir/sandbox test.stdin.xyz -cow -q -i -del");
    atf_comp::ProcWrite(proc, "echo line1");
    atf_comp::ProcWrite(proc, "echo line2");
}

// Make sandboxes with -reuse in a scratch checkout, and check which directory each takes
// (test/sandbox-reuse numbers the steps).
void atf_comp::comptest_sandbox_Reuse() {
    atf_comp::ProcStart("test/sandbox-reuse $bindir/sandbox");
}
