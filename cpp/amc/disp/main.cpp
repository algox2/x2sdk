// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/disp/main.cpp -- Dispatch main
//
// The Dispatch tclass runs on the type field of every dispatch ctype.  Each tfunc emits one
// function family over the dispatch's members, gated by the dispatch's flags; its functions
// are free functions of the dispatch's namespace.  A function of the whole dispatch is named
// <Dispatch>_<Tfunc> and keyed <field>.<Tfunc>; a function of one member adds the member's
// name to both (Msg, UpdateCycles), and a filter's functions belong to the filter ctype.  The tclass runs in its own step, after the field generators, as the
// Ctype tclass does, since a dispatch function calls functions the field generators create
// for the members (GenPrintStmt calls a field's own Print when one exists).

#include "include/amc.h"

// -----------------------------------------------------------------------------

// The dispatch whose type field the current tfunc generates for.
amc::FDispatch &amc::Disp_Cur() {
    return *amc::_db.genctx.p_field->p_ctype->c_dispatch;
}

// Create a function of the current Dispatch tfunc, keyed <field>.<NAME>, NAME defaulting to
// the tfunc's name.  The generator gives the function its name and arguments.
amc::FFunc &amc::Disp_CreateFunc(algo::strptr name DFLTVAL("")) {
    amc::FFunc &func = amc::CreateCurFunc(false, name);
    func.glob = true;
    return func;
}

// -----------------------------------------------------------------------------

void amc::tclass_Dispatch() {
}

// -----------------------------------------------------------------------------

// Run tclass Dispatch on the type field of each dispatch of the namespace.
void amc::gen_ns_dispatch() {
    amc::FNs &ns = *amc::_db.c_ns;
    amc::_db.genctx.p_ns = &ns;
    ind_beg(amc::ns_c_dispatch_curs, disp, ns) {
        amc::_db.genctx.p_ctype = disp.p_dispatch;
        amc::_db.genctx.p_field = c_field_Find(*disp.p_dispatch, 0);
        amc::ResetVars(amc::_db.genctx);
        amc::GenTclass(amc_tclass_Dispatch);
    }ind_end;
    amc::_db.genctx.p_ctype = NULL;
    amc::_db.genctx.p_field = NULL;
}

// -----------------------------------------------------------------------------

// Create new fields for dispatch filters.
void amc::Disp_NewField() {
    Filter_NewField();
}

// -----------------------------------------------------------------------------

void amc::gen_dispenum() {
    Disp_CreateFromMsg();
    // Check each dispatch ctype against the members, and make an integer case an enum of them.
    ind_beg(amc::_db_dispatch_curs, dispatch, amc::_db) {
        Disp_PrepCtype(dispatch);
    }ind_end;
    Disp_CheckRef();
}
