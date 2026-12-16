// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2017-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: acr_ed (exe) -- Script generator for common dev tasks
// Exceptions: yes
// Source: cpp/acr_ed/finput.cpp
//

#include "include/acr_ed.h"

// -----------------------------------------------------------------------------

static tempstr Pooltype() {
    return tempstr(acr_ed::_db.cmdline.reftype != ""
                   ? algo::strptr(acr_ed::_db.cmdline.reftype)
                   : algo::strptr(dmmeta_Reftype_reftype_Lary));
}

// -----------------------------------------------------------------------------

// True when the rows of CTYPE are compiled in: a field that holds CTYPE carries a
// dmmeta.gstatic row.  amc refuses a gfunc on any other table.
static bool GstaticCtypeQ(algo::strptr ctype) {
    bool ret = false;
    ind_beg(acr_ed::_db_field_curs, field, acr_ed::_db) {
        ret = ret || (field.arg == ctype && acr_ed::ind_gstatic_Find(field.field));
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Write the dmmeta.gfunc row that gives HOOKFIELD one function per row of its table,
// and the Hook field itself unless it exists.  A new hook takes its argument type from
// -arg, which may be empty.
static void CreateGfunc(algo::strptr hookfield) {
    if (!acr_ed::ind_field_Find(hookfield)) {
        dmmeta::Field hook;
        hook.field = hookfield;
        hook.arg = acr_ed::_db.cmdline.arg;
        hook.reftype = dmmeta_Reftype_reftype_Hook;
        acr_ed::_db.out_ssim << hook << eol;
        acr_ed::InsertFieldExtras(hook.field, hook.arg, hook.reftype);
    }
    dmmeta::Gfunc gfunc;
    gfunc.field = hookfield;
    acr_ed::_db.out_ssim << gfunc << eol;
}

// -----------------------------------------------------------------------------

// #AL# todo: merge this with -create -ctype
void acr_ed::edaction_Create_Finput() {
    prlog("acr_ed.create_finput"
          <<Keyval("target",acr_ed::_db.cmdline.target)
          <<Keyval("ssimfile",acr_ed::_db.cmdline.ssimfile));
    acr_ed::FSsimfile *ssimfile = acr_ed::ind_ssimfile_Find(acr_ed::_db.cmdline.ssimfile);
    vrfy(ssimfile, "acr_ed.ssimfile_not_found");
    acr_ed::FCtype *fbase = ssimfile->p_ctype;
    vrfy(c_field_N(*fbase), "acr_ed.finput_nofields  comment:'base has no fields'");
    vrfy(!acr_ed::_db.cmdline.gfunc || acr_ed::_db.cmdline.gstatic
         , "acr_ed.gfunc_needs_gstatic  comment:'-gfunc binds the rows of a table compiled in: add -gstatic'");
    tempstr name(strptr(name_Get(*ssimfile)));

    // derive an F-type from the ctype
    dmmeta::Ctype ftype;
    ftype.ctype = tempstr() << acr_ed::_db.cmdline.target << ".F" << name_Get(*fbase);
    ftype.comment.value = acr_ed::_db.cmdline.comment;
    ctype_InsertMaybe(ftype);
    acr_ed::_db.out_ssim << ftype   << eol;

    dmmeta::Field base;
    base.field   = tempstr() << ftype.ctype << ".base";
    base.arg     = fbase->ctype;
    base.reftype = dmmeta_Reftype_reftype_Base;
    acr_ed::_db.out_ssim << base   << eol;

    // allocation
    dmmeta::Field pool;
    pool.field   = tempstr() << acr_ed::_db.cmdline.target << ".FDb." << name;
    pool.arg     = ftype.ctype;
    pool.reftype = Pooltype();
    acr_ed::_db.out_ssim << pool    << eol;
    InsertFieldExtras(pool.field, pool.arg, pool.reftype);

    if (acr_ed::_db.cmdline.gstatic) {
        dmmeta::Gstatic gstatic(pool.field,algo::Comment());
        acr_ed::_db.out_ssim << gstatic  << eol;
    } else {
        dmmeta::Finput finput(pool.field,false/*update*/,true/*strict*/,algo::Comment());
        acr_ed::_db.out_ssim << finput  << eol;
    }
    if (acr_ed::_db.cmdline.gfunc) {
        CreateGfunc(tempstr() << ftype.ctype << ".step");
    }

    if (acr_ed::_db.cmdline.foutput) {
        dmmeta::Foutput foutput;
        foutput.field = pool.field;
        Foutput_Print(foutput, acr_ed::_db.out_ssim);
        acr_ed::_db.out_ssim << eol;
    }

    ary_Alloc(acr_ed::_db.vis) << ftype.ctype;
    ary_Alloc(acr_ed::_db.vis) << acr_ed::_db.cmdline.target<<".FDb";

    // #AL# TODO: rewrite this using
    // CreateHashIndex(hashfld);
    if (acr_ed::_db.cmdline.indexed) {
        // pick a hash based on the first field
        dmmeta::Field hash;
        hash.field   = tempstr() << acr_ed::_db.cmdline.target << ".FDb.ind_" << name;
        hash.arg     = ftype.ctype;
        hash.reftype = dmmeta_Reftype_reftype_Thash;

        dmmeta::Thash thash;
        thash.field   = hash.field;
        thash.hashfld = c_field_Find(*fbase, 0)->field;// first field of ctype

        dmmeta::Xref xref;
        xref.field     = hash.field;
        xref.inscond.value = "true";

        acr_ed::_db.out_ssim << eol;
        acr_ed::_db.out_ssim << hash    << eol;
        acr_ed::_db.out_ssim << thash   << eol;
        acr_ed::_db.out_ssim << xref    << eol;
    }
}

// -----------------------------------------------------------------------------

// Give the Hook field named by -field one function per row of its table, by writing
// its dmmeta.gfunc row, and create the field as a Hook if it does not exist.  The table
// must be gstatic; acr_ed refuses before writing.
void acr_ed::edaction_Create_Gfunc() {
    prlog("acr_ed.create_gfunc"
          <<Keyval("field",acr_ed::_db.cmdline.field));
    tempstr ctype(Pathcomp(acr_ed::_db.cmdline.field, ".RL"));
    vrfy(GstaticCtypeQ(ctype), tempstr() << "acr_ed.gfunc_needs_gstatic"
         << Keyval("ctype", ctype)
         << Keyval("comment", "-gfunc binds the rows of a table compiled in; this table is not gstatic"));
    CreateGfunc(acr_ed::_db.cmdline.field);
}
