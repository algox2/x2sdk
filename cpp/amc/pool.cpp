// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Source: cpp/amc/pool.cpp -- Generic pool functions
//
// #AL# TODO: Pool.Delete: HANDLE NOREMOVE
// Problem is with insertion code, which is forced to remove
// last element when xref fails, it needs the Delete call

#include "include/amc.h"

// -----------------------------------------------------------------------------

// Check if we need to generate a variable-length alloc function: true if the arg
// is a varlen type, e.g. field:some_exe.FDb.symbol arg:some_exe.FTable reftype:Lpool
// where some_exe.FTable has an Opt field.
static bool NeedAllocExtraQ(amc::FField &field) {
    amc::FCtype &ctype = *field.p_arg;
    return ctype.c_lenfld && amc::RuntimeFrameLenQ(ctype);
}

// -----------------------------------------------------------------------------

void amc::tclass_Pool() {
    algo_lib::Replscope &R        = amc::_db.genctx.R;
    amc::FField         &field    = *amc::_db.genctx.p_field;

    amc::FCtype& fldtype = *field.p_arg;
    // TODO remove this restricion
    vrfy(zd_varlenfld_N(fldtype)<=1, tempstr()
         <<Keyval("field",field.field)
         <<Keyval("arg",field.arg)
         <<Keyval("comment","Pool arg having more than one varlen field is currently unsupported"));

    if (zd_varlenfld_First(fldtype)) {
        Set(R, "$vartype", zd_varlenfld_First(fldtype)->cpp_type);
        Set(R, "$varfld", name_Get(*zd_varlenfld_First(fldtype)));
    }
    if (NeedAllocExtraQ(field) && !field.p_reftype->varlen) {
        prerr("amc.one_size_doesnt_fit_all"
              <<Keyval("field",field.field)
              <<Keyval("reftype",field.reftype)
              <<Keyval("comment","This pool doesn't support Varlen records. Please use a varlen pool (Blkpool,Lpool,Malloc,Sbrk)"));
        algo_lib::_db.exit_code=1;
    }
}

// -----------------------------------------------------------------------------

// Return the C++ boolean expression accepting NBYTEXTRA, the caller-chosen byte
// count that the pool adds to its row's fixed size ($Cpptype), and append to COMMENT
// the reason for each term.  LENFLD is the pool's length field, and R the scope.
// The length field stores (size + extra) / scale.  gen_check_lenfld guarantees the
// fixed size divides evenly (except a cextern ctype), so a count that is not a scale
// multiple has no representable length word.  A negative count is never valid:
// InsertMaybe can reach one from a corrupt length word.
// The count has an upper bound: the smaller of the length word's storable range and
// i32 max (every frame length is read through an i32, LengthExpr), less the fixed
// portion, as a compile-time ssizeof expression.
// AllocExtraMaybe (NULL on a bad count) and the die-on-fail AllocExtra's caller
// (InsertMaybe) both come from this one expression, so they accept one set.  Comptest
// amc.PoolInsertScale prints both for every pool.
static tempstr AllocExtraOkExpr(algo_lib::Replscope &R, amc::FLenfld *lenfld, strptr nbytextra, cstring &comment) {
    u64 maxlen = lenfld ? amc::LenfldMaxLen(*lenfld) : u64(0xffffffffffffffff);
    tempstr cond;
    cond << nbytextra << " >= 0";
    comment << "a negative count would underallocate the fixed portion";
    if (lenfld && lenfld->scale > 1) {
        Set(R, "$scale", tempstr() << lenfld->scale);
        cond << Subst(R, tempstr() << " && " << nbytextra << " % $scale == 0");
        comment << "; only a multiple of scale is representable in the length field";
    }
    if (maxlen <= amc::FrameLenMax()) {
        cond << Subst(R, tempstr() << " && " << nbytextra << " <= " << maxlen << " - ssizeof($Cpptype)");
        comment << "; larger totals do not fit the length field";
    } else {
        tempstr framemax;
        algo::u64_PrintHex(amc::FrameLenMax(), framemax, 1, true, false);
        cond << Subst(R, tempstr() << " && " << nbytextra << " <= " << framemax << " - ssizeof($Cpptype)");
        comment << "; a larger total does not fit the i32 a frame length is read back through";
    }
    return cond;
}

// -----------------------------------------------------------------------------

