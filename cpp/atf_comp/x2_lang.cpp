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
// Source: cpp/atf_comp/x2_lang.cpp -- Build each language's client of the SDK
//
// The comptests that build the SDK's clients in Go, Rust, TypeScript and Python, each
// with its own toolchain, and run their unit tests.  The x2sdk package carries this
// file, so the SDK image runs the tests CI runs here.  x2test x2_client.func runs the
// clients' examples against a cluster.

#include "include/algo.h"
#include "include/atf_comp.h"

// -----------------------------------------------------------------------------

// Install the tree's TypeScript packages with abt_ts when ts/x2cli has none, out of the
// log.  A tree unpacked from an SDK tarball has none.
static void TsInstall() {
    if (!algo::DirectoryQ("ts/x2cli/node_modules")) {
        atf_comp::EvalUnlogged("$bindir/abt_ts -install");
    }
}

// -----------------------------------------------------------------------------

// Build, vet and test every package of the Go client, and skip where the host has no Go
// toolchain:
// 1. Build every package under go/.
// 2. Run go vet over them.
// 3. Run their tests.
// A failed step fails the test with the step's output.
void atf_comp::comptest_x2_GoBuild() {
    tempstr go = algo::GoCmd(algo::NativeTool("GO", "go"));
    if (ch_N(go)) {
        atf_comp::EvalUnlogged(tempstr() << go << " build -C go ./...");
        atf_comp::EvalUnlogged(tempstr() << go << " vet -C go ./...");
        atf_comp::EvalUnlogged(tempstr() << go << " test -C go ./...");
    } else {
        prlog("atf_comp.skip  comptest:x2.GoBuild  comment:\"no Go toolchain (GO or PATH); the Go client was not built\"");
    }
}

// -----------------------------------------------------------------------------

// Build every target of the Rust workspace, its tests and examples included, and skip
// where the host has no cargo.  A failed build fails the test with cargo's output.
void atf_comp::comptest_x2_RsBuild() {
    tempstr cargo = algo::NativeTool("CARGO", "cargo");
    if (ch_N(cargo)) {
        atf_comp::EvalUnlogged(tempstr() << cargo << " build -q --manifest-path rs/Cargo.toml --target-dir build/cargo --workspace --all-targets");
    } else {
        prlog("atf_comp.skip  comptest:x2.RsBuild  comment:\"no cargo (CARGO or PATH); the Rust client was not built\"");
    }
}

// -----------------------------------------------------------------------------

// Typecheck the TypeScript client and run its unit tests:
// 1. Install the tree's TypeScript packages when ts/x2cli has none.
// 2. Typecheck ts/x2cli with tsc.
// 3. Run its vitest suites.
// A failed step fails the test with the step's output.
void atf_comp::comptest_x2_TsBuild() {
    TsInstall();
    atf_comp::EvalUnlogged("ts/x2cli/node_modules/.bin/tsc --noEmit -p ts/x2cli");
    atf_comp::EvalUnlogged("ts/x2cli/node_modules/.bin/vitest run --root ts/x2cli");
}

// -----------------------------------------------------------------------------

// Install the Python client with pip, and import its modules from the install.  Skip
// where the host has no pip, or no setuptools 64 or later, which py/pyproject.toml
// requires; an older one installs an empty UNKNOWN distribution:
// 1. Copy py/ into the test's tempdir, without the build directories setuptools writes.
// 2. Install the copy into the tempdir with the host's setuptools.
// 3. Import x2, x2.x2cli, x2.aio and the generated codecs from that directory.
// A module the package leaves out fails the import, with Python's output.  A fresh copy
// keeps a stale build/ from shipping a module the package dropped.
void atf_comp::comptest_x2_PyBuild() {
    atf_comp::SetEnv("PYTHONDONTWRITEBYTECODE", "1");
    atf_comp::SetEnv("PYTHONPATH", "$tempdir/py");
    atf_comp::CopyDir("py", "$tempdir/pysrc");
    algo::RemDirRecurse(atf_comp::Subst("$tempdir/pysrc/build"), true);
    algo::RemDirRecurse(atf_comp::Subst("$tempdir/pysrc/x2.egg-info"), true);
    if (atf_comp::SysCmd("python3 -c 'import pip, setuptools, sys; sys.exit(int(setuptools.__version__.split(\".\")[0]) < 64)' >/dev/null 2>&1", FailokQ(true)) == 0) {
        atf_comp::EvalUnlogged("python3 -m pip install -q --no-deps --no-build-isolation --target $tempdir/py $tempdir/pysrc");
        atf_comp::EvalUnlogged("python3 -c 'import x2, x2.x2cli, x2.aio, gen.x2_gen'");
    } else {
        prlog("atf_comp.skip  comptest:x2.PyBuild  comment:\"no pip, or no setuptools 64 or later; the Python client was not installed\"");
    }
}
