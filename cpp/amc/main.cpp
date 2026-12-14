// Copyright (C) 2024-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2013 AlgoEngineering LLC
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
// Source: cpp/amc/main.cpp -- Main driver
//
// Algo Model Compiler (AMC)

#include "include/amc.h"
#include "include/gen/report_gen.h"

// -----------------------------------------------------------------------------

// Whether a value of CTYPE must be destroyed rather than forgotten.  gen_plaindata
// computes the flag: an owning field, a Cleanup callback, a cascdel dependent, or
// an index the record must unlink from.
bool amc::HasDtorQ(amc::FCtype &ctype) {
    return ctype.has_dtor;
}

// -----------------------------------------------------------------------------

//
bool amc::CanCopyQ(amc::FCtype &ctype) {
    amc::FCtype *fldbase = GetBaseType(ctype,NULL);
    bool can_copy = fldbase && zd_varlenfld_EmptyQ(*fldbase) && zd_varlenfld_EmptyQ(ctype);
    if (fldbase) {
        ind_beg(amc::ctype_c_field_curs, fld, *fldbase) {
            if (ValQ(fld)) {
                can_copy &= !CopyPrivQ(*fld.p_arg);
            }
        }ind_end;
    }
    return can_copy;
}

// -----------------------------------------------------------------------------

// Return TRUE if field is a padding field with no semantic significance
bool amc::PadQ(amc::FField &field) {
    return field.arg == "pad_byte";
}

// -----------------------------------------------------------------------------

bool amc::CanDeleteQ(amc::FCtype &ctype) {
    amc::FField *inst=FirstInst(ctype);
    return
        !GlobalQ(ctype)
        && inst
        && inst->p_reftype->del
        && !inst->c_fnoremove;
}

// -----------------------------------------------------------------------------

// Return FIELD's Lenfld, or NULL when it is not one.
amc::FLenfld *amc::GetLenfld(amc::FField &field) {
    amc::FLenfld *lenfld = field.p_ctype->c_lenfld;
    return lenfld && lenfld->p_field == &field ? lenfld : NULL;
}

// -----------------------------------------------------------------------------

// Compose the expression deleting child pointer CHILDREF of FIELD in the scope of
// parent PARENTREF.
tempstr amc::DeleteExpr(amc::FField &field, strptr parentref, strptr childref) {
    return DeleteCtypeExpr(*field.p_arg, parentref, childref);
}

// -----------------------------------------------------------------------------

// Compose the expression deleting CHILDREF, a row of CTYPE, through the first pool of
// CTYPE, in the scope of parent PARENTREF; empty when CTYPE has no pool.
tempstr amc::DeleteCtypeExpr(amc::FCtype &ctype, strptr parentref, strptr childref) {
    amc::FField *inst = FirstInst(ctype);
    tempstr ret;
    if (inst) {
        bool global = GlobalQ(*inst->p_ctype);
        ret << name_Get(*inst) << "_Delete()";
        if (!global) {
            AddArg(ret, parentref);
        }
        AddArg(ret,childref);
    }
    return ret;
}

// -----------------------------------------------------------------------------

amc::FField *amc::GetViafld(amc::FXref &xref) {
    amc::FField *field=NULL;
    if (xref.p_viafld != xref.p_keyfld && xref.p_viafld->field != "") {
        field=xref.p_viafld;
    }
    return field;
}

// -----------------------------------------------------------------------------

amc::FField *amc::GetKeyfld(amc::FXref &xref) {
    amc::FField *field=NULL;
    if (xref.p_keyfld->field != "") {
        field=xref.p_keyfld;
    }
    return field;
}

// -----------------------------------------------------------------------------

void amc::BeginNsBlock(cstring &out, amc::FNs &ns, strptr tag) {
    tempstr comment;
    if (tag == "") {
        comment << "gen:"<<amc::_db.cur_gen;
    } else {
        comment = tag;
    }
    if (ch_N(ns.ns)) {
        out<<"namespace "<<ns.ns<<" { // "<<comment<<eol;
    }
}

// -----------------------------------------------------------------------------

void amc::EndNsBlock(cstring &out, amc::FNs &ns, strptr tag) {
    tempstr comment;
    if (tag == "") {
        comment << "gen:"<<amc::_db.cur_gen;
    } else {
        comment = tag;
    }
    if (ch_N(ns.ns)) {
        out<<"} // "<<comment << eol;
    }
}

// -----------------------------------------------------------------------------

bool amc::PtrQ(amc::FField &field) {
    return field.reftype == dmmeta_Reftype_reftype_Ptr
        || field.reftype == dmmeta_Reftype_reftype_Upptr;
}

// -----------------------------------------------------------------------------

// make sure CTYPE is forward-declared in NS
void amc::AddFwdDecl(amc::FNs &ns, amc::FCtype &ctype) {
    // skip extern types that are not structs (e.g. typedefs like algo.strptr)
    bool dominated = ctype.c_cextern && !ctype.c_cextern->isstruct;
    if (ns_Get(ctype) != "" && !dominated) {
        amc::ind_fwddecl_GetOrCreate(tempstr()<<ns.ns<<"."<<ctype.ctype);
        amc::c_cppincl_ScanInsertMaybe(ns, *ctype.p_ns);
    }
}

// -----------------------------------------------------------------------------

tempstr amc::Refto(strptr s) {
    return tempstr()<<s<<"&";
}

// -----------------------------------------------------------------------------

tempstr amc::ConstRefto(strptr s) {
    return tempstr()<<"const "<<s<<"&";
}

// -----------------------------------------------------------------------------

tempstr amc::Castto(strptr type, strptr expr) {
    tempstr ret;
    if (amc::IdentQ(type)) {
        ret << type;
    } else {
        ret << "(" << type << ")";
    }
    return ret << "(" << expr << ")";
}

// -----------------------------------------------------------------------------

bool amc::CastsToU64Q(amc::FField& field){
    amc::FCtype &ctype = *field.p_arg;
    return ctype.c_bltin && ctype.c_bltin->likeu64;
}

// True if ctype is instantiated through a memory pool.
bool amc::HasPoolQ(amc::FCtype &ctype) {
    bool ret=false;
    ind_beg(amc::ctype_zd_access_curs,access,ctype) {
        if (access.p_reftype->isval) {
            ret=true;
        }
    }ind_end;
    return ret;
}

bool amc::HasFinputsQ(amc::FNs &ns) {
    bool ret=false;
    ind_beg(amc::ns_c_ctype_curs, ctype,ns) {
        amc::FField *inst = FirstInst(ctype);
        if (inst && inst->c_finput) {
            ret=true;
            break;
        }
    }ind_end;
    return ret;
}

tempstr amc::PkeyCppident(algo::Tuple &tuple) {
    tempstr ret;
    algo::Attr *attr = &attrs_qFind(tuple,0);
    amc::strptr_PrintCppIdent(attr->value,ret,true);
    return ret;
}

// -----------------------------------------------------------------------------

amc::FField *amc::FirstInst(amc::FCtype &ctype) {
    return zd_inst_First(ctype);
}

// -----------------------------------------------------------------------------

// Return TRUE if FSTEP executes directly from the scheduling Step function; an
// indirect step is called through a Timehook.
bool amc::DirectStepQ(amc::FFstep &fstep) {
    return fstep.steptype == dmmeta_Steptype_steptype_Callback
        || fstep.steptype == dmmeta_Steptype_steptype_Extern
        || fstep.steptype == dmmeta_Steptype_steptype_Inline
        || fstep.steptype == dmmeta_Steptype_steptype_InlineOnce
        || fstep.steptype == dmmeta_Steptype_steptype_InlineRecur;
}

// -----------------------------------------------------------------------------

bool amc::ExternStepQ(amc::FFstep &fstep) {
    return fstep.steptype == dmmeta_Steptype_steptype_Callback
        || fstep.steptype == dmmeta_Steptype_steptype_Extern;
}

// -----------------------------------------------------------------------------

// True if FSTEP is called from algo_lib's armed mask: its own bit, set by Arm and
// cleared by Disarm, picks the passes it runs in.
bool amc::ArmedStepQ(amc::FFstep &fstep) {
    return fstep.steptype == dmmeta_Steptype_steptype_Armed;
}

// Return the name of the algo_lib field holding the armed bits of FSTEP's band:
// step_armed for the work band, step_armed_idle for the idle band.
tempstr amc::ArmedMaskName(amc::FFstep &fstep) {
    return tempstr() << (fstep.stepband == amc::amcdb_stepband_idle ? "step_armed_idle" : "step_armed");
}

// Return the name of the algo_lib table that holds the calls of FSTEP's band, by bit.
tempstr amc::ArmedCallName(amc::FFstep &fstep) {
    return tempstr() << (fstep.stepband == amc::amcdb_stepband_idle ? "step_call_idle" : "step_call");
}

// -----------------------------------------------------------------------------