static void GenAllocFunc(algo_lib::Replscope &R, amc::FFunc &func, amc::FField &field) {
    bool poolvarlen = PoolVarlenQ(field);
    amc::FLenfld *lenfld = (*field.p_arg).c_lenfld;
    tempstr alloccall(Subst(R,"($Cpptype*)$name_AllocMem($pararg)"));
    amc::AddArg(alloccall, Subst(R,"$poolvarlen"), poolvarlen);
    bool checkextra = FindArg(func,"nbyte_extra") != NULL;
    if (checkextra) {
        // an unrepresentable size fails the allocation (NULL), before taking memory
        tempstr condcomment;
        tempstr cond = AllocExtraOkExpr(R, lenfld, "nbyte_extra", condcomment);
        amc::AddRetval(func, Subst(R,"$Cpptype*"), "row", "NULL");
        func.body << "if (" << cond << ") { // " << condcomment << eol;
        func.body << "    row = " << alloccall << ";" << eol;
        Ins(&R, func.body, "}");
    } else {
        amc::AddRetval(func, Subst(R,"$Cpptype*"), "row", alloccall);
    }
    Ins(&R, func.body , "if (row) {");
    Ins(&R, func.body , "    new (row) $Cpptype; // call constructor");
    if (BlkpoolQ(field)) {
        Ins(&R, func.body , "    row->$name_buf = $parname.$name_cur;");
    }
    // initialize rowid
    ind_beg(amc::ctype_c_field_curs, rowidfield, *field.p_arg) if (rowidfield.c_rowid) {
        Set(R, "$setrowid", AssignExpr(rowidfield, "*row", "$name_N($pararg) - 1", true));
        Ins(&R, func.body, "    $setrowid;");
    }ind_end;
    // initialize length field with the store formula (LenfldStoreExpr)
    if (lenfld) {
        Set(R, "$setlen", AssignExpr(*lenfld->p_field, "*row", LenfldStoreExpr(*lenfld, "$poolvarlen"), true));
        Ins(&R, func.body, "    $setlen;");
    }
    // initialize type field
    amc::FTypefld *typefld = (*field.p_arg).c_typefld;
    if (typefld && field.p_arg->c_msgtype) {
        Set(R, "$settype", AssignExpr(*typefld->p_field, "*row", field.p_arg->c_msgtype->type.value, true));
        Ins(&R, func.body, "    $settype;");
    }
    // Copy extra bytes (if non-NULL pointer provided)
    if (FindArg(func,"extra")) {
        Ins(&R, func.body    , "    if (extra) {");
        Ins(&R, func.body    , "        memcpy((u8*)row + sizeof($Cpptype), extra, nbyte_extra);");
        Ins(&R, func.body    , "    }");
    }
    if (field.do_trace) {
        Set(R, "$partrace", Varname(*field.p_ctype));
        Ins(&R, func.body, "    ++$ns::_db.trace.alloc_$partrace_$name;");
    }
    Ins(&R, func.body    , "}");
}

// -----------------------------------------------------------------------------

void amc::tfunc_Pool_AllocMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (!field.p_arg->c_optfld) {
        amc::FCtype& fldtype = *field.p_arg;
        amc::FFunc& func = amc::CreateCurFunc(true);
        AddProtoArg(func,"i32","n_varfld",zd_varlenfld_First(fldtype));
        if (NeedAllocExtraQ(field)) {
            // this is a varlen struct -- no opt
            func.inl = true;
            AddRetval(func, Subst(R,"$Cpptype*"), "row", Subst(R,"$name_AllocExtraMaybe($pararg, NULL, sizeof($vartype) * n_varfld)"));
        } else {
            Set(R, "$poolvarlen", "sizeof($Cpptype)");
            GenAllocFunc(R,func,field);
        }
    }
}

// -----------------------------------------------------------------------------

void amc::tfunc_Pool_Alloc() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (!field.p_arg->c_optfld) {
        amc::FCtype& fldtype = *field.p_arg;
        amc::FFunc& func = amc::CreateCurFunc(true);
        AddProtoArg(func, "i32", "n_varfld", zd_varlenfld_First(fldtype));
        AddRetval(func, Subst(R,"$Cpptype&"), "", "");
        Ins(&R, func.body , "$Cpptype* row = $name_AllocMaybe($pararg);");
        AddArg(func.body, "n_varfld", zd_varlenfld_First(fldtype));
        if (zd_varlenfld_First(fldtype)) {
            Ins(&R, func.comment, "Allocate memory for a new row with N_VARFLD var-len elements");
        } else {
            Ins(&R, func.comment, "Allocate memory for new default row.");
        }
        Ins(&R, func.comment, "If out of memory, process is killed.");
        Ins(&R, func.body, "if (UNLIKELY(row == NULL)) {");
        Ins(&R, func.body, "    FatalErrorExit(\"$ns.out_of_mem  field:$field  comment:'Alloc failed'\");");
        Ins(&R, func.body, "}");
        Ins(&R, func.body, "return *row;");
    }
}

// -----------------------------------------------------------------------------

// Generate an Alloc function that takes a pointer to extra (varlen) memory to tack
// onto the record and its number of bytes
void amc::tfunc_Pool_AllocExtraMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (NeedAllocExtraQ(field)) {
        amc::FFunc& func = amc::CreateCurFunc(true);
        AddProtoArg(func, "void *", "extra");
        AddProtoArg(func, "i32", "nbyte_extra");
        Set(R, "$poolvarlen", "sizeof($Cpptype) + nbyte_extra");
        GenAllocFunc(R,func,field);
    }
}

