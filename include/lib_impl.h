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
// Header: include/lib_impl.h
//

#include "include/gen/lib_impl_gen.h"
#include "include/gen/lib_impl_gen.inl.h"

namespace lib_impl { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_impl/lib_impl.cpp
    //

    // Run the check of every impl that IMPL_REGX selects and mark each impl whose check fails,
    // so TOOL plans no run of it.  The C++ programs are the impl cpp.  An IMPL_REGX that
    // selects no impl fails the invocation as <TOOL>.impl_nomatch, so a misspelled impl is
    // not read as a pass.
    // An impl may need a toolchain the host lacks (Java needs a compiler, not just a runtime),
    // and its runs would fail on the build.  The row's atfdb.impl.check names a command that
    // answers whether this host can build it; an impl with none builds anywhere.  A marked
    // impl gets one <TOOL>.skip line naming its check.
    void CheckImpl(algo_lib::Regx &impl_regx, algo::strptr tool);

    // Build the programs of IMPL once per invocation, each with the command its
    // atfdb.impltarget row names, and return why a build failed, or empty when all are ready.
    // A command several rows name runs once; a row with no build is ready as is.  The first
    // failed build ends the impl's builds, which run again before its next run.
    tempstr BuildImpl(lib_impl::FImpl &impl);

    // Return the command that runs TARGET with the programs of IMPL: BINDIR/<target> for cpp,
    // else the program of the impl's atfdb.impltarget row.  An impl standing in for no such
    // target gets an empty string, since running the C++ program would pass the test for the impl.
    tempstr GetTargetCommand(lib_impl::FImpl &impl, algo::strptr target, algo::strptr bindir);
}