// add text to c++ body of class
void amc::InsStruct(algo_lib::Replscope &R, amc::FCtype *ctype, const algo::strptr &text) {
    algo_lib::Ins(&R,ctype->body,text);
    // the lines a field adds to its own ctype make up its group under amc -fixpad
    amc::FField *field = amc::_db.genctx.p_field;
    if (field && field->p_ctype == ctype) {
        algo_lib::Ins(&R,field->member,text);
    }
}

// Insert a variable declaration into the struct body of CTYPE.
// NOTE: the Init function must initialize the field; the constructor does not.
void amc::InsVar(algo_lib::Replscope &R, amc::FCtype *ctype, const algo::strptr &type, const algo::strptr &name, const algo::strptr &dflt, const algo::strptr &comment) {
    // A member that a field of another ctype adds (a list or index link) goes to the link block,
    // which follows the own fields (MergeLinkBody), so the own fields keep the order of their rows.
    amc::FField *field = amc::_db.genctx.p_field;
    bool own = !field || field->p_ctype == ctype;
    tempstr t;
    t << Subst(R,type)
      << " \t" << Subst(R,name) << ";"
      << " \t// ";
    if (dflt.n_elems > 0) {
        t << "  "<<dflt<<"  ";
    }
    t << Subst(R,comment);
    t << eol;
    (own ? ctype->body : ctype->body_link) << t;
    // the lines a field adds to its own ctype make up its group under amc -fixpad
    if (field && own) {
        field->member << t;
    }
}

// True if ctype can be read from string
bool amc::ConstructFromStringQ(amc::FCtype &ctype) {
    // char can't be constructed from strptr, have to use _ReadStrptr
    return StringQ(ctype) && ctype.ctype != "char";
}

bool amc::HasRemoveLastQ(amc::FReftype &reftype) {
    return amc::ind_tfunc_Find(amcdb::Tfunc_Concat_tclass_name(reftype.reftype,"RemoveLast")) != NULL;
}

bool amc::GenThrowQ(amc::FNs &ns) {
    return !ns.c_nsx  || ns.c_nsx->genthrow;
}

// -----------------------------------------------------------------------------

amc::FThash *amc::PrimaryIndex(amc::FCtype &ctype) {
    amc::FThash *idx=NULL;
    ind_beg(amc::ctype_zs_xref_curs,xref,ctype) {
        bool good = xref.p_field->reftype == dmmeta_Reftype_reftype_Thash;
        good &= GlobalQ(*xref.p_field->p_ctype);
        good &= xref.inscond.value == "true";
        if (good) {
            idx=xref.p_field->c_thash;
            break;
        }
    }ind_end;
    return idx;
}

// -----------------------------------------------------------------------------

// Compute the expression casting FIELD's default to the stored value: the field's
// cpp_type, or the fcast expression when it has one.
tempstr amc::Initcast(amc::FField &field) {
    amc::FCtype& valtype = *(field).p_arg;
    tempstr cast_type;
    // cast type
    if (c_field_N(valtype)>0 && c_field_Find(valtype,0)->c_fcast) {
        cast_type = c_field_Find(valtype,0)->c_fcast->expr;
    }
    if (!ch_N(cast_type)) {
        cast_type = valtype.cpp_type;
    }
    bool ident = amc::IdentQ(cast_type);
    if (!ident) {
        cast_type = tempstr() << "(" << cast_type << ")";
    }
    return cast_type;
}

// -----------------------------------------------------------------------------

// Emit a statement printing FIELD of the record PARENTNAME into the string STRNAME:
// the field's own Print function when one exists (parent argument collapsed by
// ParentArgExpr for a global), else the field type's Print.
void amc::GenPrintStmt(cstring &out, amc::FCtype &parenttype, amc::FField &field, strptr strname, strptr parentname) {
    if (amc::FFunc* func = amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"Print"))) {
        vrfy(!func->ismacro, tempstr()<<"invalid macro print function "<<func->func);
        out << ns_Get(*field.p_ctype) << "::"
            << name_Get(field)
            << "_Print("<<ParentArgExpr(*field.p_ctype,parentname,true)<<strname<<");\n";
    } else {
        out << name_Get(*field.p_arg)
            <<"_Print("<<FieldvalExpr(&parenttype,field,parentname) <<", "<<strname<<");\n";
    }
}

// -----------------------------------------------------------------------------

bool amc::FldfuncQ(amc::FField &field) {
    return field.c_cppfunc || field.c_substr || field.c_falias;
}

bool amc::PoolVarlenQ(amc::FField &field) {
    bool pool_varlen  = field.reftype == dmmeta_Reftype_reftype_Lpool;
    pool_varlen      |= field.reftype == dmmeta_Reftype_reftype_Malloc;
    pool_varlen      |= field.reftype == dmmeta_Reftype_reftype_Blkpool;
    return pool_varlen;
}

bool amc::BlkpoolQ(amc::FField &field) {
    bool ret = field.reftype == dmmeta_Reftype_reftype_Blkpool;
    return ret;
}

bool amc::FieldStringQ(amc::FField &field) {
    return field.p_arg->c_cstr && field.arg != "char";
}

bool amc::FieldNumericQ(amc::FField &field) {
    return !FieldStringQ(field);
}

// Convert constant string to case label
// RHS       string to convert (1..8 chars)
// RETURN    constant string converted to switch case label
// !!! experimental -  export from amc_enum.cpp to amc_pool.cpp
tempstr amc::ConstStringToCaseLabel(strptr rhs) {
    vrfy_(rhs.n_elems >  0 && rhs.n_elems <= 8);
    tempstr ret;
    if (rhs.n_elems == 1) {
        char_PrintCppSingleQuote(rhs[0], ret);
    } else {
        ret << "LE_STR" << rhs.n_elems << "(" ;
        algo::ListSep ls(",");
        for (int i=0; i<rhs.n_elems; i++) {
            ret << ls;
            char_PrintCppSingleQuote(rhs[i],ret);
        }
        ret << ")";
    }
    return ret;
}

// Convert variable string to to switch value
// NAME          variable name
// LEN           length of string (1..8 chars)
// RETURN        variable string converted to switch value
tempstr amc::VarStringToInteger(strptr name, i32 len) {
    vrfy_(len >  0);
    vrfy_(len <= 8);
    tempstr ret;
    u32 offset = 0 ;
    algo::ListSep ls("|");
    while (len) {
        tempstr off1;
        tempstr off8;
        tempstr x;
        if (offset) {
            off1 << "+" << offset;
            off8 << "<<"<< offset*8;
        }
        if        (len >= 8) { x <<     "algo::ReadLE64("<< name << ".elems"<<off1<<")";  len -= 8; offset += 8;
        } else if (len >= 4) { x << "u64(algo::ReadLE32("<< name << ".elems"<<off1<<"))"; len -= 4; offset += 4;
        } else if (len >= 2) { x << "u64(algo::ReadLE16("<< name << ".elems"<<off1<<"))"; len -= 2; offset += 2;
        } else if (len >= 1) { x << "u64("<< name << "["<<offset<<"])";             len -= 1; offset += 1;
        }
        if (off8.ch_n > 0) {
            ret << ls << "(" << x << off8 << ")";
        } else {
            ret << ls << x ;
        }

    }
    return ret;
}

// -----------------------------------------------------------------------------

// The builtin CTYPE stands for, as a bltin id.  A ctype whose single field is a Val
// stands for what that field holds, so algo.Uint32 stands for u32, through a chain
// of wrappers.  True when the chain ends at a builtin amc knows by name (the name
// is the authority, not the amcdb.bltin row), false at a struct.  A chain can close
// on itself (a ctype whose Val names itself, or a pair), so the descent is capped,
// and a chain that hits the cap names no builtin.  The callers report that field
// by field before the size computation reports the cycle;
// test/amc/bad_size_cycle.ssim covers each shape, so the run stays a diagnostic.
bool amc::GetBltinId(amc::FCtype& _ctype, amc::BltinId &bltin_id) {
    amc::FCtype *ctype = &_ctype;
    int niter = 0;
    while (niter < 100 && c_field_N(*ctype) == 1 && c_field_Find(*ctype,0)->reftype == dmmeta_Reftype_reftype_Val) {
        ctype = c_field_Find(*ctype,0)->p_arg;
        niter++;
    }
    bool retval = false;
    if (niter < 100) {
        retval = value_SetStrptrMaybe(bltin_id,ctype->ctype);
    }
    return retval;
}

// -----------------------------------------------------------------------------

