// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2012 AlgoEngineering LLC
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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/field.cpp -- Generic field generator
//

#include "include/amc.h"

// -----------------------------------------------------------------------------

static void RemoveUnderscores(strptr from, cstring &to) {
    algo::aryptr<char> ignore = ch_AllocN(to,ch_N(from));
    (void)ignore;
    int j=0;
    for (int i=0; i<from.n_elems; i++) {
        if (from.elems[i] != '_') {
            to.ch_elems[j++]=from.elems[i];
        }
    }
    to.ch_n=j;
}

static void CheckUnderscores(amc::FField &field) {
    tempstr t1;
    RemoveUnderscores(name_Get(field),t1);
    tempstr ctype_lu;
    strptr_PrintLowerUnder(name_Get(*field.p_arg),ctype_lu);
    tempstr t2;
    RemoveUnderscores(ctype_lu,t2);
    if (t1 == t2 && name_Get(field) != ctype_lu) {
        prerr("amc.fname"
              <<Keyval("field",field.field)
              <<Keyval("shouldbe",ctype_lu)
              <<Keyval("ctype",field.arg)
              <<Keyval("comment","Field name very similar to a lower_under version of ctype name"));
    }
}

// Check that cascdel FIELD can delete a row of ARGTYPE: ARGTYPE has a pool, global or
// under the field's own ctype.
static void CheckCascdelInst(amc::FField &field, amc::FCtype &argtype) {
    amc::FField *inst = FirstInst(argtype);
    vrfy(inst, tempstr()<<"cascdel requires a pool to instantiate ["<<argtype.ctype<<"]");
    vrfy(inst->p_ctype == field.p_ctype
         || GlobalQ(*inst->p_ctype)
         , tempstr()<<"can't figure out how to delete "<<field.field);
}

// -----------------------------------------------------------------------------

// A field's ffunc names are validated by the MarkUsed mechanism alone: every emission site
// calls FindFfunc(...,true), so a name that no generator consumes (a typo, or a name that does
// not apply to the field's reftype/tclass) stays unmarked and gen_check_ffunc reports it.  The
// set of tfuncs that actually run for the field is the authority, so no upfront tclass check
// is needed.
void amc::tclass_Field() {
    amc::FField &field = *amc::_db.genctx.p_field;
    if (algo_lib::_db.cmdline.verbose) {
        CheckUnderscores(field);
    }
}

void amc::tclass_Field2() {
}

void amc::tfunc_Field_Cleanup() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;

    // Cleanup function: call a user-defined function at destruct time.  Cleanup is an ffunc name.
    if (amc::FindFfunc(field, amcdb_cbtype_Cleanup)) {
        amc::FFunc& cleanup = amc::CreateCurFunc(true); {
            AddRetval(cleanup, "void", "", "");
        }
        cleanup.acrkey << "ffunc:"<<field.field<<"."<<amcdb_cbtype_Cleanup;
        cleanup.extrn = true;
        Ins(&R, cleanup.comment, "User-defined cleanup function invoked for field $name of $Partype");
    }
}

void amc::tfunc_Field_Userinit() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    // Userinit is now an ffunc name (was dmmeta.fuserinit, then fcb/Userinit).
    if (amc::FindFfunc(field, amcdb_cbtype_Userinit)) {
        amc::FFunc& func = amc::CreateCurFunc(true); {
            AddRetval(func, "void", "", "");
        }
        func.acrkey << "ffunc:"<<field.field<<"."<<amcdb_cbtype_Userinit;
        func.extrn = true;
        Ins(&R, func.comment, "User-defined init function invoked for field $name of $Partype");
    }
}

// Declare the user function that an ffunc OnArgv asks for on the current field.  A generated
// reader calls it once the words of a command line are read into their record, passing the
// record's usage text and the reader's errors, and it returns true when the command should
// run.  FIELD holds the common options: the base command line of a tool, or the hook of a
// gfunc whose argument is the request, in which case the function takes that argument first.
void amc::tfunc_Field_OnArgv() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (amc::FindFfunc(field, amcdb_cbtype_OnArgv)) {
        amc::FFunc &func = amc::CreateCurFunc();
        Ins(&R, func.proto, "$name_OnArgv()", false);
        if (field.reftype == dmmeta_Reftype_reftype_Hook) {
            amc::AddProtoArg(func, amc::Refto(field.p_arg->cpp_type), "arg");
        }
        amc::AddProtoArg(func, "const char*", "help");
        amc::AddProtoArg(func, "algo::strptr", "err");
        amc::AddRetval(func, "bool", "", "");
        Ins(&R, func.acrkey, "ffunc:$field.OnArgv", false);
        func.extrn = true;
    }
}

