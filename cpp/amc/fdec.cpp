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
// Source: cpp/amc/fdec.cpp -- Decimal types
//

#include "include/amc.h"

// VAL as a C++ decimal literal.  The i64 minimum has no negative decimal literal (its magnitude
// does not fit i64), so spell it with the standard -max-1 idiom.
static tempstr I64Literal(i64 val) {
    tempstr retval;
    if (val == i64(0x8000000000000000ULL)) {
        retval << "(-9223372036854775807LL-1)";
    } else {
        retval << val << "LL";
    }
    return retval;
}

// Compute the numeric range that the fdec field's storage holds, once per field; the Dec
// tfuncs generate their range checks from the stored bounds.  An arg with no integer range
// cannot back those checks, so the run fails naming the field and its arg.  Check the decimal
// place count here too, before any tfunc builds arithmetic from it.
void amc::tclass_Dec() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFdec &fdec = *field.c_fdec;
    bool numrange = GetMinMax(*field.p_arg, fdec.nummin, fdec.nummax, fdec.issigned);
    if (!numrange) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numtype"
              <<Keyval("field",field.field)
              <<Keyval("arg",field.arg)
              <<Keyval("comment","fdec arg must resolve to an integer builtin"));
    }
    // Every Dec quantity (scale, bounds, integer portion, parsed digits) is spelled with the
    // integer builtin the arg stands for; the arg's own type appears only where storage is touched.
    amc::BltinId bltin_id(amc_BltinIdEnum(0));
    bool bltin_known = amc::GetBltinId(*field.p_arg, bltin_id);
    Set(R, "$Numtype", bltin_known ? strptr(value_ToCstr(bltin_id)) : strptr(field.p_arg->cpp_type));
    tempstr badcast = amc::BadBltinCast(*field.p_arg);
    if (numrange && ch_N(badcast)) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numcast"
              <<Keyval("field",field.field)
              <<Keyval("arg",field.arg)
              <<Keyval("comment",badcast));
    }
    // A Bitfld occupies WIDTH bits of another field's word, so take the bounds from the width
    // when it is narrower than the arg, and move both ends together.  Read them from
    // FieldMinStore and FieldMaxStore, the same answer the fconst check asks for.
    if (numrange && field.c_bitfld) {
        (void)amc::FieldMinStore(field, fdec.nummin);
        (void)amc::FieldMaxStore(field, fdec.nummax);
    }
    // The place count must be at least one and at most the places whose scale both the powers
    // of ten (table ends at 17) and the field's storage hold; any other count fails the run
    // naming the field.
    int maxplace = 17;
    while (maxplace > 0 && u64(algo::I64Power10(maxplace)) > fdec.nummax) {
        maxplace--;
    }
    if (fdec.nplace < 1 || fdec.nplace > maxplace) {
        algo_lib::_db.exit_code++;
        tempstr comment;
        if (maxplace == 0) {
            comment << "fdec field holds no decimal place: its range stops below ten";
        } else {
            comment << "fdec nplace must be in 1.." << maxplace;
        }
        prerr("amc.bad_nplace"
              <<Keyval("field",field.field)
              <<Keyval("nplace",fdec.nplace)
              <<Keyval("comment",comment));
    }
}

// Generate $name_GetDouble: return the fixed-point field as a double, dividing by the decimal scale.
void amc::tfunc_Dec_GetDouble() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;

    amc::FFdec &fdec = *field.c_fdec;
    Set(R, "$fromdbl", tempstr() << algo::I64Power10(fdec.nplace));
    Set(R, "$fldval", FieldvalExpr(field.p_ctype, field,"$parname"));

    amc::FFunc& func = amc::CreateCurFunc();
    Ins(&R, func.ret  , "double",false);
    Ins(&R, func.proto, "$name_GetDouble($Cparent)",false);
    Ins(&R, func.body, "double ret;");
    Ins(&R, func.body, "ret = $fldval / double($fromdbl);");
    Ins(&R, func.body, "return ret;");
}