// -----------------------------------------------------------------------------

// Like AllocExtraMaybe, but die on out-of-memory
void amc::tfunc_Pool_AllocExtra() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (NeedAllocExtraQ(field)) {
        vrfy_(field.p_reftype->varlen);// sanity
        amc::FFunc& func = amc::CreateCurFunc(true);
        AddRetval(func, Subst(R,"$Cpptype&"), "", "");
        AddProtoArg(func, "void *", "extra");
        AddProtoArg(func, "i32", "nbyte_extra");
        Ins(&R, func.body, "$Cpptype *row = $name_AllocExtraMaybe($pararg, extra, nbyte_extra);");
        Ins(&R, func.body, "if (UNLIKELY(row == NULL)) {");
        Ins(&R, func.body, "    FatalErrorExit(\"$ns.out_of_mem  field:$field  comment:'Alloc failed'\");");
        Ins(&R, func.body, "}");
        Ins(&R, func.body, "return *row;");
    }
}

// -----------------------------------------------------------------------------

// VarlenMaybe -- array of fixed-size structs tacked onto the end of a struct
void amc::tfunc_Pool_AllocVarlenMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FCtype& fldtype = *field.p_arg;
    if (zd_varlenfld_First(fldtype)) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        Ins(&R, func.comment, "Allocate memory for a new row; Copy var-len portion from $varfld.");
        Ins(&R, func.comment, "This is a convenience function that uses $name_Alloc");
        Ins(&R, func.ret  , "$Cpptype*", false);
        Ins(&R, func.proto, "$name_AllocVarlenMaybe($Parent, algo::aryptr<$vartype> $varfld)", false);
        Ins(&R, func.body , "return $name_AllocExtraMaybe($pararg, $varfld.elems, $varfld.n_elems * sizeof($vartype));");
    }
}

// -----------------------------------------------------------------------------

// Like VarlenMaybe, but die on out-of-memory
void amc::tfunc_Pool_AllocVarlen() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FCtype& fldtype = *field.p_arg;
    if (zd_varlenfld_First(fldtype)) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        Ins(&R, func.ret  , "$Cpptype&", false);
        Ins(&R, func.proto, "$name_AllocVarlen($Parent, algo::aryptr<$vartype> $varfld)", false);
        Ins(&R, func.body , "return $name_AllocExtra($pararg, $varfld.elems, $varfld.n_elems * sizeof($vartype));");
    }
}

// -----------------------------------------------------------------------------

void amc::tfunc_Pool_InsertMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;// pool
    bool can_copy = CanCopyQ(*field.p_arg);// target type
    if (can_copy) {
        Set(R, "$Basetype", GetBaseType(*field.p_arg,NULL)->cpp_type);
        amc::FFunc& ins = amc::CreateCurFunc();
        Ins(&R, ins.comment, "Create new row from struct.");
        Ins(&R, ins.comment, "Return pointer to new element, or NULL if insertion failed (due to out-of-memory, duplicate key, etc)");
        Ins(&R, ins.ret  , "$Cpptype*", false);
        Ins(&R, ins.proto, "$name_InsertMaybe($Parent, const $Basetype &value)", false);
        // carry the opt/varlen portion into the new field; occurs only when a ctype with an
        // Opt/Varlen field is a base
        if (NeedAllocExtraQ(field)) {
            Set(R,"$inslenexpr", amc::LengthExpr64(*field.p_arg, "value"));
            Ins(&R, ins.body    , "u8 *addon_addr = (u8*)&value + ssizeof($Basetype);");
            // For a length word wider than u32 the i64 expansion can overflow, so first bound the
            // raw word by the largest value whose expanded total fits i32.
            amc::FLenfld *lenfld = field.p_arg->c_lenfld;
            u64 maxstore = 0;
            bool bound = lenfld && lenfld->scale > 0 && amc::LenfldMaxStore(*lenfld, maxstore) && maxstore > u64(0xffffffff);
            if (bound) {
                i64 maxword = i64_Max((i64(0x7fffffff) + lenfld->extra) / lenfld->scale, 0);
                Set(R,"$rawword", FieldvalExpr(field.p_arg, *lenfld->p_field, "value"));
                Set(R,"$maxword", tempstr() << maxword << "ULL");
                Ins(&R, ins.body, "if (u64($rawword) > $maxword) {");
                Ins(&R, ins.body, "    return NULL; // length word beyond any storable total; reject before the i64 expansion can overflow");
                Ins(&R, ins.body, "}");
            }
            Ins(&R, ins.body    , "i64 addon_len = $inslenexpr - ssizeof($Basetype);");
            // A corrupt length word makes the addon count negative or past the storable range.
            // Both are input errors, so fail insertion (NULL).
            tempstr okcomment;
            tempstr okcond = AllocExtraOkExpr(R, lenfld, "addon_len", okcomment);
            Ins(&R, ins.body    , tempstr() << "if (!(" << okcond << ")) { // " << okcomment);
            Ins(&R, ins.body    , "    return NULL; // the addon count is not one the allocation accepts");
            Ins(&R, ins.body    , "}");
            Ins(&R, ins.body    , "$Cpptype *row = &$name_AllocExtra($pararg, addon_addr, i32(addon_len));");
        } else {
            Ins(&R, ins.body    , "$Cpptype *row = &$name_Alloc($pararg); // if out of memory, process dies. if input error, return NULL.");
        }
        Ins(&R, ins.body    , tempstr()<<Instname(*field.p_arg)<<"_CopyIn(*row,const_cast<$Basetype&>(value));");
        Ins(&R, ins.body    , "bool ok = $name_XrefMaybe(*row); // this may return false");
        Ins(&R, ins.body    , "if (!ok) {");
        if (HasRemoveLastQ(*field.p_reftype)) {
            Ins(&R, ins.body, "    $name_RemoveLast($pararg); // delete offending row, any existing xrefs are cleared");
        } else {
            Ins(&R, ins.body, "    $name_Delete($pararg, *row); // delete offending row, any existing xrefs are cleared");
        }
        Ins(&R, ins.body    , "    row = NULL; // forget this ever happened");
        Ins(&R, ins.body    , "}");
        Ins(&R, ins.body    , "return row;");
    }
}