// Find the ffunc named NAME that dmmeta.ffunc declares on FIELD; NULL if none.  The field's
// zs_ffunc list holds every ffunc declared on it, and for almost every field it is empty.  If
// MARK_USED is true and the ffunc is found, set ffunc.used so gen_check_ffunc does not warn.
// Pass true at emission sites and false at classification-only queries (PlaindataVisit).
amc::FFfunc *amc::FindFfunc(amc::FField &field, algo::strptr name, bool mark_used DFLTVAL(false)) {
    amc::FFfunc *ffunc = NULL;
    ind_beg(amc::field_zs_ffunc_curs, cand, field) {
        if (!ffunc && name_Get(cand) == name) {
            ffunc = &cand;
        }
    }ind_end;
    if (ffunc && mark_used) {
        ffunc->used = true;
    }
    return ffunc;
}

// Emit the prototype for a user-defined OnXref/OnUnref callback on FIELD.
// CreateCurFunc(true) emits the parent arg only when the parent ctype is non-global, so a
// groupby field gets <name>_OnXref(parent&, row&) and an FDb-pool field gets
// <name>_OnXref(row&).  Call sites use "$pararg, row", which Replscope collapses to "row"
// when the parent is global.
static void EmitFfuncProto(amc::FField &field, algo::strptr cbname) {
    amc::FFunc& func = amc::CreateCurFunc(true); {
        AddRetval(func, "void", "", "");
    }
    AddProtoArg(func, amc::Refto(field.p_arg->cpp_type), "row");
    func.acrkey << "ffunc:" << field.field << "." << cbname;
    func.extrn = true;
    func.comment << "User-defined " << cbname << " callback for field " << name_Get(field);
}

void amc::tfunc_Field_OnXref() {
    amc::FField &field = *amc::_db.genctx.p_field;
    if (FindFfunc(field, amcdb_cbtype_OnXref)) {
        EmitFfuncProto(field, amcdb_cbtype_OnXref);
    }
}

void amc::tfunc_Field_OnUnref() {
    amc::FField &field = *amc::_db.genctx.p_field;
    if (FindFfunc(field, amcdb_cbtype_OnUnref)) {
        EmitFfuncProto(field, amcdb_cbtype_OnUnref);
    }
}

void amc::tfunc_Field_Cascdel() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;

    // Cascade delete: define the function.  The field generator supplies the implementation.
    if (!FldfuncQ(field) && amc::DelchildQ(field)) {
        vrfy(field.reftype != dmmeta_Reftype_reftype_Upptr, "illegal cascdel of Upptr");
        // a field of dispatch type deletes each member through the member's own pool
        if (field.p_arg->c_dispatch) {
            ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg, *field.p_arg->c_dispatch) {
                CheckCascdelInst(field, *dispmsg.p_ctype);
            }ind_end;
        } else {
            CheckCascdelInst(field, *field.p_arg);
        }
        amc::FFunc& cascdel = amc::CreateCurFunc(true); {
            Ins(&R, cascdel.comment, "Delete referred-to items.");
            AddRetval(cascdel, "void", "", "");
        }
    }
}

