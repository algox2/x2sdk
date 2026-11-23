// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2018-2019 NYSE | Intercontinental Exchange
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
// Source: cpp/amc/hook.cpp -- Hook (function pointer)
//
// A hook with dmmeta.hook parent:Y calls its function with the row that holds it and keeps no
// context word; its _Set takes a function typed for that row.

#include "include/amc.h"

// -----------------------------------------------------------------------------

// Return true if HOOK keeps a context word: an instance hook whose function is not called with
// its parent row.
bool amc::HookCtxQ(amc::FHook &hook) {
    return !StaticQ(hook) && !hook.parent;
}

// -----------------------------------------------------------------------------

// Determine if the hook is static: the parent ctype uses gstatic to assign all hook values at
// start time.  Non-static hooks get a Set function.
bool amc::StaticQ(amc::FHook &hook) {
    amc::FField *inst = amc::FirstInst(*hook.p_field->p_ctype);
    return inst && inst->c_gstatic;
}

// -----------------------------------------------------------------------------

// Return true when FIELD is a hook whose functions a dmmeta.gfunc row places in the hooked
// table's own namespace.  The table's static load assigns such a hook from the row's function.
bool amc::GfuncLocalQ(amc::FField &field) {
    return field.c_gfunc && !field.c_gfunc->c_gfuncsrc;
}

// -----------------------------------------------------------------------------

// Create a new ctype for the hook, named <ctype>_<field>_hook, in the style of cursors.
void amc::NewFieldHook(amc::FHook &hook) {
    amc::FField &field = *hook.p_field;

    dmmeta::Ctype ctype;
    ctype.ctype=tempstr() << ns_Get(*field.p_ctype) << "." << Varname(*field.p_ctype) << "_" << name_Get(field) << "_hook";
    hook.p_funcptr = amc::ctype_InsertMaybe(ctype);
    vrfy(hook.p_funcptr, "internal error processing hook");

    dmmeta::Cdflt cdflt;
    cdflt.ctype=ctype.ctype;
    cdflt.cppdflt.value="NULL";
    amc::cdflt_InsertMaybe(cdflt);

    dmmeta::Csize csize;
    csize.ctype = ctype.ctype;
    csize.size = sizeof(u64);
    csize.alignment = csize.size;
    amc::csize_InsertMaybe(csize);

    dmmeta::Cextern cextern;
    cextern.ctype = ctype.ctype;
    amc::cextern_InsertMaybe(cextern);
}

// -----------------------------------------------------------------------------

void amc::gen_newfield_hook() {
    ind_beg(amc::_db_hook_curs, hook, amc::_db) {
        NewFieldHook(hook);
    }ind_end;
}

// -----------------------------------------------------------------------------

void amc::tclass_Hook() {
    algo_lib::Replscope &R = amc::_db.genctx.R;

    amc::FField &field = *amc::_db.genctx.p_field;
    vrfy(field.c_hook, "hook record required");
    amc::FHook &hook = *field.c_hook;

    Set(R, "$HookCtype", hook.p_funcptr->ctype);
    Set(R, "$HookCpptype", hook.p_funcptr->cpp_type);

    if (hook.parent && StaticQ(hook)) {
        prerr("amc.hook_parent_static"
              <<Keyval("hook",field.field)
              <<Keyval("comment","a static hook's function comes from its gstatic row; parent:Y applies to an instance hook"));
        algo_lib::_db.exit_code++;
    }
    InsVar(R, field.p_ctype, "$HookCpptype", "$name", "NULL", "Pointer to a function");
    if (HookCtxQ(hook)) {
        InsVar(R, field.p_ctype, "u64", "$name_ctx", "0", "Callback context");
    }

    // add initializer
    amc::FFunc *child_init = amc::init_GetOrCreate(*field.p_ctype);
    Ins(&R, child_init->body, "$parname.$name = NULL;");
    if (HookCtxQ(hook)) {
        Ins(&R, child_init->body, "$parname.$name_ctx = 0;");
    }
}

// -----------------------------------------------------------------------------

// Generate the Set function for a callback with a user callback that accepts at most N
// arguments.  The first argument is a template argument.
static void _tfunc_Hook_Set(algo_lib::Replscope &R, amc::FField &field, int n) {
    amc::FHook &hook = *field.c_hook;
    if (HookCtxQ(hook)) {
        amc::FFunc& func = amc::CreateCurFunc(true); {
            func.inl=true; // templates must be inline
            AddRetval(func, "void", "", "");
            if (n>0) {
                AddTypearg(func, "T");
                AddProtoArg(func, "T&", "ctx");
            }
            tempstr funcarg;
            funcarg<<"void (*fcn)()";
            if (n>0) {// user context
                amc::AddArg(funcarg, "T&");
            }
            if (field.arg != "" && n>1) {// additional argument
                amc::AddArg(funcarg, tempstr() << amc::Refto(field.p_arg->cpp_type) << " arg");
            }
            AddProtoArg(func, funcarg, "");
            if (n>0) {
                Ins(&R, func.body, "$parname.$name_ctx = (u64)&ctx;");
            } else {
                // clear garbage out
                Ins(&R, func.body, "$parname.$name_ctx = 0;");
            }
            Ins(&R, func.body, "$parname.$name = ($HookCpptype)fcn;");
        }
    }
}

void amc::tfunc_Hook_Set0() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    _tfunc_Hook_Set(R,field,0);
}

void amc::tfunc_Hook_Set1() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    _tfunc_Hook_Set(R,field,1);
}

void amc::tfunc_Hook_Set2() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    _tfunc_Hook_Set(R,field,2);
}

// Generate the Set function of a hook called with its parent row: FCN takes that row, and the
// argument the field names, by their types.
void amc::tfunc_Hook_Set() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FHook &hook = *field.c_hook;
    if (hook.parent && !StaticQ(hook)) {
        amc::FFunc& func = amc::CreateCurFunc(true);
        func.inl=true;
        AddRetval(func, "void", "", "");
        AddProtoArg(func, Subst(R,"$HookCpptype"), "fcn");
        Ins(&R, func.body, "$parname.$name = fcn;");
    }
}

// -----------------------------------------------------------------------------

// Implement _Call function for the hook
void amc::tfunc_Hook_Call() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FHook &hook = *field.c_hook;

    amc::FFunc& func = amc::CreateCurFunc(true);
    func.inl = true;
    if (field.arg != "") {
        AddProtoArg(func, amc::Refto(field.p_arg->cpp_type), "arg");
    }
    AddRetval(func, "void", "", "");
    const bool static_inlary = amc::StaticQ(hook) && amc::InlaryQ(hook);
    if (!static_inlary) {
        Ins(&R, func.body    , "if ($parname.$name) {");
    }
    Ins(&R, func.body    , "    $parname.$name();");
    if (hook.parent) {// the row that holds the hook
        amc::AddArg(func.body, Subst(R,"$parname"));
    } else if (!StaticQ(hook)) {// user-defined context
        amc::AddArg(func.body, Subst(R,"(void*)$parname.$name_ctx"));
    }
    if (field.arg != "") {// additional argument
        amc::AddArg(func.body, "arg");
    }
    if (!static_inlary) {
        Ins(&R, func.body    , "}");
    }
}
bool amc::InlaryQ(amc::FHook& hook) {
    amc::FField *inst = amc::FirstInst(*hook.p_field->p_ctype);
    return inst && inst->reftype == dmmeta_Reftype_reftype_Inlary;
}