// -----------------------------------------------------------------------------

static amc::FXref *FindChildXref(amc::FField &field) {// find xref in same namespace
    amc::FXref *retval=NULL;
    ind_beg(amc::field_zd_xref_keyfld_curs,xref,field) {
        if (xref.p_field->p_ctype->p_ns == field.p_ctype->p_ns) {
            retval=&xref;
            break;
        }
    }ind_end;
    return retval;
}

// -----------------------------------------------------------------------------

amc::FField *amc::FindFieldByName(amc::FCtype &ctype, algo::strptr name) {
    return amc::ind_field_Find(dmmeta::Field_Concat_ctype_name(ctype.ctype,name));
}

// -----------------------------------------------------------------------------

// True when ACCESS is keyed by values of its rows (Thash, Blkhash, Bheap, Atree),
// other than PRIMARY_IDX, so UpdateMaybe takes the row out before the copy and
// puts it back after, under its new key.
static bool UpdateRekeyQ(amc::FField &access, amc::FThash &primary_idx) {
    return (access.reftype == dmmeta_Reftype_reftype_Thash && &access != primary_idx.p_field)
        || access.reftype == dmmeta_Reftype_reftype_Blkhash
        || access.reftype == dmmeta_Reftype_reftype_Bheap
        || access.reftype == dmmeta_Reftype_reftype_Atree;
}

// True when UpdateMaybe of a row of the pool's ctype brings the row's membership
// in index ACCESS up to date after it copies the new values: ACCESS is keyed
// (UpdateRekeyQ), or its xref has an insert condition, which the copy may change.
// An index that the program fills by hand (inscond false) keeps the row as it is.
static bool UpdateRelinkQ(amc::FField &access, amc::FThash &primary_idx) {
    amc::FXref *xref = access.c_xref;
    bool cond = xref && xref->inscond.value != "true" && xref->inscond.value != "false";
    bool manual = xref && xref->inscond.value == "false";
    return (UpdateRekeyQ(access, primary_idx) || cond) && !manual
        && access.reftype != dmmeta_Reftype_reftype_Upptr;
}

// Set $relinkpar in R to the parent argument of index ACCESS's Insert and Remove
// for the row ROW ("" for a global index), emitting into UPDATE the lookup of
// the parent the first time FRAME sees it.  Return false and report amc.update
// when the index is not global and has no xref to find its parent by.
static bool UpdateRelinkParent(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FField &access, amc::FFunc &update, amc::FGenXref &frame) {
    bool ok = true;
    if (GlobalQ(*access.p_ctype)) {
        Set(R, "$relinkpar", "");
    } else if (access.c_xref) {
        amc::ComputeAccess(R, ctype, *access.c_xref, update, frame, false, "row");
        Set(R, "$relinkpar", "*p_$parent, ");
    } else {
        prerr("amc.update"
              <<Keyval("ctype",ctype.ctype)
              <<Keyval("access_path",access.field)
              <<Keyval("comment","Don't know how to update access path during update (no xref names its parent)"));
        algo_lib::_db.exit_code=1;
        ok = false;
    }
    return ok;
}