// Generate $name_GetInt: return the integer portion of the fixed-point field, dividing by the decimal scale.
void amc::tfunc_Dec_GetInt() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;

    amc::FFdec &fdec = *field.c_fdec;
    Set(R, "$scale", tempstr() << algo::I64Power10(fdec.nplace));
    Set(R, "$fldval", FieldvalExpr(field.p_ctype, field,"$parname"));

    amc::FFunc& func = amc::CreateCurFunc();
    Ins(&R, func.ret  , "$Numtype",false);
    Ins(&R, func.comment  , "Return integer portion (divide number by $scale)",false);
    Ins(&R, func.proto, "$name_GetInt($Cparent)",false);
    Ins(&R, func.body, "$Numtype ret;");
    Ins(&R, func.body, "ret = $fldval / $scale;");
    Ins(&R, func.body, "return ret;");
}

// Generate the ctype's GetScale accessor returning the fixed-point scale constant, only when
// the ctype carries a single fdec field.
void amc::tfunc_Dec_GetScale() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;

    amc::FFdec &fdec = *field.c_fdec;
    Set(R, "$scale", tempstr() << algo::I64Power10(fdec.nplace));
    Set(R, "$Name", name_Get(*field.p_ctype));

    // The convenience accessor is named after the ctype, so it exists only when the ctype carries
    // a single fdec field; with two, the second definition would collide with the first.
    int nfdec = 0;
    ind_beg(amc::ctype_c_field_curs,fld2,*field.p_ctype) {
        nfdec += fld2.c_fdec != NULL;
    }ind_end;
    if (nfdec == 1) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.ret  , "$Numtype",false);
        Ins(&R, func.comment  , "Return constant $scale",false);
        Ins(&R, func.proto, "$Name_GetScale()",false);
        Ins(&R, func.body, "return $scale;");
    }
}

// Generate $name_qSetDouble: set the fixed-point field from a double, rounding to the nearest representable value.
void amc::tfunc_Dec_qSetDouble() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;

    amc::FFdec &fdec = *field.c_fdec;
    Set(R, "$fromdbl", tempstr() << algo::I64Power10(fdec.nplace));

    amc::FFunc& qsetdbl = amc::CreateCurFunc();
    qsetdbl.inl = true;
    Ins(&R, qsetdbl.comment, "Set value of field $name.");
    Ins(&R, qsetdbl.comment, "The value is rounded to the nearest integer.");
    Ins(&R, qsetdbl.comment, "This ensures that truncation of a near-integer value does not occur.");
    Ins(&R, qsetdbl.comment, "Example: 1.3 cannot be represented exactly as a double, the actual");
    Ins(&R, qsetdbl.comment, "stored value will be 1.29999999. when we apply C truncation,");
    Ins(&R, qsetdbl.comment, "we want to end up with 1.3, not 1.2.");
    Ins(&R, qsetdbl.ret  , "void",false);
    Ins(&R, qsetdbl.proto, "$name_qSetDouble($Parent, double val)",false);
    Ins(&R, qsetdbl.body, "double intval = val * $fromdbl + (val > 0 ? 0.5 : -0.5);");
    // determine min and max value for the field.
    Ins(&R, qsetdbl.body, "// set underlying field.");
    Ins(&R, qsetdbl.body, AssignExpr(field, "$parname", "intval", true)<<";");
}

