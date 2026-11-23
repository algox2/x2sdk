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
// Source: cpp/atf_comp/acr_ed.cpp
//

#include "include/algo.h"
#include "include/atf_comp.h"

void atf_comp::comptest_acr_ed_CreateCtype() {
    atf_comp::ProcStart("$bindir/acr_ed -create -ctype ams.ChildTypeMsg -subset ams.MsgHeader -msgtype:400 -reftype:Base");
}

void atf_comp::comptest_acr_ed_CreateMsg() {
    atf_comp::ProcStart("$bindir/acr_ed -create -ctype ams.AbcMsg -subset ams.MsgHeader");
}

void atf_comp::comptest_acr_ed_CreateSrcfileTarget() {
    atf_comp::ProcStart("$bindir/acr_ed -create -srcfile:cpp/acr_ed/blah.cpp -target:algo_lib");
}

void atf_comp::comptest_acr_ed_CreateSsimfile() {
    atf_comp::ProcStart("$bindir/acr_ed -create -ssimfile dmmeta.xyz");
}

void atf_comp::comptest_acr_ed_CreateSsimfileBadNs() {
    atf_comp::ProcStart("$bindir/acr_ed --create -ssimfile ams.test -subset algo.Smallstr10");
}

void atf_comp::comptest_acr_ed_CreateTarget() {
    atf_comp::ProcStart("$bindir/acr_ed -create -target xyz");
}

// Create target xyz of nstype custom, and check that the script it prints adds the
// namespace, its target and its README, and no nscpp row or generated file.
void atf_comp::comptest_acr_ed_CreateTargetCustom() {
    atf_comp::ProcStart("$bindir/acr_ed -create -target xyz -nstype custom");
}

// Rename two source files with acr_ed, and check that the script it prints keeps
// each file in the target that lists it:
// 1. Rename include/acr_ed.h to include/acr_ed2.h, and check that the targsrc
//    names acr_ed, not algo_lib, the target with the most files in include/.
// 2. Move cpp/acr_ed/srcfile.cpp to bin/, a directory where no target lists a
//    file, and check that the targsrc names acr_ed, not the empty target.
void atf_comp::comptest_acr_ed_RenameSrcfile() {
    atf_comp::ProcStart("bash -c '$bindir/acr_ed -srcfile:include/acr_ed.h -rename:include/acr_ed2.h"
                        " ; $bindir/acr_ed -srcfile:cpp/acr_ed/srcfile.cpp -rename:bin/srcfile.cpp'");
}

// Rename two targets with acr_ed, and check that the script it prints moves only
// the C and C++ files:
// 1. Rename xyz, an exe that owns a .cpp, a .h and a .py, and check that the
//    .cpp and the .h move under xyzw with their namespace rewritten, and that the
//    script names the .py nowhere.
// 2. Rename goxyz, a custom namespace that owns a .go and a go.mod, and check that
//    the script creates no cpp directory and moves no file.
void atf_comp::comptest_acr_ed_RenameTargetLang() {
    atf_comp::ProcStart("bash -c '$bindir/acr_ed -in:test/acr_ed/renametarget.ssim -target xyz -rename xyzw"
                        " && $bindir/acr_ed -in:test/acr_ed/renametarget.ssim -target goxyz -rename goxyzw'");
}

// Delete a field of a ssimfile's ctype and a field of an in-memory ctype, and check
// that only the first delete rewrites a ssimfile:
// 1. Delete dmmeta.Ns.license, and check that acr_ed drops the schema row and then
//    rewrites the ssimfile that held the field's values.
// 2. Delete amc.FNs.p_license, and check that acr_ed emits the delete alone.
void atf_comp::comptest_acr_ed_DelField() {
    atf_comp::ProcStart("bash -c '$bindir/acr_ed -del -field dmmeta.Ns.license"
                        " && $bindir/acr_ed -del -field amc.FNs.p_license'");
}

// Rename a field with four spellings of the new name, and check which ones acr_ed
// accepts:
// 1. Rename dmmeta.Ns.license to the bare name licence, and check that acr_ed
//    resolves it against the field's own ctype.
// 2. Rename it to field:dmmeta.Ns.licence, and check that acr_ed refuses the query
//    prefix.
// 3. Rename it to dmmeta.Ctype.license, and check that acr_ed refuses the move to a
//    new ctype, because the old rows would keep a column that no field claims.
// 4. Rename amc.FNs.p_license to amc.FCtype.p_license, and check that the move goes
//    through, since in-memory ctypes have no such column.
void atf_comp::comptest_acr_ed_RenameField() {
    atf_comp::ProcStart("bash -c '$bindir/acr_ed -field dmmeta.Ns.license -rename licence"
                        " ; $bindir/acr_ed -field dmmeta.Ns.license -rename field:dmmeta.Ns.licence"
                        " ; $bindir/acr_ed -field dmmeta.Ns.license -rename dmmeta.Ctype.license"
                        " ; $bindir/acr_ed -field amc.FNs.p_license -rename amc.FCtype.p_license'");
}

// Ask acr_ed for -gfunc on two tables that are not gstatic, and check that it
// refuses both before it prints anything to write:
// 1. Create a finput table with -gfunc, and check acr_ed.gfunc_needs_gstatic.
// 2. Bind the step hook of acr_ed.FCtype, a finput table, and check the same.
void atf_comp::comptest_acr_ed_GfuncNeedsGstatic() {
    atf_comp::ProcStart("bash -c '$bindir/acr_ed -create -finput -gfunc -target acr_compl -ssimfile dev.license"
                        " ; $bindir/acr_ed -create -gfunc -field acr_ed.FCtype.step'");
}

// Ask acr_ed -key for an fstep row whose steptype attribute is misspelled, and
// check that it refuses the row with acr_ed.badattr naming the attribute.
void atf_comp::comptest_acr_ed_KeyBadAttr() {
    atf_comp::ProcStart("$bindir/acr_ed -create -key:'fstep:acr_ed.FDb.zd_foo steptyp:InlineRecur'");
}