// True when index ACCESS has InsertMaybe in place of Insert (Thash, Blkhash, Ptr).
static bool UpdateMaybeQ(amc::FField &access) {
    return access.reftype == dmmeta_Reftype_reftype_Thash
        || access.reftype == dmmeta_Reftype_reftype_Blkhash
        || access.reftype == dmmeta_Reftype_reftype_Ptr;
}

// True when index ACCESS refuses a second row with the same key, so that putting a
// row back into it after the copy may fail: a Ptr, a Blkhash, or a unique Thash.
static bool UpdateFallibleQ(amc::FField &access) {
    bool thash = access.reftype == dmmeta_Reftype_reftype_Thash;
    return UpdateMaybeQ(access) && (!thash || (access.c_thash && access.c_thash->unique));
}

// True when index ACCESS is a Ptrary that is neither unique nor heaplike: its Insert
// appends a row it already holds, so a relink after a replace whose insert condition
// stays true would hold the row twice.  Its ScanInsertMaybe appends only a row absent.
static bool UpdateScanQ(amc::FField &access) {
    amc::FPtrary *ptrary = access.reftype == dmmeta_Reftype_reftype_Ptrary ? access.c_ptrary : NULL;
    return ptrary && !ptrary->unique && !ptrary->heaplike;
}

// Emit into UPDATE the copy of every updatable field of CTYPE from the record SRC to
// the record DST, where BASE is the type of the incoming value.  TO_BASE says that DST
// is of type BASE, so a field that BASE holds under another type (the comment column)
// converts to it.  With NOTE, also emit a comment for each field the copy skips and
// report a field it cannot copy.
static void UpdateCopyFields(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FCtype &base, amc::FFunc &update, strptr dst, strptr src, bool to_base, bool note) {
    Set(R, "$dst", dst);
    Set(R, "$src", src);
    ind_beg(amc::ctype_c_field_curs,field,ctype) if (amc::FField *basefield = amc::FindFieldByName(base, name_Get(field))) {
        Set(R, "$cppname", name_Get(field));
        Set(R, "$Basearg", basefield->p_arg->cpp_type);
        bool convert = to_base && basefield->p_arg != field.p_arg;
        amc::FXref *childxref = FindChildXref(field);
        if (field.c_xref) {
            if (note) {
                Ins(&R, update.body, "    // $cppname: xref exists, not updating");
            }
        } else if (childxref) {
            Set(R, "$childxref", childxref->field);
            if (note) {
                Ins(&R, update.body, "    // $cppname: target of xreffld ($childxref), not updating");
            }
        } else if (FldfuncQ(field)) {// cppfunc, substr, alias
        } else if (ComputedFieldQ(field)) {// lenfld, typefld
            if (note) {
                Ins(&R, update.body, "    // $cppname: computed, not updating");
            }
        } else if (field.c_fregx) {
            Set(R, "$Regxtype", field.c_fregx->regxtype);
            Ins(&R, update.body, "    (void)Regx_Read$Regxtype($dst.$cppname, $src.$cppname.expr, true);");
        } else if (ValQ(field)) {
            Ins(&R, update.body, convert
                ? "    $dst.$cppname = $Basearg($src.$cppname);"
                : "    $dst.$cppname = $src.$cppname;");
        } else if (note) {
            prerr("amc.update"
                  <<Keyval("ctype",ctype.ctype)
                  <<Keyval("field",field.field)
                  <<Keyval("reftype",field.reftype)
                  <<Keyval("comment","Don't know how to update field of this reftype (not implemented)"));
            algo_lib::_db.exit_code=1;
        }
    }ind_end;
}

// Emit into UPDATE the statements that put the row back into, or take it out of,
// each index that UpdateMaybe relinks after the copy (UpdateRelinkQ) and that is
// fallible (UpdateFallibleQ) when FALLIBLE, infallible otherwise.  The row stands in
// an index exactly where its insert condition holds.  With CHECK, a fallible insert
// that fails clears `ok` and sets algo_lib::_db.errtext as XrefMaybe does.
static void UpdateRelinkAfter(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FThash &primary_idx, amc::FFunc &update, amc::FGenXref &frame, bool fallible, bool check) {
    ind_beg(amc::ctype_zd_access_curs,access,ctype) if (UpdateRelinkQ(access, primary_idx) && UpdateFallibleQ(access) == fallible) {
        Set(R, "$relinkidx", name_Get(access));
        if (UpdateRelinkParent(R, ctype, access, update, frame)) {
            bool global = GlobalQ(*access.p_ctype);
            Set(R, "$inscond", access.c_xref ? strptr(access.c_xref->inscond.value) : strptr("true"));
            Set(R, "$xrefkey", access.field);
            Set(R, "$cond", global ? "($inscond)" : "p_$parent && ($inscond)");
            Ins(&R, update.body, "    if ($cond) {");
            if (fallible && check) {
                Ins(&R, update.body, "        if (ok && !$relinkidx_InsertMaybe($relinkparrow)) {");
                Ins(&R, update.body, "            ok = false;");
                Ins(&R, update.body, "            ch_RemoveAll(algo_lib::_db.errtext);");
                Ins(&R, update.body, "            algo_lib::_db.errtext << \"$ns.duplicate_key  xref:$xrefkey\";");
                Ins(&R, update.body, "        }");
            } else if (UpdateMaybeQ(access)) {
                Ins(&R, update.body, "        (void)$relinkidx_InsertMaybe($relinkparrow);");
            } else if (UpdateScanQ(access)) {
                Ins(&R, update.body, "        (void)$relinkidx_ScanInsertMaybe($relinkparrow);");
            } else {
                Ins(&R, update.body, "        $relinkidx_Insert($relinkparrow);");
            }
            if (!UpdateRekeyQ(access, primary_idx)) {
                Ins(&R, update.body, global
                    ? "    } else {"
                    : "    } else if (p_$parent) {");
                Ins(&R, update.body, "        $relinkidx_Remove($relinkparrow);");
            }
            Ins(&R, update.body, "    }");
        }
    }ind_end;
}

