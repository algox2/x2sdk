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
// Target: lib_impl (lib) -- Plan the runs of a test with each impl: check, build and name its programs
// Exceptions: yes
// Source: cpp/lib_impl/lib_impl.cpp
//
// The impls a test runs with.  An impl (atfdb.impl) is a set of programs in another
// language that stand in for C++ targets, one row of atfdb.impltarget per target.  A test
// tool runs each test with the C++ programs, then again with each impl its own table says
// passes.  This file holds the shared part of that plan: which impls this host can build
// (CheckImpl), building an impl's programs once (BuildImpl), and the program that runs a
// target (GetTargetCommand).  The tool's prefix names every line printed.

#include "include/algo.h"
#include "include/lib_impl.h"

// Run the check of every impl that IMPL_REGX selects and mark each impl whose check fails,
// so TOOL plans no run of it.  The C++ programs are the impl cpp.  An IMPL_REGX that
// selects no impl fails the invocation as <TOOL>.impl_nomatch, so a misspelled impl is
// not read as a pass.
// An impl may need a toolchain the host lacks (Java needs a compiler, not just a runtime),
// and its runs would fail on the build.  The row's atfdb.impl.check names a command that
// answers whether this host can build it; an impl with none builds anywhere.  A marked
// impl gets one <TOOL>.skip line naming its check.
void lib_impl::CheckImpl(algo_lib::Regx &impl_regx, algo::strptr tool) {
    int nmatch = 0;
    ind_beg(lib_impl::_db_impl_curs, impl, lib_impl::_db) {
        bool match = algo_lib::Regx_Match(impl_regx, impl.impl);
        nmatch += match ? 1 : 0;
        bool due = ch_N(impl.check) > 0 && match;
        int rc = due ? algo::SysCmd(tempstr() << impl.check << " >/dev/null 2>&1", algo::FailokQ(true), algo::DryrunQ(false)) : 0;
        impl.skip = rc != 0;
        if (impl.skip) {
            prlog(tool << ".skip"
                  << Keyval("impl", impl.impl)
                  << Keyval("check", impl.check)
                  << Keyval("comment", "the impl's check fails on this host, so none of its runs is planned"));
        }
    }ind_end;
    vrfy(nmatch > 0, tempstr() << tool << ".impl_nomatch"
         << Keyval("impl", impl_regx.expr)
         << Keyval("comment", "-impl names no impl; acr atfdb.impl lists them"));
}

// Build the programs of IMPL once per invocation, each with the command its
// atfdb.impltarget row names, and return why a build failed, or empty when all are ready.
// A command several rows name runs once; a row with no build is ready as is.  The first
// failed build ends the impl's builds, which run again before its next run.
tempstr lib_impl::BuildImpl(lib_impl::FImpl &impl) {
    tempstr ret;
    ind_beg(lib_impl::impl_c_impltarget_curs, impltarget, impl) {
        bool due = ch_N(ret) == 0 && !impltarget.built && ch_N(impltarget.build) > 0;
        int rc = due ? algo::SysCmd(impltarget.build, algo::FailokQ(true), algo::DryrunQ(false), algo::EchoQ(true)) : 0;
        if (due && rc == 0) {
            ind_beg(lib_impl::impl_c_impltarget_curs, same, impl) if (same.build == impltarget.build) {
                same.built = true;
            }ind_end;
        } else if (due) {
            ret << "the build of " << impltarget.impltarget << " failed with exit code " << rc;
        }
    }ind_end;
    return ret;
}

// Return the command that runs TARGET with the programs of IMPL: BINDIR/<target> for cpp,
// else the program of the impl's atfdb.impltarget row.  An impl standing in for no such
// target gets an empty string, since running the C++ program would pass the test for the impl.
tempstr lib_impl::GetTargetCommand(lib_impl::FImpl &impl, algo::strptr target, algo::strptr bindir) {
    bool cpp = impl.impl == lib_impl::atfdb_impl_cpp;
    lib_impl::FImpltarget *impltarget = lib_impl::ind_impltarget_Find(atfdb::Impltarget_Concat_impl_target(impl.impl, target));
    tempstr ret;
    if (cpp) {
        ret << bindir << "/" << target;
    } else if (impltarget) {
        ret << impltarget->command;
    }
    return ret;
}
