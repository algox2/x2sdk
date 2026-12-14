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
// Source: cpp/atf_comp/acr_in.cpp
//

#include "include/algo.h"
#include "include/atf_comp.h"

// Run acr_in -r over a data directory the test writes, so the readers it lists are the
// same in every tree that holds the openacr package:
// 1. Write the -standalone inputs of abt and atf_cov, two openacr tools that read
//    dev.targsrc, into $tempdir/d with acr -insert, keeping the rows out of the log.
// 2. Run acr_in -r dev.targsrc over $tempdir/d, and check that it lists abt and atf_cov.
void atf_comp::comptest_acr_in_Reverse() {
    algo::CreateDirRecurse(atf_comp::TempPath("d"));
    ind_beg(algo::Word_curs, ns, "abt atf_cov") {
        tempstr rows(atf_comp::ProcEval(tempstr() << "$bindir/acr_in " << ns << " -data -standalone -sigcheck:N"));
        atf_comp::FProc &acr = atf_comp::ProcStart("$bindir/acr -in:$tempdir/d -insert -write -print:N -report:N");
        atf_comp::ProcQuiet(acr, true);
        atf_comp::ProcWrite(acr, atf_comp::Literal(rows), "");
        atf_comp::ProcWriteEof(acr);
        atf_comp::ProcWait(acr);
    }ind_end;
    atf_comp::ProcStart("$bindir/acr_in -r dev.targsrc -data_dir:$tempdir/d -schema:$tempdir/d");
}

void atf_comp::comptest_acr_in_Simple() {
    atf_comp::ProcStart("$bindir/acr_in acr_in");
}

void atf_comp::comptest_acr_in_Tree() {
    atf_comp::ProcStart("$bindir/acr_in acr_in -t");
}

// Write the -standalone output of one program to a directory, and check that
// acr_in reads that program's inputs from the directory alone as it reads them
// from the tree.  atf_cov reads no schema table, so its inputs come back whole, and
// its tables name one another: a targsrc names its target and its gitfile, and a
// covfile its gitfile.  atf_cov is in the openacr package, so the test runs in every
// tree that holds acr_in:
// 1. Run acr_in atf_cov -data -standalone, and write its rows into the test's
//    tempdir with acr -insert.
// 2. Run acr_in atf_cov -list -data against data, and again with the tempdir as
//    the data and the schema.  Check that the two outputs agree.
// 3. Check that the tempdir holds no ctype of amc, a namespace atf_cov does not
//    link.
// 4. Write the -standalone output of abt, which reads the schema table
//    dev.target and rows that name other targets, and check that abt loads it.
void atf_comp::comptest_acr_in_Standalone() {
    atf_comp::ProcStart("bash -c 'set -o pipefail && mkdir -p $tempdir/d"
                        " && $bindir/acr_in atf_cov -data -standalone -sigcheck:N"
                        " | $bindir/acr -in:$tempdir/d -insert -write -print:N -report:N"
                        " && $bindir/acr_in atf_cov -list -data > $tempdir/tree.ssim"
                        " && $bindir/acr_in atf_cov -list -data -data_dir:$tempdir/d -schema:$tempdir/d > $tempdir/dir.ssim"
                        " && cmp $tempdir/tree.ssim $tempdir/dir.ssim && echo acr_in.standalone  same:Y"
                        " && echo acr_in.standalone  ctype_amc:$$(grep -c ^dmmeta.ctype.*ctype:amc[.] $tempdir/d/dmmeta/ctype.ssim)"
                        " && mkdir -p $tempdir/abt"
                        " && $bindir/acr_in abt -data -standalone -sigcheck:N"
                        " | $bindir/acr -in:$tempdir/abt -insert -write -print:N -report:N"
                        " && $bindir/abt -in:$tempdir/abt -dry_run acr_in > /dev/null && echo acr_in.standalone  abt_load:Y'");
}

// Run acr_in -related over a layer whose ctype names a missing ns, and check the error
// and the exit code:
// 1. Write a layer holding one dmmeta.ctype row whose ns no layer carries.
// 2. Run acr_in acr_in -related:% over data and the layer.  Check that it exits 1, and
//    check the acr_in.reference_error line it prints for the row.
void atf_comp::comptest_acr_in_ReferenceError() {
    algo::CreateDirRecurse(atf_comp::TempPath("l/dmmeta"));
    StringToFile("dmmeta.ctype  ctype:nosuchns.Foo  comment:x\n", atf_comp::TempPath("l/dmmeta/ctype.ssim"));
    tempstr layer(atf_comp::ProcEval("$bindir/acr_in acr_in -data -related:% -data_dir:data -data_dir:$tempdir/l", 1));
    atf_comp::CheckMatch("layer", layer, "acr_in.reference_error%");
}