// Emit into UPDATE the removal of the row from every keyed index that UpdateMaybe
// relinks (UpdateRekeyQ), only the fallible ones when ONLY_FALLIBLE.  A keyed index
// finds the row by its key, so the removal comes before the key changes.
static void UpdateRemoveKeyed(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FThash &primary_idx, amc::FFunc &update, amc::FGenXref &frame, bool only_fallible) {
    ind_beg(amc::ctype_zd_access_curs,access,ctype) if (UpdateRelinkQ(access, primary_idx) && UpdateRekeyQ(access, primary_idx) && (!only_fallible || UpdateFallibleQ(access))) {
        Set(R, "$relinkidx", name_Get(access));
        if (UpdateRelinkParent(R, ctype, access, update, frame)) {
            Ins(&R, update.body, GlobalQ(*access.p_ctype)
                ? "    $relinkidx_Remove($relinkparrow);"
                : "    if (p_$parent) { $relinkidx_Remove($relinkparrow); }");
        }
    }ind_end;
}

// Generate $name_UpdateMaybe: find the row by the primary key of VALUE and replace
// its values, or insert VALUE when no row has the key.  A replace leaves the row in
// the indexes exactly as an insert of the new values would.  When an index refuses
// the row under its new values (a hash key or a Ptr that another row holds), the
// replace restores the old values and indexes, sets algo_lib::_db.errtext as an
// insert does, counts itself in algo_lib's tot_update_err, and returns NULL.
void amc::tfunc_Pool_UpdateMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &pool = *amc::_db.genctx.p_field;
    amc::FCtype &ctype = *pool.p_arg;
    bool can_copy = CanCopyQ(*pool.p_arg);

    amc::FThash *primary_idx = NULL;
    if (can_copy && pool.c_finput && pool.c_finput->update) {
        primary_idx=amc::PrimaryIndex(ctype);
    }
    if (primary_idx) {
        amc::FFunc& update = amc::CreateCurFunc();
        amc::FCtype *base = GetBaseType(ctype,pool.p_arg);
        Set(R, "$Basetype", GetBaseType(ctype,NULL)->cpp_type);
        Set(R,"$idxname",name_Get(*primary_idx->p_field));
        Set(R,"$hashfldget",FieldvalExpr(pool.p_arg,*primary_idx->p_hashfld,"value"));
        bool fallible = false;
        ind_beg(amc::ctype_zd_access_curs,access,ctype) {
            fallible = fallible || (UpdateRelinkQ(access, *primary_idx) && UpdateFallibleQ(access));
        }ind_end;
        Ins(&R, update.ret  , "$Cpptype*", false);
        Ins(&R, update.proto, "$name_UpdateMaybe($Parent, $Basetype &value)", false);
        Ins(&R, update.body, "$Cpptype *ret = $ns::$idxname_Find($hashfldget);");
        Ins(&R, update.body, "if (ret) {");
        Ins(&R, update.body, "    $Cpptype &row = *ret;");
        if (fallible) {
            Ins(&R, update.body, "    $Basetype old; // the values a refused replace restores");
            UpdateCopyFields(R, ctype, *base, update, "old", "row", true, false);
        }
        amc::FGenXref frame;
        UpdateRemoveKeyed(R, ctype, *primary_idx, update, frame, false);
        UpdateCopyFields(R, ctype, *base, update, "row", "value", false, true);
        if (fallible) {
            Ins(&R, update.body, "    bool ok = true;");
            UpdateRelinkAfter(R, ctype, *primary_idx, update, frame, true, true);
            Ins(&R, update.body, "    if (!ok) {");
            UpdateRemoveKeyed(R, ctype, *primary_idx, update, frame, true);
            UpdateCopyFields(R, ctype, *base, update, "row", "old", false, false);
            UpdateRelinkAfter(R, ctype, *primary_idx, update, frame, true, false);
            Ins(&R, update.body, "        algo_lib::_db.trace.tot_update_err++;");
            Ins(&R, update.body, "        ret = NULL;");
            Ins(&R, update.body, "    }");
        }
        UpdateRelinkAfter(R, ctype, *primary_idx, update, frame, false, false);
        Ins(&R, update.body, "} else {");
        Ins(&R, update.body, "    ret = $name_InsertMaybe(value);");
        Ins(&R, update.body, "}");
        Ins(&R, update.body, "return ret;");
    }
}