// Why a value of integer builtin CTYPE stands for cannot move in and out of CTYPE,
// as a sentence naming what is missing; empty when it moves both ways.
// A field declared with a wrapper ctype stores the wrapper, while range checks,
// scale factors and parse results are arithmetic on the builtin, so generators
// convert both ways.  Out of the wrapper is the operator dmmeta.fcast generates;
// into it is the fieldwise constructor, from a dmmeta.cpptype row asking for one.
// With only one of the two the generated code names the other anyway, so the
// answer names the missing one and the generator reports the field instead of
// emitting C++ that does not compile.
// The constructor takes one argument of the field's own type, so it converts from
// the builtin only when the builtin is what the one field holds.  A chain of two
// wrappers converts from the inner wrapper.  The builtin itself needs no
// conversion, and is the empty answer.
tempstr amc::BadBltinCast(amc::FCtype &ctype) {
    tempstr retval;
    amc::BltinId bltin_id(amc_BltinIdEnum(0));
    if (!value_SetStrptrMaybe(bltin_id, ctype.ctype)) {
        amc::FField *field = c_field_N(ctype) == 1 ? c_field_Find(ctype,0) : NULL;
        bool direct = field != NULL
            && field->reftype == dmmeta_Reftype_reftype_Val
            && value_SetStrptrMaybe(bltin_id, field->p_arg->ctype);
        if (!direct) {
            retval << "ctype stands for the builtin only through another ctype; one Val field over the builtin converts";
        } else {
            tempstr need;
            algo::ListSep ls(" and ");
            if (!field->c_fcast) {
                need << ls << "dmmeta.fcast to read the builtin value out of it";
            }
            if (!amc::FieldwiseCtorQ(ctype)) {
                need << ls << "dmmeta.cpptype ctor:Y to construct one from a builtin value";
            }
            if (ch_N(need)) {
                retval << "ctype needs " << need;
            }
        }
    }
    return retval;
}

// -----------------------------------------------------------------------------

// Numeric range of CTYPE as u64 bit patterns; CTYPE may wrap the bltin in a chain
// of single-Val-field ctypes.  The resolved bltin id fixes bounds and signedness,
// so a signed integer named by a universe lacking its amcdb.bltin row still gets
// signed range checks.  Types with a range are the fixed-width integers, u8 through
// i64.  Return false for the rest (bool, char, pad_byte, u128, float, double) and
// hand back the widest signed bounds, which bound nothing, so each generator that
// needs a range rejects the field first (gen_check_lenfld, tclass_Dec,
// tclass_Numstr) and the run exits nonzero.
bool amc::GetMinMax(amc::FCtype& _ctype, u64 &min, u64 &max, bool &issigned) {
    amc::BltinId bltin_id(amc_BltinIdEnum(0));
    bool known = GetBltinId(_ctype, bltin_id);
    issigned = false;
    if (known) {
        switch (bltin_id.value) {
        case amc_BltinId_u8:      min = 0;                  max = 0xff;                               break;
        case amc_BltinId_i8:      min = 0xffffffffffffff80; max = 0x7f;               issigned=true;  break;
        case amc_BltinId_u16:     min = 0x00;               max = 0xffff;                             break;
        case amc_BltinId_i16:     min = 0xffffffffffff8000; max = 0x7fff;             issigned=true;  break;
        case amc_BltinId_u32:     min = 0x00000000;         max = 0xffffffff;                         break;
        case amc_BltinId_i32:     min = 0xffffffff80000000; max = 0x7fffffff;         issigned=true;  break;
        case amc_BltinId_u64:     min = 0x0000000000000000; max = 0xffffffffffffffff;                 break;
        case amc_BltinId_i64:     min = 0x8000000000000000; max = 0x7fffffffffffffff; issigned=true;  break;
        default:                  known = false;            break;
        }
    }
    if (!known) {
        min = 0x8000000000000000;
        max = 0x7fffffffffffffff;
        issigned = true;
    }
    return known;
}

// -----------------------------------------------------------------------------

// Query whether FIELD's type is passed by value; see gen_cheapcopy.
bool amc::CheapCopyQ(amc::FField &field) {
    return field.p_arg->cheap_copy;
}

bool amc::HasFcast(amc::FCtype& ctype){
    int result =false;
    ind_beg(amc::ctype_c_field_curs,field,ctype) if(field.c_fcast) {
        result=true;
    }ind_end;
    return result;
}

// Determine if ctype should have a private constructor.  A type may reach itself through a
// Tary, which holds its elements by pointer (OTLP AnyValue through ArrayValue): the inner
// visit then answers false and the outer one decides.  A walk that returns to a type with
// no Tary on its path is a cycle of by-value fields, an error.  FDb.copypriv_tary counts
// the path's Tary fields, so a walk that enters a by-value cycle through a Tary does not
// report it.  A walk stops at the first field that makes its type copy-private, so it may
// end before the field that closes a cycle; gen_compute_size reports every by-value cycle
// (amc.size_cycle), so this check is the early one, never the only one.
bool amc::CopyPrivQ(amc::FCtype &ctype) {
    bool copy_priv=false;
    bool revisit = ctype.in_copy_priv;
    vrfy(!revisit || amc::_db.copypriv_tary > 0, tempstr()<<"circular type definition in "<<ctype.ctype);
    ctype.in_copy_priv = true;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (!copy_priv && !revisit) {
        if (field.reftype == dmmeta_Reftype_reftype_Global) {
            copy_priv = true;
        } else if (DispRefQ(field) && (field.c_xref || amc::DelchildQ(field))) {
            copy_priv = true;// a copy would make two owners or two index entries of one member
        } else if (field.p_reftype->isval) {
            bool tary = field.reftype == dmmeta_Reftype_reftype_Tary;
            amc::_db.copypriv_tary += tary;
            if (CopyPrivQ(*field.p_arg)) {
                copy_priv = true;
            }
            amc::_db.copypriv_tary -= tary;
        } else if (field.reftype == dmmeta_Reftype_reftype_Regx || field.reftype == dmmeta_Reftype_reftype_RegxSql) {
        } else if (!field.p_reftype->cancopy) {
            copy_priv = true;
        } else if (field.c_xref != NULL) {
            copy_priv = true;
        } else if (amc::DelchildQ(field)) {
            copy_priv = true;
        } else if (amc::FindFfunc(field, amcdb_cbtype_Cleanup) != NULL) {
            copy_priv = true;
        } else if (amc::FindFfunc(field, amcdb_cbtype_Userinit) != NULL) {
            copy_priv = true;
        }
    }ind_end;
    ctype.in_copy_priv = revisit;
    return copy_priv;
}

// Return the c++ type of FCtype's rowid: u64, or the type of the field marked rowid.
tempstr amc::EvalRowid(amc::FCtype &ctype) {
    tempstr rowid("u64");
    ind_beg(amc::ctype_c_field_curs,field,ctype) if (field.c_rowid) {
        if(CastsToU64Q(field) || HasFcast(*field.p_arg)){
            rowid = field.p_arg->cpp_type;
        }
    }ind_end;
    return rowid;
}

// True if CTYPE is a global, with a single instance of type Global.
bool amc::GlobalQ(amc::FCtype &ctype) {
    bool retval=false;
    ind_beg(amc::ctype_zd_inst_curs,inst,ctype) {
        if (inst.reftype == dmmeta_Reftype_reftype_Global) {
            retval=true;
            break;
        }
    }ind_end;
    return retval;
}

// -----------------------------------------------------------------------------

// Append to OUT the instname of a ctype named NAME (no namespace): the lower_under
// form of the name, with a leading F dropped (FTarget gives target).  A word
// boundary is a capital after a lowercase letter or digit, so AbcDef is abc_def and
// H2Stream is h2_stream, while a run of capitals has none and ABCDef is abcdef.
// The instname depends on the name alone, so moving a field row changes struct layout
// and never a generated identifier.
void amc::strptr_PrintInstname(algo::strptr name, algo::cstring &out) {
    bool poolmark = elems_N(name) > 1 && name.elems[0] == 'F' && algo_lib::UpperCharQ(name.elems[1]);
    algo::strptr_PrintLowerUnder(poolmark ? ch_RestFrom(name,1) : name, out);
}

// -----------------------------------------------------------------------------

// The name CTYPE contributes to a generated identifier (a trace counter, static
// hook function, hook ctype, ptrary membership field).  It derives from the ctype's
// own name, so it does not depend on which fields instantiate the ctype or in what
// order.  The result is stored on the ctype and derived on first read, because
// gen_trace composes an identifier from an instname and runs sixth, while gen_proc,
// gen_msgcurs and gen_clonefconst create ctypes much later, and ResetVars asks for
// the instname of every one.
strptr amc::Instname(amc::FCtype &ctype) {
    if (!ch_N(ctype.instname)) {
        amc::strptr_PrintInstname(name_Get(ctype), ctype.instname);
    }
    return ctype.instname;
}

// -----------------------------------------------------------------------------

// The name of the variable holding a record of CTYPE.  A global ctype is held by
// the namespace global, named by the instname behind an underscore: _db.  Any other
// record is held by the field that instantiates it, which the instname names.
// Build path-like identifiers from this and not the instname alone, because the
// underscore belongs to the global's name: a trace counter over the malloc pool is
// _db.trace.alloc__db_malloc, and the metric layer recovers the pool's name by
// stripping the three leading components.
tempstr amc::Varname(amc::FCtype &ctype) {
    tempstr ret;
    if (GlobalQ(ctype)) {
        ret << "_";
    }
    ret << Instname(ctype);
    return ret;
}

// -----------------------------------------------------------------------------