// Provide a read function for the field if it already has a Set function or the underlying
// type supports read.  The field reader reads text, so it calls the type's String read
// (<Type>_ReadStrptrMaybe); a type with only a Json or Tuple read gives a reader that
// reads nothing, and a JSON read of the field goes through <Type>_ReadJsonMaybe.
void amc::tfunc_Field2_ReadStrptrMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    //amc::FCtype &ctype = *field.p_ctype;
    bool ok = true;
    // need srcfield for raw
    ok = ok && !PadQ(field);
    ok = ok && !field.c_substr;// do not read these
    ok = ok && !field.c_cppfunc;// do not read these
    ok = ok && !GetLenfld(field);  // this field cannot be read
    ok = ok && !field.c_typefld; // this field cannot be read
    ok = ok && !field.c_pmaskfld;// this field cannot be "read"
    ok = ok && (ValQ(field) || field.reftype == dmmeta_Reftype_reftype_Bitfld);
    ok = ok && !amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"ReadStrptrMaybe"));
    bool has_set = amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"Set"));
    bool arg_strread = HasStringReadQ(*field.p_arg);
    bool has_ctyperead = arg_strread &&
        !(field.c_bitfld || field.c_fbigend || field.c_inlary || field.c_falias);
    vrfy(!(has_set && field.c_fflag && field.c_fflag->cumulative),
         tempstr()<<"amc.fflag"
         <<Keyval("fflag",field.field)
         <<Keyval("comment", "fflag.cumulative can't be used on a field with Set function"));
    if (HasReadQ(*field.p_ctype) && ok) {
        if (has_ctyperead && !has_set && !c_pmaskfld_member_N(field) && !field.c_fflag) {
            field.ctype_read=true;// use ctype's function to read this field
        } else {
            amc::FFunc& doread = amc::CreateCurFunc();
            doread.inl = true;
            doread.priv = true;
            Set(R, "$Fldcpptype", field.cpp_type);
            AddRetval(doread, "bool", "retval", "true");
            // $Parent collapses for a global ctype: the reader, like every field-level function of a
            // global, takes no parent argument.
            Ins(&R, doread.proto  , "$name_ReadStrptrMaybe($Parent, algo::strptr in_str)",false);
            // remap empty value to something different
            if (field.c_fflag && field.c_fflag->emptyval != "") {
                Set(R,"$emptyval",field.c_fflag->emptyval);
                Ins(&R, doread.body , "if (in_str == \"\") {");
                Ins(&R, doread.body , "    in_str = $emptyval; // fflag:$field - empty input string");
                Ins(&R, doread.body , "}");
            }
            if (has_set && arg_strread) {// set function
                Ins(&R, doread.body , "$Fldcpptype $name_tmp;");
                Ins(&R, doread.body , "retval = $Cpptype_ReadStrptrMaybe($name_tmp, in_str);");
                Ins(&R, doread.body , "if (retval) {");
                Ins(&R, doread.body , tempstr()<<"    "<<AssignExpr(field,"$parname","$name_tmp",false)<<";");
                Ins(&R, doread.body , "}");
                // don't set present flag, the _Set function already does it
            } else if (field.c_fflag && field.c_fflag->cumulative && arg_strread) {
                Ins(&R, doread.body , "$Fldcpptype $name_tmp;");
                Ins(&R, doread.body , "retval = $Cpptype_ReadStrptrMaybe($name_tmp, in_str);");
                Ins(&R, doread.body , "if (retval) {");
                Ins(&R, doread.body , "    $parname.$name += $name_tmp; // fflag:$field cumulative");
                Ins(&R, doread.body , "}");
                SetPresent(doread,Subst(R,"$parname"),field);
            } else if (has_ctyperead) {
                Ins(&R, doread.body , "retval = $Cpptype_ReadStrptrMaybe($parname.$name, in_str);");
                SetPresent(doread,Subst(R,"$parname"),field);
            } else {
                if (!GlobalQ(*field.p_ctype)) {
                    MaybeUnused(doread, Subst(R,"$parname"));
                }
                MaybeUnused(doread, "in_str");
                Ins(&R, doread.body , "// don't know how to read field $field");
            }
        }
    }
}

// -----------------------------------------------------------------------------

void amc::tfunc_Field_Concat(){
    amc::FField* field = amc::_db.genctx.p_field;
    if (field->has_substr) {// initialized in gen_prepfield
        // collect all fields that use FIELD as a source
        amc::c_substr_field_RemoveAll();
        ind_beg(amc::ctype_c_field_curs, fld2, *field->p_ctype){
            if (fld2.c_substr && fld2.c_substr->p_srcfield == field) {
                amc::c_substr_field_Insert(*fld2.c_substr);
            }
        }ind_end;
        ind_beg(amc::_db_c_substr_field_curs, subfield, amc::_db){
            int min = 0;
            int max = 32;
            for(int i = 0; i <= ch_N(subfield.expr.value) - 3 ; i += 3){
                int mid = (min + max ) / 2;
                char dir = ch_Getary(subfield.expr.value)[i+2];
                min = (dir == 'R') ? mid : min;
                max = (dir == 'L') ? mid : max;
            }
            subfield.range = (u64(1) << max)  - ((u64)1 << min);
        }ind_end;
        amc::c_substr_field_QuickSort();
        GenerateSetForCoveredTrees(*field, 0, -1);
    }
}

// -----------------------------------------------------------------------------

// True if deleting a row of FIELD's ctype deletes the rows FIELD holds (dmmeta.cascdel delchild:Y)
bool amc::DelchildQ(amc::FField &field) {
    return field.c_cascdel && field.c_cascdel->delchild;
}

// -----------------------------------------------------------------------------

// True if deleting the row FIELD holds deletes FIELD's parent (dmmeta.cascdel delparent:Y)
bool amc::DelparentQ(amc::FField &field) {
    return field.c_cascdel && field.c_cascdel->delparent;
}

// -----------------------------------------------------------------------------

// True if ReadFieldExpr for the field
bool amc::HasReadExprQ(amc::FField &field) {
    return field.ctype_read || amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"ReadStrptrMaybe"));
}

// -----------------------------------------------------------------------------

// Return a bool expression reading field FIELD in struct PARENT from value STRVAL, or FALSE
// if impossible.
tempstr amc::ReadFieldExpr(amc::FField &field, algo::strptr parent, algo::strptr strval) {
    tempstr ret;
    if (field.ctype_read) {
        ret << field.cpp_type<<"_ReadStrptrMaybe("<<parent<<"."<<name_Get(field)<<", "<<strval<<")";
    } else if (amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"ReadStrptrMaybe"))) {
        ret << name_Get(field)<<"_ReadStrptrMaybe("<<ParentArgExpr(*field.p_ctype,parent,true)<<strval<<")";
    } else if (field.c_cppfunc && field.c_cppfunc->print) {
        ret << "true"; // TODO support set
    } else {
        ret << "false";
    }
    return ret;
}