// -----------------------------------------------------------------------------

// Return the C++ expression computing the total length of the memory NAME points to,
// of type CTYPE.
static tempstr TotlenExpr(algo_lib::Replscope &R, amc::FCtype *ctype, strptr name) {
    tempstr ret;
    if (ctype->c_lenfld) {
        ret << amc::LengthExpr(*ctype, name);
    } else if (zd_varlenfld_First(*ctype)) {
        Set(R, "$vartype", zd_varlenfld_First(*ctype)->cpp_type);
        ret << "sizeof($Cpptype) + $varfld_N("<<name<<") * sizeof($vartype)";
    } else {
        ret << "sizeof($Cpptype)";
    }
    return ret;
}

// -----------------------------------------------------------------------------

void amc::tfunc_Pool_Delete() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (field.p_reftype->del) {
        amc::FFunc& fdel = amc::CreateCurFunc(true);
        AddRetval(fdel,"void","","");
        AddProtoArg(fdel, Subst(R,"$Cpptype &"), "row");
        Set(R, "$partrace", Varname(*field.p_ctype));
        Ins(&R, fdel.comment, "Remove row from all global and cross indices, then deallocate row");
        bool haslen = PoolVarlenQ(field);
        if (haslen) {
            Set(R, "$totlen", TotlenExpr(R, field.p_arg, "row"));
            // fetch the length before the destructor runs
            Ins(&R, fdel.body, "int length = $totlen;");
        }
        bool blkpool = BlkpoolQ(field);
        if (blkpool) {
            Ins(&R, fdel.body, "$name_Bpbuf* buf = row.$name_buf;");
            Ins(&R, fdel.body, "row.$name_buf = ($name_Bpbuf*)-1; // ($field) not in blkpool; FreeMem catches a second delete");
        }
        if (HasDtorQ(*field.p_arg)) {
            Ins(&R, fdel.body, "row.~$Ctype();");
        }
        if (blkpool) {
            Ins(&R, fdel.body, "(void)length;");
            Ins(&R, fdel.body, "$name_FreeMem(buf);");
        } else if (PoolVarlenQ(field)) {
            Ins(&R, fdel.body, "$name_FreeMem($pararg, &row, length);");// FreeMem takes pointer
        } else {
            Ins(&R, fdel.body, "$name_FreeMem($pararg, row);");// FreeMem takes reference
        }
        if (field.do_trace) {
            Ins(&R, fdel.body, "++$ns::_db.trace.del_$partrace_$name;");
        }
    }
}

// -----------------------------------------------------------------------------

