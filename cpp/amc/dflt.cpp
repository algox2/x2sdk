// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2023 Astra
// Copyright (C) 2019 NYSE | Intercontinental Exchange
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
// Source: cpp/amc/dflt.cpp -- Field default
//

#include "include/amc.h"

static bool UseCdfltQ(dmmeta::ReftypePkey &reftype) {
    return !(reftype == dmmeta_Reftype_reftype_Ptr
             || reftype == dmmeta_Reftype_reftype_Upptr
             || reftype == dmmeta_Reftype_reftype_Varlen
             || reftype == dmmeta_Reftype_reftype_Opt);
}

// -----------------------------------------------------------------------------

// Compute the C++ expression for FIELD's default value: the field's own dflt or, for a
// reftype that stores the value inline, the value type's cdflt row.  A cextern type
// initialized by memset gets 0 in place of an empty default.  An empty result means no
// default; print emitters compare against the expression to skip default-valued fields.
tempstr amc::DfltExprVal(amc::FField &field) {
    tempstr dflt;
    dflt << field.dflt;
    if (UseCdfltQ(field.reftype)) {
        if (ch_N(dflt) == 0 && field.p_arg->c_cdflt) {
            dflt = field.p_arg->c_cdflt->dflt.value;
        }
    }
    // pick a default for memset
    if (field.p_arg->c_cextern && field.p_arg->c_cextern->initmemset && !ch_N(dflt)) {
        dflt = "0";
    }
    return dflt;
}

// -----------------------------------------------------------------------------

// Compute the initialization expression for a bitfield: the field's dflt, squashed to empty
// when it is a no-op (bool false, or 0 when the value type's cdflt is already 0).  The
// source field's initializer zeroes every bit, so an empty result tells the bitfield Init
// generator to emit no initialization step.
tempstr amc::DfltExprBitfld(amc::FField &field) {
    tempstr dflt;
    dflt << field.dflt;
    if (field.arg == "bool" && dflt == "false") {
        dflt="";// squash no-op default
    }
    if (field.p_arg->c_cdflt && field.p_arg->c_cdflt->dflt.value=="0" && dflt == "0") {
        dflt="";// squash no-op default
    }
    return dflt;
}

// -----------------------------------------------------------------------------

// Retarget the instance reference in DFLT, a field-default C++ expression.  A default may
// name the containing instance as *this (Field_UpdateDflt's message-length default
// ssizeof(*this)), and an emitter that names the instance differently (the Init function's
// parent parameter, a pool row, _db) substitutes PAREXPR for the reference.  Substitute
// each reference as a whole identifier, so a longer identifier that starts with the same
// characters (*thisvalue) survives verbatim.
// C++ spells the implicit object two ways: *this is the object, and this is a pointer to it.
// The pointer spelling substitutes the address of PAREXPR, parenthesized, so the member
// access in this->len binds to the whole address expression (&parent->len would take the
// address of the member).  Run both passes, because a reference left in either spelling
// would reach a generated non-member function, where neither name is declared.
void amc::DfltRetarget(cstring &dflt, strptr parexpr) {
    tempstr ptrexpr;
    ptrexpr << "(&" << parexpr << ")";
    algo::ReplaceIdent(dflt, "*this", parexpr);
    algo::ReplaceIdent(dflt, "this", ptrexpr);
}

// -----------------------------------------------------------------------------

// Compute the field's effective default (field.dflt) from the schema: a field with no
// explicit default inherits its value type's cdflt; a message's type field defaults to the
// msgtype constant, and its length field to the message-length expression.  A freshly
// constructed message then identifies its own type and length without caller involvement.
void amc::Field_UpdateDflt(amc::FField &field) {
    amc::FCtype& valtype = *(field).p_arg;
    if (UseCdfltQ(field.reftype)) {
        if (valtype.c_cdflt && !FldfuncQ(field) && !ch_N(field.dflt.value)) {
            field.dflt = valtype.c_cdflt->dflt;
        }
    }
    if (field.c_typefld && field.p_ctype->c_msgtype) {
        field.dflt.value = field.p_ctype->c_msgtype->type.value;
    }
    if (amc::FLenfld *lenfld = GetLenfld(field)) {
        if (field.p_ctype->c_msgtype) {
            // The default names the instance as *this; emitters that place it in a non-member context
            // retarget the reference textually (val.cpp).
            field.dflt.value = LenfldStoreExpr(*lenfld, "ssizeof(*this)");
        }
    }
}