// The name a generated function body uses for a record of CTYPE.  A global ctype
// has one record, named directly as the namespace global (_db).  Any other record
// is the function's first argument, named parent in every generated function.  One
// fixed word is safe where a ctype-derived name is not: lib_sqlite.FRow's body
// aliases its argument to row, so a parameter also called row would shadow it, and
// 33 ctypes in the tree would collide the same way.  A single reserved word also
// lets the Atree child Init and the ctype's own Init write the same parameter by
// construction.
tempstr amc::Refname(amc::FCtype &ctype) {
    tempstr refname;
    if (GlobalQ(ctype)) {
        refname << Varname(ctype);
    } else {
        refname << "parent";
    }
    return refname;
}

// -----------------------------------------------------------------------------

// Returns TRUE if the field is an inline value, except for Varlen and Opt
bool amc::ValQ(amc::FField &field) {
    return field.reftype == dmmeta_Reftype_reftype_Val
        || field.reftype == dmmeta_Reftype_reftype_Inlary
        || field.reftype == dmmeta_Reftype_reftype_Smallstr;
}

// -----------------------------------------------------------------------------

bool amc::ComputedFieldQ(amc::FField &field) {
    return field.c_typefld || GetLenfld(field);
}

// -----------------------------------------------------------------------------

tempstr amc::char_ToCppSingleQuote(char c) {
    tempstr out;
    char_PrintCppSingleQuote(c,out);
    return out;
}

// -----------------------------------------------------------------------------