// Generate $name_SetDoubleMaybe: store VAL scaled and rounded to the nearest scaled integer,
// returning false when that integer is outside the field's range.
// Check both bounds before the rounding, against the field's range widened by the half unit
// that the rounding moves: maxval must be accepted (214748364.7 scales to exactly 2147483647,
// the top of an i32 field with one implied place) while a value that rounds to maxval+1 must
// not, and the bottom of the range needs the same allowance or a value that rounds up to
// minval is refused while its mirror at the top stores.  Half a unit also keeps the upper bound
// safe for a field as wide as the double's integer reach: converting the type's maximum to a
// double rounds it up to the next power of two, and half a unit disappears into that rounding,
// leaving the bound strict, so no double at or above the type's magnitude is stored (that would
// be undefined behavior).  At the bottom of such a field the type's minimum is a power of two,
// exactly representable, and the half unit disappears the other way: the strict bound then
// refuses the minimum, a double whose neighbors are a thousand units away.
void amc::tfunc_Dec_SetDoubleMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;

    amc::FFdec &fdec = *field.c_fdec;
    Set(R, "$fromdbl", tempstr() << algo::I64Power10(fdec.nplace));

    amc::FFunc& setdoublex = amc::CreateCurFunc();
    Ins(&R, setdoublex.comment, "Set value of field $name, using rounding.");
    Ins(&R, setdoublex.comment, "If value is out of range for the target type, return false.");
    Ins(&R, setdoublex.ret  , "bool",false);
    Ins(&R, setdoublex.proto, "$name_SetDoubleMaybe($Parent, double val)",false);
    Ins(&R, setdoublex.body, "double intval = val * $fromdbl;");
    // Find expressions for the min and max value of the field, of type u64.
    if (fdec.issigned) {
        Ins(&R, setdoublex.body, tempstr()<<"$Numtype minval = $Numtype("<<I64Literal(i64(fdec.nummin))<<");");
        Ins(&R, setdoublex.body, tempstr()<<"$Numtype maxval = $Numtype("<<I64Literal(i64(fdec.nummax))<<");");
    } else {
        Ins(&R, setdoublex.body, tempstr()<<"$Numtype minval = $Numtype("<<u64(fdec.nummin)<<"ULL);");
        Ins(&R, setdoublex.body, tempstr()<<"$Numtype maxval = $Numtype("<<u64(fdec.nummax)<<"ULL);");
    }
    Set(R, "$setexpr", AssignExpr(field, "$parname", "intval", true));
    Ins(&R, setdoublex.body, "bool retval = intval > double(minval) - 0.5;// minval rounds in, minval-1 rounds out");
    Ins(&R, setdoublex.body, "retval &= intval < double(maxval) + 0.5;// maxval rounds in, maxval+1 rounds out");
    Ins(&R, setdoublex.body, "if (retval) {");
    Ins(&R, setdoublex.body, "    intval = intval + (val > 0 ? 0.5 : -0.5);");
    Ins(&R, setdoublex.body, "    $setexpr; // set underlying field.");
    Ins(&R, setdoublex.body, "}");
    Ins(&R, setdoublex.body, "return retval;");
}