// Check each lenfld against the store formula len = (fixed size + extra) / scale
// (LenfldStoreExpr, the inverse of the reader formula): when the numerator is not a
// multiple of scale, the stored length truncates and the reader reconstructs less
// than was written.
// Two predicates select the arms, because a packed TypeScript ctype with a 6-byte
// fixed portion, a varlen tail and a u32 length at scale 4 never stores 6.
// STOREFIXED names a ctype whose fixed size is the stored value (pool alloc, the
// message constructor and field default, the Fmt* constructor of a fixed-only ctype,
// the TypeScript Encode of a fixed-length ctype) and carries the divisibility arm.
// STORETOTAL adds the TypeScript Encode of a ctype with a tail and carries the range
// and low-end arms.  A TypeScript store site is a Val lenfld of a packed ctype in a
// typescript namespace.
// Runs after gen_compute_size.  A ctype of unknown size (cextern) has nothing
// checkable; a ctype with no store site is legal even when indivisible.  Stores of
// runtime totals guard at runtime.
// The lenfld type also bounds extra: with a positive extra above max times scale every
// storable value maps to a negative frame length, so reject it for every ctype.
// TsLenfldStoreExpr relies on the invariant max*scale >= extra.
// A store site tightens the bound: (fixed size + extra) / scale must lie in the type's
// range, since below zero the store wraps and above max every encode throws.
void amc::gen_check_lenfld() {
    ind_beg(amc::_db_lenfld_curs, lenfld, amc::_db) {
        amc::FCtype &ctype = *lenfld.p_field->p_ctype;
        if (lenfld.scale <= 0) {
            prerr("amc.lenfld_scale"
                  <<Keyval("field",lenfld.field)
                  <<Keyval("scale",lenfld.scale)
                  <<Keyval("comment","lenfld scale must be positive"));
            algo_lib::_db.exit_code++;
        } else {
            u64 maxval = 0;
            // the storable max is the arg type's range, clamped to the declared width for a
            // Bitfld lenfld, whose setter masks the store
            bool known = amc::LenfldMaxStore(lenfld, maxval);
            bool fixedonly_pnew = !c_pnew_EmptyQ(ctype) && !amc::RuntimeFrameLenQ(ctype);
            bool tsstore = amc::TsQ(ctype) && ctype.c_pack != NULL && lenfld.p_field->reftype == dmmeta_Reftype_reftype_Val;
            bool storefixed = ctype.c_msgtype != NULL || amc::HasAllocInstQ(ctype) || fixedonly_pnew || (tsstore && !amc::RuntimeFrameLenQ(ctype));
            bool storetotal = storefixed || tsstore;
            // numerator of the smallest frame's stored length; i64 so a negative extra can surface
            i64 minframe = i64(ctype.totsize_byte) + lenfld.extra;
            // An arg with no numeric range (GetMinMax false) makes every range check vacuous and
            // breaks TsLenfldStoreExpr's guard, so reject it.  Ranged args are u8 through i64.
            if (!known) {
                prerr("amc.lenfld_type"
                      <<Keyval("field",lenfld.field)
                      <<Keyval("arg",lenfld.p_field->arg)
                      <<Keyval("comment","lenfld arg has no numeric range amc can use for a length word"));
                algo_lib::_db.exit_code++;
            } else if (lenfld.extra > 0 && maxval < (u64(lenfld.extra) + u64(lenfld.scale) - 1) / u64(lenfld.scale)) {
                prerr("amc.lenfld_extra"
                      <<Keyval("field",lenfld.field)
                      <<Keyval("extra",lenfld.extra)
                      <<Keyval("scale",lenfld.scale)
                      <<Keyval("max",maxval)
                      <<Keyval("comment","extra exceeds the length field range; no frame length is representable"));
                algo_lib::_db.exit_code++;
            } else if (storetotal && !ctype.size_unknown && (minframe < 0 || maxval < u64(minframe) / u64(lenfld.scale))) {
                prerr("amc.lenfld_extra"
                      <<Keyval("field",lenfld.field)
                      <<Keyval("size",ctype.totsize_byte)
                      <<Keyval("extra",lenfld.extra)
                      <<Keyval("scale",lenfld.scale)
                      <<Keyval("max",maxval)
                      <<Keyval("comment","fixed size + extra is outside the length field range; the minimum frame's length cannot be stored"));
                algo_lib::_db.exit_code++;
            } else if (storefixed && !ctype.size_unknown && (ctype.totsize_byte + lenfld.extra) % lenfld.scale != 0) {
                prerr("amc.lenfld_scale"
                      <<Keyval("field",lenfld.field)
                      <<Keyval("size",ctype.totsize_byte)
                      <<Keyval("extra",lenfld.extra)
                      <<Keyval("scale",lenfld.scale)
                      <<Keyval("comment","fixed size + extra is not divisible by scale; the generated length store would truncate"));
                algo_lib::_db.exit_code++;
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Ensure that all instances of CTYPE's record are varlen pools
void amc::EnsureVarlenPool(amc::FCtype &ctype) {
    ind_beg(amc::ctype_zd_inst_curs,inst,ctype) {
        if (!inst.p_reftype->varlen) {
            prerr("amc.infinity_pool"
                  <<Keyval("field",inst.field)
                  <<Keyval("arg",inst.arg)
                  <<Keyval("reftype",inst.reftype)
                  <<Keyval("comment","Varlen pool must be used for this ctype"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// First instance of CTYPE that is an allocating pool, or NULL.  With SAMENS only a
// pool in CTYPE's own namespace counts.
static amc::FField *FindAllocInst(amc::FCtype &ctype, bool samens) {
    amc::FField *ret=NULL;
    ind_beg(amc::ctype_zd_inst_curs,inst,ctype) {
        if ((!samens || inst.p_ctype->p_ns == ctype.p_ns) && inst.p_reftype->hasalloc) {
            ret=&inst;
            break;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when a pool allocates values of CTYPE, in any namespace
bool amc::HasAllocInstQ(amc::FCtype &ctype) {
    return FindAllocInst(ctype, false) != NULL;
}

// -----------------------------------------------------------------------------

// Find pool used for allocating values of type CTYPE
amc::FField *amc::FindPool(amc::FCtype &ctype) {
    return FindAllocInst(ctype, true);
}

// -----------------------------------------------------------------------------

// Find default used for allocating things in namespace NS
amc::FField *amc::DefaultPool(amc::FNs &ns) {
    return ns.c_nsx ? ns.c_nsx->p_pool : NULL;
}
