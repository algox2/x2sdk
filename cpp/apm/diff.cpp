// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Target: apm (exe) -- Algo Package Manager
// Exceptions: yes
// Source: cpp/apm/diff.cpp
//

#include "include/algo.h"
#include "include/apm.h"

// -----------------------------------------------------------------------------

// Show local modifications to package contents against baseref.  With -origin all
// packages are evaluated against that URL in one diff; without it, request one package.
void apm::Main_Diff() {
    vrfy(zd_sel_package_N()>0, "no package selected");
    vrfy(_db.cmdline.origin!="" || zd_sel_package_N()==1,tempstr()<<"apm: please select only 1 package ("<<zd_sel_package_N()
         <<" selected, or use -origin to diff all packages against one source)");
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        // allow overriding origin from command line
        cstring origin(_db.cmdline.origin == "" ? GetOrigin(package) : algo::strptr(_db.cmdline.origin));
        cstring baseref(_db.cmdline.ref == "" ? GetBaseref(package) : algo::strptr(_db.cmdline.ref));
        // Check out the package into the sandbox and resolve baseref to a commit.  An unreachable
        // origin resolves to nothing, which the sandbox reads as the current directory.
        baseref=FetchPackageOrigin(package.package,origin,baseref);
        vrfy(baseref!="", tempstr()<<"failed to resolve the base version of package "<<package.package<<" in "<<origin);
        vrfy(CreatePackageSandbox(_db.base_sandbox,baseref)==0,
             tempstr()<<"failed to check out package "<<package.package<<" at "<<baseref);
    }ind_end;

    cstring base_dir(algo_lib::SandboxDir(_db.base_sandbox));
    PushDiff(base_dir);

    _db.script << "sandbox "<<_db.base_sandbox<<" -- git diff"
               <<(_db.cmdline.R ? " -R" : "")
               <<(_db.cmdline.stat ? " --stat" : "")
               << eol;

    _db.script << "echo "<<algo::strptr_ToBash("use 'sandbox apm-base -shell' to examine changes") << eol;
}
