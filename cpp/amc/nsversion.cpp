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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/nsversion.cpp
//

#include "include/algo.h"
#include "include/amc.h"

// -----------------------------------------------------------------------------

// Read the major and minor (the first two dot-separated numbers of the version) of
// each dmmeta.nsversion row into the row.  A version without two numbers fails the
// run, since each projection prints them.
void amc::gen_prep_nsversion() {
    ind_beg(amc::_db_nsversion_curs, nsversion, amc::_db) {
        strptr version(nsversion.version);
        strptr rest(algo::Pathcomp(version, ".LR"));
        bool ok = u16_ReadStrptrMaybe(nsversion.major, algo::Pathcomp(version, ".LL"));
        ok = ok && u16_ReadStrptrMaybe(nsversion.minor, algo::Pathcomp(rest, ".LL"));
        if (!ok) {
            prerr("amc.bad_nsversion"
                  <<Keyval("ns",nsversion.ns)
                  <<Keyval("version",nsversion.version)
                  <<Keyval("comment","A version starts with major.minor"));
            algo_lib::_db.exit_code=1;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Emit into the C++ header of the current namespace the constants Nsversion_major
// and Nsversion_minor, when it has a dmmeta.nsversion row.
void amc::gen_ns_nsversion() {
    amc::FNs &ns = *amc::_db.c_ns;
    if (ns.c_nsversion) {
        BeginNsBlock(*ns.hdr, ns, "");
        *ns.hdr << eol;
        *ns.hdr << "// Version of namespace " << ns.ns << ", from dmmeta.nsversion" << eol;
        *ns.hdr << "const u16 Nsversion_major = " << ns.c_nsversion->major << ";" << eol;
        *ns.hdr << "const u16 Nsversion_minor = " << ns.c_nsversion->minor << ";" << eol;
        EndNsBlock(*ns.hdr, ns, "");
    }
}
