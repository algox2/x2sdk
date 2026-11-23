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
// Source: cpp/atf_comp/normalize.cpp
//
// Comptests for bin/normalize, the script that builds the tree and runs the citests of a cijob:
// the host-wide lock it holds while it runs.

#include "include/algo.h"
#include "include/atf_comp.h"


// -----------------------------------------------------------------------------
// Write stubs of the tools bin/normalize runs (acr, ai, atf_ci, hilite) to $tempdir/stub.  The stub
// ai prints lock_held:Y when another process holds the lock file $LOCK, as flock -n finds it, and
// lock_held:N else; the others pass.
// atf_comp.script: the stubs stand in for the toolchain, which bin/normalize starts from PATH
static void NormalizeStub() {
    tempstr dir(atf_comp::Subst("$tempdir/stub"));
    algo::CreateDirRecurse(dir);
    algo::StringToFile("#!/bin/sh\nexit 0\n", algo::DirFileJoin(dir, "acr"));
    algo::StringToFile("#!/bin/sh\nexit 0\n", algo::DirFileJoin(dir, "atf_ci"));
    algo::StringToFile("#!/bin/sh\nexec cat\n", algo::DirFileJoin(dir, "hilite"));
    algo::StringToFile(tempstr()<<"#!/bin/sh\nif flock -n "<<algo::strptr_ToBash(atf_comp::Subst("$LOCK"))
                       <<" true; then echo lock_held:N; else echo lock_held:Y; fi\n", algo::DirFileJoin(dir, "ai"));
    atf_comp::ProcWait(atf_comp::ProcStart("chmod +x $tempdir/stub/acr $tempdir/stub/atf_ci $tempdir/stub/hilite $tempdir/stub/ai"));
}

// -----------------------------------------------------------------------------
// Run bin/normalize on stub tools with HOME in the tempdir, and check that it holds the
// host-wide lock file $LOCK while it builds, so runs on one host take turns:
// 1. Run bin/normalize.  Check that the stub ai finds the lock held.
// 2. Run it in the hand form, flock -o $LOCK bin/normalize.  Check that the run ends
//    (an ancestor holds the lock, so normalize goes on under it) and the stub ai finds it held.
// 3. Run it with GITLAB_CI set, as in a CI job.  Check that the stub ai finds the lock free.
// 4. Run it with HOME naming a missing directory.  Check that it prints normalize.nolock, runs,
//    and exits 0.
void atf_comp::comptest_atf_ci_NormalizeLock() {
    atf_comp::SetVar("LOCK", atf_comp::Subst("$tempdir/home/.x2-heavy.lock")); // ignore:pkgkeyword: what bin/normalize locks
    NormalizeStub();
    atf_comp::ProcWait(atf_comp::ProcStart("mkdir -p $tempdir/home"));
    atf_comp::SetVar("ORIGPATH", getenv(algo_lib::dev_envvar_PATH));
    atf_comp::UnsetEnv(algo_lib::dev_envvar_GITLAB_CI); // a CI job sets it; steps 1-2 run as off CI
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/home");
    atf_comp::SetEnv(algo_lib::dev_envvar_PATH, "$tempdir/stub:$ORIGPATH");
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/bin/normalize"));
    atf_comp::ProcWait(atf_comp::ProcStart("flock -o $LOCK $topdir/bin/normalize"));
    atf_comp::SetEnv(algo_lib::dev_envvar_GITLAB_CI, "true");
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/bin/normalize"));
    atf_comp::UnsetEnv(algo_lib::dev_envvar_GITLAB_CI);
    atf_comp::SetEnv(algo_lib::dev_envvar_HOME, "$tempdir/nohome");
    atf_comp::ProcWait(atf_comp::ProcStart("$topdir/bin/normalize"));
    atf_comp::SetEnv(algo_lib::dev_envvar_PATH, "$ORIGPATH");
}