// Generate $name_ReadStrptrMaybe: parse a decimal string into the scaled integer that the field
// stores, returning false on a bad character or a value the field cannot hold.
void amc::tfunc_Dec_ReadStrptrMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFdec &fdec = *field.c_fdec;

    u64 posmax = fdec.nummax;
    u64 negmax = fdec.issigned ? u64(0) - fdec.nummin : posmax;
    tempstr limdiv;
    tempstr limmod;
    if (negmax/10 == posmax/10) {
        limdiv << posmax/10 << "ULL";
    } else {
        limdiv << "neg ? " << negmax/10 << "ULL : " << posmax/10 << "ULL";
    }
    if (negmax%10 == posmax%10) {
        limmod << posmax%10 << "ULL";
    } else {
        limmod << "neg ? " << negmax%10 << "ULL : " << posmax%10 << "ULL";
    }
    Set(R, "$limdiv", limdiv);
    Set(R, "$limmod", limmod);
    Set(R, "$nplace", tempstr() << fdec.nplace);

    // Default read function.  It can be improved: instead of reading a double, parse the dot and
    // adjust the number later.
    if (HasReadQ(*field.p_ctype)) {
        amc::FFunc& tryread = amc::CreateCurFunc();
        Ins(&R, tryread.ret  , "bool",false);
        Ins(&R, tryread.proto, "$name_ReadStrptrMaybe($Parent, algo::strptr in)",false);
        Ins(&R, tryread.body, "int index = 0;");
        Ins(&R, tryread.body, "int neg = false;");
        Ins(&R, tryread.body, "// skip leading sign");
        Ins(&R, tryread.body, "if (index < in.n_elems && (in.elems[index] == '+' || in.elems[index] == '-')) {");
        Ins(&R, tryread.body, "    neg = in.elems[index]=='-';");
        Ins(&R, tryread.body, "    index++;");
        Ins(&R, tryread.body, "};");
        Ins(&R, tryread.body, "// parse digits");
        Ins(&R, tryread.body, "u64 val = 0;");
        Ins(&R, tryread.body, "int ndot = 0; // number of . encountered");
        Ins(&R, tryread.body, "int nfrac = 0; // read up to NFRAC digits after .; if not found, fill in");
        Ins(&R, tryread.body, "bool ok = true;// overflow or bad char");
        // Admit a digit only when it keeps the u64 magnitude within what the field holds, tested
        // before the multiply, because the store narrows silently.  Pick the limits once from the
        // sign: a signed field reaches one unit further down than up.
        Ins(&R, tryread.body, "u64 limdiv = $limdiv;// largest magnitude the field holds for this sign, over 10");
        Ins(&R, tryread.body, "u64 limmod = $limmod;// and that magnitude's last digit");
        Ins(&R, tryread.body, "for (; index < in.n_elems; index++) {");
        Ins(&R, tryread.body, "    char c = in.elems[index];");
        Ins(&R, tryread.body, "    if (c == '.') {");
        Ins(&R, tryread.body, "        ok &= ndot == 0; // max 1 dot");
        Ins(&R, tryread.body, "        ndot++;");
        Ins(&R, tryread.body, "    } else if (algo_lib::DigitCharQ(c)) {");
        Ins(&R, tryread.body, "        if (nfrac < $nplace) { // ignore digits after $nplace'th");
        Ins(&R, tryread.body, "            u64 digit = c - '0';");
        Ins(&R, tryread.body, "            ok &= val < limdiv || (val == limdiv && digit <= limmod);// val*10+digit must fit the field");
        Ins(&R, tryread.body, "            val = val*10 + digit;");
        Ins(&R, tryread.body, "            nfrac += ndot>0;");
        Ins(&R, tryread.body, "        }");
        Ins(&R, tryread.body, "    } else {");
        Ins(&R, tryread.body, "        ok = false; // unknown char");
        Ins(&R, tryread.body, "    }");
        Ins(&R, tryread.body, "}");
        Ins(&R, tryread.body, "while (nfrac < $nplace) {// insert missing");
        Ins(&R, tryread.body, "    ok &= val <= limdiv;// val*10 must fit the field");
        Ins(&R, tryread.body, "    val = val*10;");
        Ins(&R, tryread.body, "    nfrac++;");
        Ins(&R, tryread.body, "}");
        if (fdec.issigned) {
            Ins(&R, tryread.body, "i64 final_val = i64(neg ? 0 - val : val);// negate in u64: -val at the type minimum has no positive form");
        } else {
            Ins(&R, tryread.body, "u64 final_val = val;");
            Ins(&R, tryread.body, "ok &= !neg;");
        }
        Ins(&R, tryread.body, "if (ok) {");
        Ins(&R, tryread.body, tempstr()<<"    "<<AssignExpr(field, "$parname", "final_val", true)<<";// store value");
        Ins(&R, tryread.body, "}");
        Ins(&R, tryread.body, "return ok;");
    }
}

// Generate $name_Print: format the fixed-point field as a decimal string.
void amc::tfunc_Dec_Print() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FFdec &fdec = *field.c_fdec;

    if (amc::HasStringPrintQ(*field.p_ctype)) {
        amc::FFunc& print = amc::CreateCurFunc();
        Ins(&R, print.ret  , "void",false);
        Ins(&R, print.proto, "$name_Print($Parent, cstring &outstr)",false);
        Set(R, "$nplace", tempstr() << field.c_fdec->nplace);
        Set(R, "$fldval", FieldvalExpr(field.p_ctype, field,"$parname"));
        Set(R, "$name", name_Get(field));
        Set(R, "$fixed", fdec.fixedfmt ? "true" : "false");
        Ins(&R, print.body, "$Numtype value = $fldval;");
        Ins(&R, print.body, "ch_Reserve(outstr, 64);");
        if (fdec.issigned) {
            // Negate after widening to u64: -value in the field's own type is undefined at the type
            // minimum, and the wrapped value would sign-extend into a garbage u64 magnitude.
            Ins(&R, print.body, "u64 magnitude = u64(value);");
            Ins(&R, print.body, "if (value < 0) {");
            Ins(&R, print.body, "    ch_Alloc(outstr) = '-';");
            Ins(&R, print.body, "    magnitude = 0 - u64(value);");
            Ins(&R, print.body, "}");
        }
        Set(R, "$magnitude", fdec.issigned ? "magnitude" : "value");
        Ins(&R, print.body, "u8 *$name_start = (u8*)(outstr.ch_elems + outstr.ch_n);");
        Ins(&R, print.body, "outstr.ch_n += algo::u64_FmtBufDec($magnitude, $nplace, $name_start, $fixed);");
    }
}