// Return the separator of array FIELD, or 0 (NUL) if there is none.
char amc::GetSep(amc::FField &field) {
    char ret = 0;
    amc::FCfmt *cfmt = FindStringRead(*field.p_ctype);
    if (cfmt && cfmt->sep != "") {
        ret = cfmt->sep.ch[0];
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Evaluate the SSIM attribute described by FIELD in TUPLE.
tempstr amc::EvalAttr(Tuple &tuple, amc::FField &field) {
    tempstr ret;
    if (amc::FSubstr *substr = field.c_substr) {
        tempstr val(attr_GetString(tuple, name_Get(*substr->p_srcfield)));
        ret = Pathcomp(val, substr->expr.value);// ((a=Pathcomp(a,expr) would be an error)
    } else {
        ret = attr_GetString(tuple, name_Get(field));
    }
    return ret;
}

// -----------------------------------------------------------------------------

i32 amc::WidthMin(amc::FField &field) {
    i32 ret;
    if (field.c_inlary) {
        ret = field.c_inlary->min;
    } else {
        ret = 1;
    }
    return ret;
}

i32 amc::WidthMax(amc::FField &field) {
    i32 ret;
    if (field.c_inlary) {
        ret = field.c_inlary->max;
    } else {
        ret = 1;
    }
    return ret;
}

bool amc::IdentQ(strptr type) {
    bool ident = true;
    frep_(i,elems_N(type)) {
        ident = ident && (algo_lib::IdentCharQ(type[i]) || type[i] == ':');
    }
    return ident;
}

// Byte size of FIELD's storage: the arg's byte size (Ctype_Nbit) times the inline
// array multiple.  Before gen_compute_size runs, a non-builtin arg reports 0.  i64
// because an uncapped csize times a multiple can exceed i32.
i64 amc::Field_Sizeof(amc::FField &field) {
    return amc::Ctype_Nbit(*field.p_arg)/8 * amc::WidthMax(field);
}

// Remove naming layers from CTYPE: while it holds a single val field, descend, then
// return the basic type.  A layer with more than one such field names no single type
// below it, and the answer is DFLT.  Layers can close on themselves (a Val naming
// its own ctype, or a pair), so the descent is capped, and a chain that hits the
// cap answers DFLT too.  Every caller handles DFLT, so a cyclic ctype is left to the
// schema checks, which name each field and the cycle itself.
// test/amc/bad_size_cycle.ssim pins both as diagnostics.
amc::FCtype *amc::StripWrappers(amc::FCtype &ctype, amc::FCtype *dflt) {
    amc::FCtype *parent = &ctype;
    amc::FCtype *retval = dflt;
    bool done = false;
    int niter = 0;
    while (!done && niter < 100) {
        amc::FCtype *layer = NULL;
        bool ambig = false;
        ind_beg(amc::ctype_c_field_curs, field, *parent) {
            if (field.reftype == dmmeta_Reftype_reftype_Val || field.reftype == dmmeta_Reftype_reftype_Inlary) {
                ambig = ambig || layer != NULL;
                layer = field.p_arg;
            }
        }ind_end;
        if (ambig) {
            done = true;// two or more fields -- no match
        } else if (layer == NULL) {
            retval = parent;
            done = true;
        } else {
            parent = layer;
            niter++;
        }
    }
    return retval;
}

bool amc::FixaryQ(amc::FField &field) {
    return field.reftype == dmmeta_Reftype_reftype_Inlary && field.c_inlary->min == field.c_inlary->max;
}

// Return the parent-argument prefix for a call to an accessor of CTYPE (Get, Set,
// ReadStrptrMaybe, Set<Present>, the pmask bitset accessors).  A global CTYPE has
// one instance, reached through the namespace global, so its accessors take no
// parent and the result is empty.  Otherwise it is PARENT, then ", " when COMMA is
// set (further arguments follow).
tempstr amc::ParentArgExpr(amc::FCtype &ctype, strptr parent, bool comma) {
    tempstr ret;
    if (!GlobalQ(ctype)) {
        ret << parent;
        if (comma) {
            ret << ", ";
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the C++ expression accessing the 'value' of FIELD given parent reference
// PARNAME.  A NULL CTYPE means FIELD.P_CTYPE.  The field may be immediate in CTYPE
// or in one of its Val fields, and the search must find exactly one match.  A Get
// function yields its call.  Results are like:
//     parent.subfield.field
//     parent.field
//     field_Get(parent)
//     field_Get(parent.subfield)
tempstr amc::FieldvalExpr(amc::FCtype *ctype, amc::FField &field, strptr parname, strptr fldname DFLTVAL(strptr())) {
    cstring name(fldname);
    if (!ch_N(name)) {
        name = name_Get(field);
    }
    tempstr ret;
    bool need_get = field.c_fbigend || FldfuncQ(field) || field.c_bitfld;
    tempstr path;
    // compute subfield access path
    int nfound = 0;
    if (!ctype) {
        nfound = 1;
    }
    // search direct fields
    if (nfound == 0) {
        ind_beg(amc::ctype_c_field_curs,child,*ctype) if (nfound==0) {
            if (&child==&field) {
                nfound++;
                break;
            }
        }ind_end;
    }
    // search parent fields
    amc::FCtype *base=NULL;
    if (ctype) {
        base = amc::GetBaseType(*ctype,NULL);
        if (base) {
            ind_beg(amc::ctype_c_field_curs,child,*base) {
                if (&child==&field) {
                    nfound++;
                    break;
                }
            }ind_end;
        }
    }
    // search fields one level deep; keep going after a match, because a second match
    // makes the selection ambiguous
    if (nfound == 0) {
        ind_beg(amc::ctype_c_field_curs,child,*ctype) {
            ind_beg(amc::ctype_c_field_curs,subchild,*child.p_arg) if (&subchild==&field) {
                if (parname != "") {
                    path << ".";
                }
                path << name_Get(child);
                nfound++;
            }ind_end;
        }ind_end;
        if (base) {
            vrfy(ctype->fields_cloned, "bad call to FieldvarExpr before fields were cloned");
        }
    }
    if (!nfound) {
        prerr("amc.badref"
              <<Keyval("ctype",ctype->ctype)
              <<Keyval("field",field.field)
              <<Keyval("parname",parname)
              <<Keyval("comment","Value of field is undefined in the context of this ctype (reachable via parname)"));
        algo_lib::_db.exit_code++;
    }
    if (nfound > 1) {
        prerr("amc.badref"
              <<Keyval("ctype",ctype->ctype)
              <<Keyval("field",field.field)
              <<Keyval("comment","ambiguous reference -- more than one match"));
        algo_lib::_db.exit_code++;
    }
    // use the shortest form of accessing the field -- omit _Get if necessary
    if (need_get) {
        // with a non-empty path the accessor belongs to the subfield's ctype, and the parent
        // reference is a member access, never a global's collapsed accessor (ParentArgExpr)
        amc::FCtype *parctype = ctype ? ctype : field.p_ctype;
        tempstr parentarg;
        if (ch_N(path)) {
            parentarg << parname << path;
        } else {
            parentarg << ParentArgExpr(*parctype, parname, false);
        }
        ret << name<<"_Get("<<parentarg<<")";
    } else {
        if (parname != "" || path != "") {
            ret << parname << path << ".";
        }
        ret << name;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True when CTYPE's frame length is known only at runtime: a varlen tail or an Opt
// field appends bytes past the fixed portion.  Any other ctype occupies its fixed
// size, so every store of its length writes a value the generator computed.  This
// is amc's one predicate for "is this frame's length fixed": gen_check_lenfld, the
// Fmt* constructor, the TS Encode and the dispatch read consult it to decide
// whether a runtime total needs a guard.
bool amc::RuntimeFrameLenQ(amc::FCtype &ctype) {
    return !zd_varlenfld_EmptyQ(ctype) || ctype.c_optfld != NULL;
}

// -----------------------------------------------------------------------------

// Largest frame byte count the wire format admits.  A 3GiB frame in an unsigned
// 32-bit length word fits the word, but the reader reconstructs the total through
// LengthExpr in i32 and reads a negative length.  So the count a word can hold is
// not the count the format admits, and every backend must produce frames the other's
// reader can represent.  The narrower representation is the i32 the C++ reader uses,
// which is also every buffer size argument in the tree, so the domain is i32 and
// is stated here alone.  The C++ range guard drops its maximum term once the word
// covers this bound (LenfldCheckExpr), the message constructor refuses a total past
// it, and the TypeScript encoder throws at it.
u64 amc::FrameLenMax() {
    return 0x7fffffff;
}

// -----------------------------------------------------------------------------

// Return the C++ expression computing the total length of CTYPE accessible via NAME.
tempstr amc::LengthExpr(amc::FCtype &ctype, strptr name) {
    tempstr ret;
    ret << "i32(";
    if (ctype.c_lenfld) {
        // gen_check_lenfld rejects a scale<=0 lenfld and reports every offender in one run;
        // the expression built here for such a schema is never consumed
        ret << FieldvalExpr(&ctype, *ctype.c_lenfld->p_field, name);
        if (ctype.c_lenfld->scale != 1) {
            ret << " * " << ctype.c_lenfld->scale;
        }
        if (ctype.c_lenfld->extra > 0) {
            ret << " - " << ctype.c_lenfld->extra;
        } else if (ctype.c_lenfld->extra < 0) {
            ret << " + " << -ctype.c_lenfld->extra;
        }
    } else {
        ret << "sizeof("<<ctype.cpp_type<<")";
    }
    ret << ")";
    return ret;
}

// -----------------------------------------------------------------------------

// Return the C++ expression computing the total length of CTYPE accessible via
// NAME, in the i64 domain.  LengthExpr multiplies in the length word's own type, so
// a corrupt value wraps mod 2^N into a plausible total; here the word is widened to
// i64 first, so a caller validating an untrusted length word (InsertMaybe) sees the
// exact total.  The widening is exact only while the arithmetic fits i64: for a word
// wider than u32 the caller must bound the raw word first (InsertMaybe emits a
// generation-time bound).
tempstr amc::LengthExpr64(amc::FCtype &ctype, strptr name) {
    tempstr ret;
    if (ctype.c_lenfld) {
        ret << "i64(" << FieldvalExpr(&ctype, *ctype.c_lenfld->p_field, name) << ")";
        if (ctype.c_lenfld->scale != 1) {
            ret << " * " << ctype.c_lenfld->scale;
        }
        if (ctype.c_lenfld->extra > 0) {
            ret << " - " << ctype.c_lenfld->extra;
        } else if (ctype.c_lenfld->extra < 0) {
            ret << " + " << -ctype.c_lenfld->extra;
        }
    } else {
        ret << "i64(sizeof("<<ctype.cpp_type<<"))";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Max value LENFLD's word can store, as FieldMaxStore answers for the field: the arg
// type's max, clamped to the bits a Bitfld store keeps.  Return false when the arg
// resolves to no integer type; MAX then holds the widest-signed fallback, and
// gen_check_lenfld rejects the schema, so expressions built from it are never
// consumed.
bool amc::LenfldMaxStore(amc::FLenfld &lenfld, u64 &max) {
    return amc::FieldMaxStore(*lenfld.p_field, max);
}

// -----------------------------------------------------------------------------

// Largest frame byte total LENFLD can store: max word * scale - extra (the reader
// formula at the word's max).  Exact for a word within u32, which is every range an
// emitter guards; a wider word stores any total either backend meets (C++ i32, JS
// 2^53), so the formula, which could wrap u64, saturates.  gen_check_lenfld rejects
// an extra beyond the range, and the clamp keeps the reject-run expression harmless.
u64 amc::LenfldMaxLen(amc::FLenfld &lenfld) {
    u64 max = 0;
    amc::LenfldMaxStore(lenfld, max);// no numeric range: rejected by gen_check_lenfld
    u64 ret = 0xffffffffffffffff;
    if (max <= 0xffffffff) {
        ret = u64(i64_Max(i64(max) * lenfld.scale - lenfld.extra, 0));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True if a runtime byte total stored through LENFLD can fall below the smallest
// total the word represents, so the store numerator (total + extra) goes negative
// and wraps in the word's type.  A total of 1 through a u8 word with extra:-8 writes
// 249, and the reader reconstructs 257.  Only a negative extra whose magnitude
// exceeds the ctype's fixed size can do it, since a store site's smallest total is
// the fixed size.  gen_check_lenfld rejects the same shape where the total is the
// fixed size itself.
bool amc::LenfldLowGuardNeededQ(amc::FLenfld &lenfld) {
    amc::FCtype &ctype = *lenfld.p_field->p_ctype;
    return lenfld.extra < 0 && !ctype.size_unknown && i64(ctype.totsize_byte) + lenfld.extra < 0;
}

// -----------------------------------------------------------------------------

// True if a runtime byte total stored through LENFLD needs a guard: an indivisible
// total truncates (scale != 1), a total beyond the storable range wraps, and a
// total below the low end wraps (LenfldLowGuardNeededQ).  A scale-1 lenfld whose
// range covers FrameLenMax and whose fixed size covers its extra stores any total.
bool amc::LenfldGuardNeededQ(amc::FLenfld &lenfld) {
    return lenfld.scale != 1 || amc::LenfldMaxLen(lenfld) < amc::FrameLenMax() || amc::LenfldLowGuardNeededQ(lenfld);
}

// -----------------------------------------------------------------------------

// Append LENFLD's extra term to RET, the numerator of LENEXPR + extra: "+extra" for
// positive, "-|extra|" for negative, empty for zero.
static void AppendLenfldExtra(cstring &ret, amc::FLenfld &lenfld) {
    if (lenfld.extra > 0) {
        ret << "+" << lenfld.extra;
    } else if (lenfld.extra < 0) {
        ret << lenfld.extra;
    }
}

// -----------------------------------------------------------------------------

// Return the C++ boolean expression testing that LENEXPR, a total byte length, is
// representable in LENFLD.  (LENEXPR + extra) / scale truncates unless scale divides
// the numerator; a total beyond LenfldMaxLen wraps and frames a shorter message; a
// total below the low end (LenfldLowGuardNeededQ) wraps and frames a longer one.
// Emitters of a runtime-length store guard with it when LenfldGuardNeededQ.  Each
// term appears only where its failure is possible.
tempstr amc::LenfldCheckExpr(amc::FLenfld &lenfld, strptr lenexpr) {
    tempstr ret;
    algo::ListSep ls(" && ");
    if (amc::LenfldLowGuardNeededQ(lenfld)) {
        ret << ls << "(" << lenexpr << ") >= " << -lenfld.extra;
    }
    if (lenfld.scale != 1) {
        ret << ls << "(" << lenexpr;
        AppendLenfldExtra(ret, lenfld);
        ret << ") % " << lenfld.scale << " == 0";
    }
    u64 maxlen = amc::LenfldMaxLen(lenfld);
    if (maxlen < amc::FrameLenMax()) {
        ret << ls << "(" << lenexpr << ") <= " << maxlen;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the C++ expression for the value stored in LENFLD from LENEXPR, a total
// byte length: (LENEXPR + extra) / scale, the inverse of LengthExpr.
tempstr amc::LenfldStoreExpr(amc::FLenfld &lenfld, strptr lenexpr) {
    bool scaled = lenfld.scale != 1;
    tempstr ret;
    if (scaled) {
        ret << "(";
    }
    ret << lenexpr;
    AppendLenfldExtra(ret, lenfld);
    if (scaled) {
        ret << ") / " << lenfld.scale;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True if FIELD has no direct member to write: its value lives behind an accessor
// pair (fbigend, a bitfld slice, a fldfunc view), so a store goes through the
// generated $name_Set.  Codecs that manage side effects themselves (the kafka
// decoder, whose presence bits depend on the wire's null flag) route on this alone.
bool amc::NoDirectMemberQ(amc::FField &field) {
    return field.c_fbigend || FldfuncQ(field) || field.c_bitfld;
}

// -----------------------------------------------------------------------------

// True if CTYPE has the shape a wire enum codec (pb_type enum, thrifttype enum) compiles
// against: an fconst-carrying i32 'value' field.  The codec substitutes $fldval.value into
// the i32 varint calls of lib_pb or lib_thrift, whose only overload binds i32&, so another
// integer type generates code that does not compile.
bool amc::WireEnumQ(amc::FCtype &ctype) {
    bool ret = false;
    ind_beg(amc::ctype_c_field_curs,field,ctype) {
        if (name_Get(field) == "value" && c_fconst_N(field) > 0 && field.arg == "i32") {
            ret = true;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True if a wire decoder's store into FIELD names a function amc generates.  A
// singular field whose value lives behind an accessor is stored through its Set,
// and only three shapes have one: an fbigend, a bitfld, and a cppfunc with set:Y.  A
// substr, a falias and a cppfunc with set:N have a Get and no Set.  A repeated field
// is always storable, because the decoder appends through Alloc.  Pinned by comptest
// amc.BadPbufStore.
bool amc::WireStorableQ(amc::FField &field) {
    bool no_set = field.c_substr
        || field.c_falias
        || (field.c_cppfunc && !field.c_cppfunc->set);
    return field.reftype == dmmeta_Reftype_reftype_Tary || !no_set;
}

// -----------------------------------------------------------------------------

// True if a store through FIELD's generated Set already marks the field present in
// every pmask it belongs to.  Only the Val Set updates the pmask, and only for a
// field with a member of its own: a Bitfld's Set writes a slice of its source word
// and a fldfunc's Set goes through an accessor, neither of which touches a presence
// bit.
bool amc::SetMarksPresentQ(amc::FField &field) {
    return c_pmaskfld_member_N(field) > 0
        && field.reftype == dmmeta_Reftype_reftype_Val
        && !amc::FldfuncQ(field);
}

// -----------------------------------------------------------------------------

// True if a wire decoder's store into singular field FIELD must go through the
// generated Set and not into a member of the parent.  Two shapes need it.  A field
// with no member of its own (NoDirectMemberQ) offers only its accessor pair.  A
// field with fcond rows has a Set that moves the parent record between the lists its
// value selects, and a store into the member would leave that membership behind.
// A pmask membership also generates a Set, but the decoder marks presence itself
// through SetPresent (SetPresentForMember writes both, sibling-variant clear
// included), so such a field decodes into its member and is marked present after.
// Comptests amc.PbufStore and pbapi.DecodeOneof pin both halves.
bool amc::StoreViaSetQ(amc::FField &field) {
    return amc::NoDirectMemberQ(field) || c_fcond_N(field) > 0;
}

// -----------------------------------------------------------------------------

// True if a store to FIELD must go through $name_Set: it has no direct member
// (NoDirectMemberQ), or a Set exists for side effects (fcond membership, pmask
// presence).  Store sites that run after the record is xreffed (assignment, read
// fallbacks) route on this.  Init is the exception: it writes the raw member of a
// fresh record before XrefMaybe derives fcond membership and before the presence
// mask may be touched.
bool amc::AssignViaSetQ(amc::FField &field) {
    bool has_set = amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"Set"));
    return has_set || amc::NoDirectMemberQ(field);
}

// -----------------------------------------------------------------------------

// Return the C++ expression assigning VALUE to FIELD given parent reference
// PARNAME; NEEDS_CAST adds a cast to the target type.
tempstr amc::AssignExpr(amc::FField &field, strptr parname, strptr value, bool needs_cast, strptr fldname DFLTVAL(strptr())) {
    cstring name(fldname);
    if (!ch_N(name)) {
        name = name_Get(field);
    }
    tempstr ret;
    tempstr value_expr;
    if (needs_cast) {
        value_expr << field.cpp_type << "(";
        value_expr << value;
        value_expr << ")";
    } else {
        value_expr << value;
    }
    if (AssignViaSetQ(field)) {
        ret << name<<"_Set("<<ParentArgExpr(*field.p_ctype,parname,true)<<value_expr<<")";
    } else {
        if (elems_N(parname)>0 && parname[0] == '*') {
            ret << RestFrom(parname,1) << "->";
        } else {
            ret << parname << ".";
        }
        ret << name<<" = "<<value_expr;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Heuristically determine if the type is a string type; when in doubt, no.
bool amc::StringQ(amc::FCtype &ctype) {
    amc::FCtype *wrapped_type = &ctype;
    while (amc::c_datafld_N(*wrapped_type)==1) {
        wrapped_type = amc::c_datafld_Find(*wrapped_type, 0)->p_arg;
    }
    return wrapped_type->c_cstr != NULL;
}

// check if ctype has a string print function
bool amc::HasStringPrintQ(amc::FCtype &ctype) {
    if (ctype.ctype == "algo.strptr") {
        return true;
    }
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) if (cfmt.print) {
        if (strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_String) {
            return true;
        }
    }ind_end;
    return false;
}

// check if ctype has an argv print function
bool amc::HasArgvPrintQ(amc::FCtype &ctype) {
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) if (cfmt.print) {
        if (strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_Argv || strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_ArgvGnu) {
            return true;
        }
    }ind_end;
    return false;
}

// check if ctype has a string read function
bool amc::HasStringReadQ(amc::FCtype &ctype) {
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) if (cfmt.read) {
        if (strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_String) {
            return true;
        }
    }ind_end;
    return false;
}

bool amc::HasReadQ(amc::FCtype &ctype) {// check if ctype has a string read function
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) if (cfmt.read) {
        return true;
    }ind_end;
    return false;
}

bool amc::HasArgvReadQ(amc::FCtype &ctype) {// check if ctype has an argv read function
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) {
        if (cfmt.read && strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_Argv) {
            return true;
        }
    }ind_end;
    return false;
}

// -----------------------------------------------------------------------------

// Set IDENT to a sanitized FROM.  With MASK_KEYWORD, a c++ keyword gets a leading
// '_'; an empty FROM gives "_".  Replace /, -, ., etc. with underscores, + with P,
// ' with A, " with Q.  E.g. "ab.cd" -> ab_cd, "+-$" -> P__, "int" -> _int, "" -> _.
void amc::strptr_PrintCppIdent(strptr from, cstring &out, bool mask_keyword) {
    amc::CppkeywordId kw_id;
    if (!elems_N(from) || algo_lib::DigitCharQ(from[0])) {
        out << "_";
    }
    out << from;
    if (mask_keyword) {
        bool collision = id_SetStrptrMaybe(kw_id,out);
        if (collision) {
            out << "_";
        }
    }
    Translate(out
              , "+/.-<>!@#$%^&*():; '\"|[]{}"
              , "P__________________AQ_____");
}

// -----------------------------------------------------------------------------

tempstr amc::strptr_ToCppIdent(strptr s, bool mask_keyword) {
    tempstr ret;
    amc::strptr_PrintCppIdent(s,ret,mask_keyword);
    return ret;
}

// -----------------------------------------------------------------------------
// Return IDENT with . replaced with ::.
tempstr amc::NsToCpp(strptr ident) {
    tempstr ret(ident);
    Replace(ret,".","::");
    return ret;
}

tempstr amc::NsTo_(strptr ident) {
    tempstr ret(ident);
    Replace(ret,".","_");
    return ret;
}

// Return TRUE if the type is relational (ctype is in a ssimdb namespace)
bool amc::RelationalQ(amc::FCtype &ctype) {
    return GetBaseType(ctype,&ctype)->p_ns->nstype == dmmeta_Nstype_ssimdb;
}

// Return the base class of CTYPE (its field of reftype Base), or DFLT if none.
amc::FCtype *amc::GetBaseType(amc::FCtype &ctype, amc::FCtype *dflt) {
    amc::FCtype *retval = dflt;
    ind_beg(amc::ctype_c_field_curs,field,ctype) if (field.reftype == dmmeta_Reftype_reftype_Base) {
        retval = field.p_arg;
        break;
    }ind_end;
    return retval;
}

amc::FCtype *amc::UltimateBaseType(amc::FCtype *ctype, amc::FCtype *dflt) {
    amc::FCtype *retval = ctype;
    while (amc::FCtype *base = GetBaseType(*retval,NULL)) {
        retval = base;
    }
    return retval==ctype ? dflt : retval;
}

// Read into TEXT the rows of SSIMFILE that amc side-loads (a gconst's values, a
// gstatic's or gfunc source's rows, a gsymbol's symbols), and return whether the
// input holds the table.  SOURCE returns the file the rows came from.  A missing
// table is reported as amc.load, with COMMENT saying which declaration wanted it.
//
// The rows come from where the schema came from.  Under a directory -in_dir they
// are the table's own file in it.  Under a file -in_dir they are the lines whose
// type tag is SSIMFILE or the table's ctype, so one file holds a whole universe
// (an amc test case).  Every other line reads as blank, so a diagnostic's line
// number counts lines of the file.
//
// A table is absent when its file is missing, or when the -in_dir file holds no row
// of it.  Both fail the read, because zero rows would compile an empty enum,
// registry or symbol block and exit 0.
//
// Stdin reads once, so under -in_dir:- the rows come from the table's file under
// ./data of the current directory, which may belong to another universe than the
// schema.  The first read through that fallback prints a notice naming the root and
// the file.
bool amc::SideloadRows(strptr ssimfile, strptr comment, algo::cstring &text, algo::cstring &source) {
    algo_lib::MmapFile file;
    amc::FSsimfile *table = amc::ind_ssimfile_Find(ssimfile);
    strptr ctype = table ? strptr(table->ctype) : strptr();
    ch_RemoveAll(text);
    source = amc::_db.datafile ? tempstr(amc::_db.cmdline.in_dir) : SsimFname(amc::_db.dataroot, ssimfile);
    bool loadq = MmapFile_Load(file, source);
    tempstr err;
    if (!loadq) {
        err << algo::FromErrno(errno);
    }
    bool anyrow = false;
    if (loadq && amc::_db.datafile) {
        ind_beg(algo::Line_curs, line, file.text) {
            strptr tag = algo::GetTypeTag(line);
            bool rowq = ch_N(tag) && (tag == ssimfile || tag == ctype);
            anyrow = anyrow || rowq;
            text << (rowq ? line : strptr()) << eol;
        }ind_end;
    } else if (loadq) {
        text = file.text;
    }
    if (loadq && amc::_db.datafile && !anyrow) {
        err << "the file holds no row of " << ssimfile;
    }
    bool ret = ch_N(err) == 0;
    if (!ret) {
        prerr("amc.load"
              <<Keyval("file",source)
              <<Keyval("err",err)
              <<Keyval("comment",comment));
    }
    if (ret && amc::_db.dataroot_dflt && !amc::_db.sideload_noted) {
        amc::_db.sideload_noted = true;
        prerr("amc.sideload"
              <<Keyval("root",amc::_db.dataroot)
              <<Keyval("file",source)
              <<Keyval("comment","-in_dir is stdin; side table data loads from the default root"));
    }
    return ret;
}

// Return the ssimfile that holds the rows of CTYPE, because CTYPE owns it or its
// base does; NULL when CTYPE reaches none.  A ctype with no base and one whose
// base owns no ssimfile give the same NULL, so the caller, which knows which gconst
// or gstatic field asked, names it in the diagnostic.
amc::FSsimfile *amc::SsimfileOf(amc::FCtype& ctype) {
    amc::FCtype *base = &ctype;
    if (!base->c_ssimfile) {
        base = amc::GetBaseType(*base,NULL);
    }
    return base ? base->c_ssimfile : NULL;
}

// -----------------------------------------------------------------------------

//
// Append horizontal separator to STR
//
void amc::CppSection(algo::cstring &out, strptr label, bool major) {
    (void)major;
    out<<eol;
    out << "// --- ";
    out << label;
    out << eol;
}

void amc::CppSectionAll(amc::FNs& ns, strptr label) {
    CppSection(*ns.hdr, label, true);
    CppSection(*ns.cpp, label, true);
    CppSection(*ns.inl, label, true);
}

// -----------------------------------------------------------------------------

void amc::TopoSortVisit(amc::FNs& ns, amc::FCtype& ctype) {
    if (ctype.p_ns == &ns && bool_Update(ctype.topo_visited,true)) {
        ind_beg(amc::ctype_c_field_curs, field,ctype) if (field.p_reftype->cascins) {// cascins
            amc::TopoSortVisit(ns, *field.p_arg);
        } ind_end;
        ind_beg(amc::ctype_zd_cafter_curs,cafter,ctype) {// cafter
            amc::TopoSortVisit(ns, *cafter.p_after);
        }ind_end;
        ind_beg(amc::ctype_c_field_curs, field,ctype) if (field.c_smallstr && field.c_smallstr->c_numstr) {// numstr
            amc::TopoSortVisit(ns,*field.c_smallstr->c_numstr->p_numtype);
        } ind_end;
        ctype.topo_idx = amc::c_ctype_N(ns);
        amc::c_ctype_Insert(ns, ctype);
    }
}

// True when NS is an executable.
bool amc::ExeQ(amc::FNs &ns) {
    return ns.nstype == dmmeta_Nstype_exe;
}

// True when NS is the root of an image: an executable, or a shared object a host
// process loads.  An image links the closure of NS, so it holds every library's FDb
// and its Steps() runs all their steps.
bool amc::ImageQ(amc::FNs &ns) {
    return ns.nstype == dmmeta_Nstype_exe || ns.nstype == dmmeta_Nstype_so;
}

// -----------------------------------------------------------------------------

// Return the C++ expression for the argument type of CTYPE: T for a cheap-copy
// type, else T&.  ISCONST marks it const, omitted for a cheap copy.
tempstr amc::ByvalArgtype(amc::FCtype &ctype, bool isconst DFLTVAL(false)) {
    bool cheap = ctype.cheap_copy;
    return tempstr() << (isconst && !cheap ? "const " : "") << ctype.cpp_type<<(cheap ? "" : "&");
}

// -----------------------------------------------------------------------------

static void Main_ReportCycle() {
    u64 gen_cycle_total=0;
    ind_beg(amc::_db_gen_curs, gen,amc::_db) {
        gen_cycle_total += gen.cycle_total;
        verblog("amc.gen"
                <<Keyval("gen",gen.gen)
                <<Keyval("time", gen.cycle_total / algo::get_cpu_hz()));
    }ind_end;
    verblog("amc.cycle_total"
            <<Keyval("gen_time", gen_cycle_total / algo::get_cpu_hz()));
}

// -----------------------------------------------------------------------------

void amc::Main_CloneFconst_Field(amc::FField &field) {
    // generate a ctype with a single field mapping the string values of FIELD's
    // fconsts to numbers
    dmmeta::Ctype ctype_enum(tempstr() << ctype_Get(field) << "Case"
                             , algo::Comment(tempstr()<<"enum helper "<<field.p_ctype->comment));
    dmmeta::Field field_enum(tempstr() << ctype_enum.ctype << "." << name_Get(field)
                             , "u8", dmmeta_Reftype_reftype_Val, algo::CppExpr(), algo::Comment());
    dmmeta::Fcast fcast(field_enum.field, "", algo::Comment());
    dmmeta::Cpptype cpptype;
    cpptype.ctype = ctype_enum.ctype;
    cpptype.ctor = true;
    dmmeta::Pack pack(ctype_enum.ctype, algo::Comment());// insert pack
    dmmeta::Anonfld anonfld(field_enum.field, algo::Comment());

    // skip if already exists
    if (!amc::ind_ctype_Find(ctype_enum.ctype)) {
        bool ok=amc::ctype_InsertMaybe(ctype_enum);
        ok = amc::InsField(field_enum)&&ok;
        ok = amc::fcast_InsertMaybe(fcast) && ok;
        ok = amc::cpptype_InsertMaybe(cpptype) && ok;
        ok = amc::pack_InsertMaybe(pack) && ok;
        ok = amc::anonfld_InsertMaybe(anonfld) && ok;
        if (!ok) {
            prerr("amc.fconst_clone_failed"
                  <<Keyval("field",field.field));
        }
        int next_val = 1;
        ind_beg(amc::field_c_fconst_curs,fconst,field) {
            // map empty string to 0, everything to integers 1+
            tempstr val = tempstr() << (ch_N(fconst.value.value)>0 ? int(next_val++) : int(0));
            dmmeta::Fconst fconst_enum(tempstr() << field_enum.field << "/" << fconst.value
                                       , algo::CppExpr(val), algo::Comment(fconst.comment));
            if (amc::ind_fconst_Find(fconst_enum.fconst)) {
                verblog("amc.clone_fconst:'"<< fconst_enum.fconst<<"  comment:'Value skipped because it is a duplicate'");
            } else {
                amc::fconst_InsertMaybe(fconst_enum);
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// HOW IS THIS DIFFERENT FROM INSFIELD?
void amc::Field_AddChild(amc::FField &parent, const dmmeta::Field &field) {// subfield??
    amc::FField *child = amc::field_InsertMaybe(field);
    if (child) {
        child->synthetic = true;
        child->rowid = ChildRowid(double_Max(parent.child_rowid,parent.rowid));
        c_field_QuickSort(*child->p_ctype);// place after parent
        parent.child_rowid = child->rowid;// update
    }
}

// -----------------------------------------------------------------------------

bool amc::NeedSetQ(amc::FField &field) {
    amc::FField   &sortfld   = *field.c_sortfld->p_sortfld;

    // don't generate a Set function when the insert condition is not interesting; it
    // confuses the user
    bool ret = field.c_xref && field.c_xref->inscond.value != "true" && field.c_xref->inscond.value != "false";
    // don't generate Set function for computed fields
    ret = ret && !FldfuncQ(sortfld);
    // don't generate Set function for complex fields
    ret = ret && ValQ(sortfld);
    return ret;
}

// -----------------------------------------------------------------------------

void amc::tclass_Cppstack() {
    // not used
}

void amc::tclass_Pkey() {
    // does not occur
}

// -----------------------------------------------------------------------------

int amc::c_anonfld_N(amc::FCtype &ctype) {
    int n_anon = 0;
    ind_beg(amc::ctype_c_field_curs, field,ctype) if (!FldfuncQ(field)) {
        n_anon += field.c_anonfld != NULL;
    }ind_end;
    return n_anon;
}

// -----------------------------------------------------------------------------

static void CheckCumulativeError(amc::FGen &gen, int &prev_err) {
    if (i32_UpdateMax(prev_err,algo_lib::_db.exit_code)) {// check if an error occured in this step
        verblog("amc.gen_error"
                <<Keyval("gen",gen.gen)
                <<Keyval("gen_comment",gen.comment));
    }
}

// -----------------------------------------------------------------------------

static void Main_Edit() {
    command::acr_proc acr;
    tempstr key(algo::Pathcomp(amc::_db.cmdline.query, ":RL"));
    tempstr val(algo::Pathcomp(amc::_db.cmdline.query, ":RR"));
    if (key == "") {
        key = "(ns|ctype|field|dispatch)";
    }
    acr.cmd.query = tempstr()<<key<<":"<<val<<"";
    acr.cmd.t = true;
    acr.cmd.e = true;
    acr.cmd.print = true;
    // The editor owns the terminal, since acr inherits amc's stdout.  A failed edit aborts the run
    // before codegen; after a successful edit the run proceeds.
    int status = acr_Exec(acr);
    vrfy(status==0, tempstr()<<"amc.edit"
         <<Keyval("cmd",acr_ToCmdline(acr))
         <<Keyval("status",algo::DescribeWaitStatus(acr.proc.status))
         <<Keyval("comment","edit failed; no code was regenerated"));
    amc::_db.cmdline.query = "";// revert to a normal run
}

// -----------------------------------------------------------------------------

static void Main_Report() {
    amc::_db.report.n_xref = amc::xref_N();
    amc::_db.report.n_ctype   += amc::ctype_N();
    amc::_db.report.n_func    += amc::func_N();
    algo_lib::Reset(amc::_db.genctx.R);// defensive

    if (amc::_db.cmdline.report) {
        prlog(amc::_db.report);
    }
}

// -----------------------------------------------------------------------------

static void RunGen(amc::FGen &gen, int &prev_err) {
    u64 c=algo::get_cycles();
    amc::_db.cur_gen=gen.gen;
    gen.step();
    CheckCumulativeError(gen,prev_err);
    gen.cycle_total += algo::get_cycles()-c;
}

// Go over the `amcdb.gen` table and invoke each global generator, collecting
// performance data.  amc spends most of its time here.
void amc::Main_Gen() {
    int prev_err=0;
    bool stop = false;// -fixpad ends the run after its step, before any output
    ind_beg(amc::_db_gen_curs,gen,amc::_db) if (!stop) {
        stop = amc::_db.cmdline.fixpad && gen.gen == "fixpad";
        if (!gen.perns) {
            RunGen(gen,prev_err);
        } else {
            ind_beg(amc::_db_ns_curs, ns, amc::_db) {
                if (ns.select) {
                    amc::_db.c_ns=&ns;
                    RunGen(gen,prev_err);
                }
            }ind_end;
        }
    }ind_end;
}

// The commit the running amc was built from, read from the build identity abt stamps
// (algo::gitinfo_Get); empty for an unversioned build.
tempstr amc::BuildGitref() {
    dev::Gitinfo gitinfo;
    tempstr ret;
    if (dev::Gitinfo_ReadStrptrMaybe(gitinfo,algo::gitinfo_Get())) {
        ret << gitinfo.gitref;
    }
    return ret;
}

// ----------------------------------------------------------------------------

// The hand-written sources of target amc, each quoted for bash and led by a space: the
// dev.targsrc rows of amc in DATAROOT, generated files apart.  Empty when the table is
// unreadable.  The rows name amc's files only, never those of amc_gc or amc_vis.
tempstr amc::AmcSrcPaths(strptr dataroot) {
    tempstr ret;
    ind_beg(algo::FileLine_curs,line,tempstr() << dataroot << "/dev/targsrc.ssim") {
        dev::Targsrc targsrc;
        bool parsed = dev::Targsrc_ReadStrptrMaybe(targsrc,line);
        strptr src = parsed ? src_Get(targsrc) : strptr();
        bool gen = StartsWithQ(src,"cpp/gen/") || StartsWithQ(src,"include/gen/");
        if (parsed && target_Get(targsrc) == "amc" && !gen) {
            ret << ' ' << strptr_ToBash(src);
        }
    }ind_end;
    return ret;
}

// ----------------------------------------------------------------------------

// Run git to find whether a file of amc's source in the working tree differs from GITREF,
// the commit this amc was built from, matches HEAD, and is newer than the running binary.
// Such a binary writes generated code that the tree no longer means: after a rebase across
// a commit that changed amc, it drops that commit's change from every file it writes, and
// the result builds.  A file that differs from HEAD is an uncommitted edit, and passes:
// amc's code may need the code amc generates from the edited schema before it builds, and
// its author rebuilds amc next; once a commit records the edit, the test reads it.  A file
// that differs from GITREF but is older than the binary went into the build, so an amc
// rebuilt from edits runs, and so does one after a commit, reset or amend that leaves the
// files alone, or in a sandbox that copies the edited files and build/ with their times.
// amc's generated files are its own output, so they are left out.  The test passes when it
// cannot compare: no build commit, no git checkout, a commit git lacks (a shallow clone),
// or no binary path.
bool amc::DetectSourceMove(strptr gitref) {
    bool ret = false;
    algo::UnTime built = algo::ModTime(algo::GetExePath());
    tempstr paths(AmcSrcPaths(amc::_db.dataroot));
    if (ch_N(gitref) && built.value > 0 && ch_N(paths)) {
        tempstr cmd;
        cmd << "git diff --name-only " << strptr_ToBash(gitref)
            << " --" << paths << " 2>/dev/null";
        int status = 0;
        tempstr out(SysEval(cmd, FailokQ(true), 1 << 20, false, &status));
        tempstr edit_cmd;
        edit_cmd << "git diff --name-only HEAD --" << paths << " 2>/dev/null";
        int edit_status = 0;
        tempstr edited(SysEval(edit_cmd, FailokQ(true), 1 << 20, false, &edit_status));
        bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0
            && WIFEXITED(edit_status) && WEXITSTATUS(edit_status) == 0;
        if (ok) {
            ind_beg(algo::Line_curs, path, out) if (ch_N(path) > 0) {
                bool uncommitted = false;
                ind_beg(algo::Line_curs, epath, edited) {
                    uncommitted = uncommitted || epath == path;
                }ind_end;
                ret = ret || (!uncommitted && algo::ModTime(path) > built);
            }ind_end;
        }
    }
    return ret;
}

// ----------------------------------------------------------------------------
// OUTPUT        Generate files for the namespace(s)
void amc::Main() {
    _db.genctx.R.strict=2;
    // open in editor before loading data
    if (amc::_db.cmdline.e) {
        Main_Edit();
    }
    // Resolve once where side-loaded table data comes from: a file input carries its own, a
    // directory holds them as files, and stdin uses the default data root (SideloadRows).
    amc::_db.datafile = FileQ(amc::_db.cmdline.in_dir);
    amc::_db.dataroot_dflt = !amc::_db.datafile && !DirectoryQ(amc::_db.cmdline.in_dir);
    amc::_db.dataroot = amc::_db.dataroot_dflt ? strptr("data") : strptr(amc::_db.cmdline.in_dir);
    // Every row amc reads is typed into the source tree, so a misspelled attribute is a defect
    // naming the row's file and line; skipping it would generate with the default.
    algo_lib::_db.strict_attr = true;
    vrfy(amc::LoadTuplesMaybe(amc::_db.cmdline.in_dir,true), algo_lib::_db.errtext);
    // every field so far is a row of the input; amc makes the rest during generation
    ind_beg(amc::_db_field_curs, field, amc::_db) {
        field.ssimrow = true;
    }ind_end;
    // Look up default allocator
    amc::_db.c_malloc = amc::ind_field_Find("algo_lib.FDb.malloc");
    vrfy(amc::_db.c_malloc, tempstr()<<"amc.fieldnotfound"
         <<Keyval("field","algo_lib.FDb.malloc")
         <<Keyval("comment", "missing pre-requisite record"));

    // generated files are written inside this step, by a binary as new as amc's source
    tempstr gitref(BuildGitref());
    bool stale = false;
    if (!QueryModeQ()) {
        stale = DetectSourceMove(gitref);
    }
    if (stale) {
        prerr("amc.stale_binary"
              <<Keyval("built",gitref)
              <<Keyval("comment","amc's source moved since this amc was built; run abt amc -build -install, then amc;"
                       " when that build fails on amc's own generated code, bootstrap from upstream (txt/rule/openacr.md)"));
        algo_lib::_db.exit_code = 1;
    } else {
        Main_Gen();
        Main_ReportCycle();
    }

    if (QueryModeQ()) {
        Main_Querymode();
    }

    // report amc.no_output only when the run wrote nothing
    if (algo_lib::_db.exit_code!=0 && amc::_db.report.n_filemod==0) {
        prerr("amc.no_output"
              <<Keyval("comment","no files were modified"));
    }
    // -fixpad's output is input for acr, so the report stays out of it
    if (!amc::_db.cmdline.fixpad) {
        Main_Report();
    }
}
