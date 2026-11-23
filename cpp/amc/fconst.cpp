// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Source: cpp/amc/fconst.cpp -- Constants, string <-> int conversion
//

#include "include/amc.h"

// -----------------------------------------------------------------------------

// Bit mask that FIELD's store applies to a value: the declared width for a Bitfld field,
// whose setter masks the store to those bits, and all ones for any other field.
// This is the one place the mask is computed.  The bitfield accessors, the decimal reader's
// range, an fconst value's range check and a length field's largest frame all ask here.
// The shift computes the mask for widths one to sixty-three, because a u64 has no shift by
// sixty-four or more.  A width of exactly sixty-four is legal and names every bit, so all
// ones is its exact mask.
// A width outside one to sixty-four is out of bounds, and the bitfield check reports it,
// naming the field, before any accessor is emitted.  This rule then falls back on all ones.
// test/amc/fconst_bitfld_width.ssim pins the accepted and refused widths, and
// amc.FconstBitfldWidth is the golden.
u64 amc::FieldStoreMask(amc::FField &field) {
    u64 retval = 0xffffffffffffffff;
    if (field.c_bitfld && field.c_bitfld->width >= 1 && field.c_bitfld->width < 64) {
        retval = (u64(1) << field.c_bitfld->width) - 1;
    }
    return retval;
}

// -----------------------------------------------------------------------------

// Max value that FIELD's store can hold: the arg type's max (GetMinMax), clamped to the bits
// the store keeps (FieldMaxStore).  Return false when the arg resolves to no integer type; the
// field then has no numeric range and MAX holds the widest-signed fallback.
bool amc::FieldMaxStore(amc::FField &field, u64 &max) {
    u64 minval = 0;
    bool issigned = false;
    bool known = amc::GetMinMax(*field.p_arg, minval, max, issigned);
    if (known) {
        max = u64_Min(max, amc::FieldStoreMask(field));
    }
    return known;
}

// -----------------------------------------------------------------------------

// Min value that FIELD's store can hold: the arg type's min (GetMinMax), raised to zero when
// the store keeps fewer bits than a signed arg type spans.  A Bitfld's Set masks the store to
// the declared width, and its Get casts those bits back to the arg type without
// sign-extending, so a 4-bit field with arg i8 stores -1 as 0xf and reads 15.  The store keeps
// the sign only when its bits, minus the sign bit, still reach the arg type's maximum (an
// 8-bit field with arg i8).  Return false when the arg resolves to no integer type; the field
// then has no numeric range and MIN holds the widest-signed fallback.
bool amc::FieldMinStore(amc::FField &field, u64 &min) {
    u64 maxval = 0;
    bool issigned = false;
    bool known = amc::GetMinMax(*field.p_arg, min, maxval, issigned);
    if (known && issigned && (amc::FieldStoreMask(field) >> 1) < maxval) {
        min = 0;
    }
    return known;
}

// -----------------------------------------------------------------------------

// Return the condition that a value named VALNAME, parsed as FIELD's arg type, must satisfy
// for FIELD's store to hold it unchanged; empty when the arg type cannot produce a value that
// the store narrows.
// A read parses into a temporary of the arg type and hands it to the field's Set, and a
// Bitfld's Set masks the store to the declared width.  So a 10-bit field with arg u16 takes
// "1024" from a tuple, parses it as 1024 and stores 0, a value the input never named.  The
// store's bounds (FieldMinStore, FieldMaxStore) say which end of the arg type's range it
// narrows, and each end contributes its own term.  A field spanning its whole arg type (8 bits
// over u8) and a 1-bit field with arg bool narrow neither end and need no condition, while a
// 7-bit field with arg i8 holds every positive value of the arg type and no negative one, so
// it takes the low-end term alone.
static tempstr FieldStoreRangeExpr(amc::FField &field, strptr valname) {
    tempstr ret;
    u64 argmin = 0;
    u64 argmax = 0;
    u64 minstore = 0;
    u64 maxstore = 0;
    bool issigned = false;
    bool known = amc::GetMinMax(*field.p_arg, argmin, argmax, issigned);
    known = known && amc::FieldMinStore(field, minstore);
    known = known && amc::FieldMaxStore(field, maxstore);
    bool lowterm = known && i64(minstore) > i64(argmin);
    bool highterm = known && maxstore < argmax;
    if (lowterm || highterm) {
        tempstr valexpr(valname);
        if (c_datafld_N(*field.p_arg) == 1) {
            // The arg type wraps its value in a single field, and Set stores through that field, so
            // compare the same expression.
            valexpr = amc::FieldvalExpr(field.p_arg, *c_datafld_Find(*field.p_arg,0), valname);
        }
        if (lowterm) {
            // The store holds no negative: the sign it drops reads back as a positive number, so refuse a
            // negative value outright.
            ret << valexpr << " >= 0";
        }
        if (lowterm && highterm) {
            ret << " && ";
        }
        if (highterm) {
            tempstr hexval;
            u64_PrintHex(maxstore, hexval, 2, true, false);
            ret << valexpr << " <= " << hexval;
        }
    }
    return ret;
}

// True when FIELD carries bitfields.  Its constants then name bits within a value and not
// whole values, so no constant names a value for print.
bool amc::FieldBitsetQ(amc::FField &field) {
    return !bh_bitfld_EmptyQ(field);
}

// True when FCONST is the first constant of its field, in the field's order, to carry its
// value.  Some fields give one value two or more names, and the code that prints a value, in
// every language, names it by the first.
bool amc::FirstFconstQ(amc::FFconst &fconst) {
    bool ret = true;
    ind_beg(amc::field_c_fconst_curs, other, *fconst.p_field) {
        if (&other == &fconst) {
            break;
        }
        ret = ret && other.cpp_value != fconst.cpp_value;
    }ind_end;
    return ret;
}

void amc::tclass_Fconst() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FNs &ns = *amc::_db.genctx.p_field->p_ctype->p_ns;
    bool is_string = FieldStringQ(field);

    vrfy(!FldfuncQ(field), "amc.gen_field_fconst  error:'fldfunc may not be combined with fconst'");
    Set(R, "$Enumtype", Enumtype(field));

    // Automatically create a ccast record for a single-field non-string ctype.  Example:
    // +    Status(tdm_StatusEnum arg) : status(bool(arg)) {}
    // +    operator tdm_StatusEnum() const { return tdm_StatusEnum(status); }
    if (!is_string && c_field_N(*field.p_ctype) == 1 && field.c_fcast && !FieldBitsetQ(field)) {
        field.c_fcast->expr = Enumtype(field);
    }

    // A zero-length fconst name is legal.  On a numeric field it is the enum's sentinel; on a
    // string field the name is only the C++ symbol's last component, and may end in an underscore.
    if (is_string) {
        tempstr text;
        text << "// compile-time string constants for "<<field.field<<"\n";
        int n=0;
        ind_beg(amc::field_c_fconst_curs, fconst, field) {
            text << "const char *";
            text << fconst.cpp_name;
            text << "\t = ";
            strptr_PrintCppQuoted(fconst.value.value, text, '"');
            text << ";\n";
            n++;
            // pick a break-point that avoids global diffs
            if (strptr_Hash(0,fconst.cpp_name)%100 > 90) {
                text << "\n";
                *ns.cpp << Tabulated(text, "\t", "ll", 2);
                ch_RemoveAll(text);
                n=0;
            }
        }ind_end;
        if (n > 0) {
            text << "\n";
            *ns.cpp << Tabulated(text, "\t", "ll", 2);
        }
    }
}

// Generate $name_GetEnum: read the field's stored value as its enum type.
void amc::tfunc_Fconst_GetEnum() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (!FieldStringQ(field) && !FieldBitsetQ(field)) {
        amc::FFunc& getenum = amc::CreateCurFunc();
        Ins(&R, getenum.comment, "Get value of field as enum type");
        Ins(&R, getenum.ret  , "$Enumtype", false);
        Ins(&R, getenum.proto, "$name_GetEnum($Cparent)", false);
        // bitfld / fbigend / fldfunc fields have no direct member; read via the generated accessor
        if (field.c_fbigend || field.c_bitfld || FldfuncQ(field)) {
            Ins(&R, getenum.body, "return $Enumtype($name_Get($pararg));");
        } else {
            Ins(&R, getenum.body, "return $Enumtype($parname.$name);");
        }
    }
}

void amc::tfunc_Fconst_SetEnum() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (!FieldStringQ(field) && !FieldBitsetQ(field)) {
        amc::FFunc& setenum = amc::CreateCurFunc();
        Ins(&R, setenum.comment, "Set value of field from enum type.");
        Ins(&R, setenum.ret  , "void", false);
        Ins(&R, setenum.proto, "$name_SetEnum($Parent, $Enumtype rhs)", false);
        Ins(&R, setenum.body, AssignExpr(field, "$parname", "rhs", true)<<";");
    }
}

// Generate $name_ToCstr: map the field's numeric value to its string constant, or NULL when none matches.
void amc::tfunc_Fconst_ToCstr() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (!FieldStringQ(field) && !FieldBitsetQ(field)) {
        amc::FFunc& tocstr = amc::CreateCurFunc();
        Ins(&R, tocstr.comment, "Convert numeric value of field to one of predefined string constants.");
        Ins(&R, tocstr.comment, "If string is found, return a static C string. Otherwise, return NULL.");
        Ins(&R, tocstr.ret  , "const char*", false);
        Ins(&R, tocstr.proto, "$name_ToCstr($Cparent)", false);
        Ins(&R, tocstr.body,  "const char *ret = NULL;");
        Ins(&R, tocstr.body,  "switch($name_GetEnum($pararg)) {");
        // Compose the switch statement; a value that several constants carry returns the name of the
        // first (FirstFconstQ).
        ind_beg(amc::field_c_fconst_curs, fconst, field) if (amc::FirstFconstQ(fconst)) {
            tempstr caselabel;
            strptr_PrintPadRight(fconst.cpp_name, caselabel,  30);
            Set(R, "$caselabel" , caselabel);
            Set(R, "$casestrval", name_Get(fconst));
            Ins(&R, tocstr.body,  "    case $caselabel: ret = \"$casestrval\";  break;");
        }ind_end;
        Ins(&R, tocstr.body,  "}");
        Ins(&R, tocstr.body,  "return ret;");
    }
}

// Generate $name_Print: emit the field as its string constant, falling back to the numeric value.
void amc::tfunc_Fconst_Print() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (!FieldStringQ(field) && !FieldBitsetQ(field)) {
        Set(R, "$getexpr", amc::FieldvalExpr(field.p_ctype,field,"$parname"));
        amc::FFunc& prn = amc::CreateCurFunc();
        Ins(&R, prn.comment, "Convert $name to a string. First, attempt conversion to a known string.");
        Ins(&R, prn.comment, "If no string matches, print $name as a numeric value.");
        Ins(&R, prn.ret  , "void", false);
        Ins(&R, prn.proto, "$name_Print($Cparent, algo::cstring &lhs)", false);
        Ins(&R, prn.body,  "const char *strval = $name_ToCstr($pararg);");
        Ins(&R, prn.body,  "if (strval) {");
        Ins(&R, prn.body,  "    lhs << strval;");
        Ins(&R, prn.body,  "} else {");
        Ins(&R, prn.body,  "    lhs << $getexpr;");
        Ins(&R, prn.body,  "}");
    }
}

// Generate $name_SetStrptrMaybe: set the field from a string constant, returning false when the string matches none.
void amc::tfunc_Fconst_SetStrptrMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (!FieldStringQ(field) && !FieldBitsetQ(field)) {
        amc::FFunc& mbssp = amc::CreateCurFunc();
        Ins(&R, mbssp.comment, "Convert string to field.");
        Ins(&R, mbssp.comment, "If the string is invalid, do not modify field and return false.");
        Ins(&R, mbssp.comment, "In case of success, return true");
        Ins(&R, mbssp.ret  , "bool", false);
        Ins(&R, mbssp.proto, "$name_SetStrptrMaybe($Parent, algo::strptr rhs)", false);
        Ins(&R, mbssp.body,  "bool ret = false;");
        Ins(&R, mbssp.body,  "switch (elems_N(rhs)) {");
        // compute list of enumstr and index it by length.
        amc::enumstr_len_RemoveAll();
        amc::enumstr_RemoveAll();
        ind_beg(amc::field_c_fconst_curs, fconst, field) {
            amc::Enumstr key(ch_N(name_Get(fconst)), algo::RnullStr8(FirstN(strptr(name_Get(fconst)),8)));
            amc::ind_enumstr_len_GetOrCreate(key.len);        // pre-create
            amc::FEnumstr &enumstr = amc::ind_enumstr_GetOrCreate(key);
            c_fconst_Insert(enumstr, fconst);
        }ind_end;
        while (amc::FEnumstrLen *enumstr_len = amc::bh_enumstr_len_RemoveFirst()) {
            int len = enumstr_len->len;
            Ins(&R, mbssp.body, tempstr()<<"case "<<len<<": {");
            if (enumstr_len->len == 0) {
                // A zero-length name is the enum's sentinel member (a proctype:"" or unit:"" row), which the
                // empty string converts to.  At most one such fconst exists per field, because the name is part
                // of the fconst's key, so the bucket holds at most one entry.
                if (bh_enumstr_N(*enumstr_len) > 0) {
                    amc::FFconst *fconst = amc::c_fconst_Find(*amc::bh_enumstr_First(*enumstr_len), 0);
                    Set(R, "$Const", fconst->cpp_name);
                    Ins(&R, mbssp.body, tempstr()<<"    $name_SetEnum($pararg,$Const);");
                    Ins(&R, mbssp.body, tempstr()<<"    ret = true;");
                }
            } else {
                Ins(&R, mbssp.body, tempstr()<<"    switch ("<<amc::VarStringToInteger("rhs",len <= 8? len : 8)<<") {");
                while (amc::FEnumstr *enumstr = amc::bh_enumstr_RemoveFirst(*enumstr_len)) {
                    Ins(&R, mbssp.body, tempstr()<<"    case "<<amc::ConstStringToCaseLabel(enumstr->enumstr.str)<<": {");
                    ind_beg(amc::enumstr_c_fconst_curs, fconst, *enumstr) {
                        Set(R, "$Const", fconst.cpp_name);
                        if (len>8) {
                            tempstr val;
                            strptr_PrintCpp(RestFrom(strptr(name_Get(fconst)),8), val);
                            Set(R, "$remain", tempstr()<<len-8);
                            Set(R, "$Val", val);
                            Ins(&R, mbssp.body, "        if (memcmp(rhs.elems+8,$Val,$remain)==0) { $name_SetEnum($pararg,$Const); ret = true; break; }");
                        } else {
                            Ins(&R, mbssp.body, "        $name_SetEnum($pararg,$Const); ret = true; break;");
                        }
                    }ind_end;
                    if (len>8) {
                        Ins(&R, mbssp.body, "        break;");
                    }
                    Ins(&R, mbssp.body, "    }");
                }
                Ins(&R, mbssp.body, "    }");
            }
            Ins(&R, mbssp.body, "    break;");// top case
            Ins(&R, mbssp.body, "}");
        }
        Ins(&R, mbssp.body,  "}");
        Ins(&R, mbssp.body,  "return ret;");
    }
}

// Generate $name_SetStrptr: set the field from a string constant, using the supplied default when none matches.
void amc::tfunc_Fconst_SetStrptr() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (!FieldStringQ(field) && !FieldBitsetQ(field)) {
        amc::FFunc& ssp = amc::CreateCurFunc();
        Ins(&R, ssp.comment, "Convert string to field.");
        Ins(&R, ssp.comment, "If the string is invalid, set numeric value to DFLT");
        Ins(&R, ssp.ret  , "void", false);
        Ins(&R, ssp.proto, "$name_SetStrptr($Parent, algo::strptr rhs, $Enumtype dflt)", false);
        Ins(&R, ssp.body,  "if (!$name_SetStrptrMaybe($pararg,rhs)) $name_SetEnum($pararg,dflt);");
    }
}

// Generate $name_ReadStrptrMaybe: read the field from a string, trying the string constant
// first, then the underlying type.
void amc::tfunc_Fconst_ReadStrptrMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    if (!FieldStringQ(field)  && !FieldBitsetQ(field) && HasReadQ(*field.p_ctype)) {
        amc::FFunc& rd = amc::CreateCurFunc();
        Ins(&R, rd.comment, "Convert string to field. Return success value");
        Ins(&R, rd.ret  , "bool", false);
        Ins(&R, rd.proto, "$name_ReadStrptrMaybe($Parent, algo::strptr rhs)", false);
        Ins(&R, rd.body    , "bool retval = false;");
        Ins(&R, rd.body    , "retval = $name_SetStrptrMaybe($pararg,rhs); // try symbol conversion");
        Ins(&R, rd.body    , "if (!retval) { // didn't work? try reading as underlying type");
        // A field whose stores route through the generated Set (no direct member, or a Set with side
        // effects) reads into a temporary.  The symbolic path above stores via SetEnum, and the numeric
        // fallback must match it.
        if (AssignViaSetQ(field)) {
            Ins(&R, rd.body, "    $Fldtype $name_tmp;");
            Ins(&R, rd.body, "    retval = $Fldtype_ReadStrptrMaybe($name_tmp, rhs);");
            tempstr rangeexpr = FieldStoreRangeExpr(field, "$name_tmp");
            if (ch_N(rangeexpr) > 0) {
                Ins(&R, rd.body, tempstr()<<"    retval = retval && ("<<rangeexpr<<");// value must fit the field's store");
            }
            Ins(&R, rd.body, "    if (retval) {");
            Ins(&R, rd.body, "        $name_Set($pararg, $name_tmp);");
            Ins(&R, rd.body, "    }");
        } else {
            Ins(&R, rd.body, "    retval = $Fldtype_ReadStrptrMaybe($parname.$name,rhs);");
        }
        Ins(&R, rd.body    , "}");
        Ins(&R, rd.body    , "return retval;");
    }
}

// -----------------------------------------------------------------------------

// Read VALUE as one complete C++ integer literal, the spelling that generated code hands the
// compiler: an optional sign, then 0x and hex digits, or a leading zero and octal digits, or
// decimal digits, then an optional u/U/l/L type suffix and nothing more.  MAG receives the
// magnitude, NEG whether a minus sign preceded it, and FIT whether the magnitude fits 64 bits;
// when it does not, MAG has wrapped and says nothing about the value.
// The bases are the compiler's: a value spelled 0377 stores 255, and a checker reading it as
// decimal 377 would reject a constant that fits a u8 store.
// Return false when the value is spelled as anything else (an expression, a character literal,
// an LE_STR, a binary or digit-separated literal, a name only the compiler resolves), since
// such a value carries no number that a range can be compared with.
static bool ReadIntlitMaybe(algo::strptr value, u64 &mag, bool &neg, bool &fit) {
    int i = 0;
    int n = value.n_elems;
    u64 base = 10;
    mag = 0;
    neg = false;
    fit = true;
    if (i < n && (value[i] == '+' || value[i] == '-')) {
        neg = value[i] == '-';
        i++;
    }
    if (i + 1 < n && value[i] == '0' && (value[i+1] == 'x' || value[i+1] == 'X')) {
        base = 16;
        i += 2;
    } else if (i + 1 < n && value[i] == '0') {
        // Leave the zero that selects the base where it stands, because it is also a digit of the
        // value.  Consuming it makes "0u", a bare zero with a type suffix, read as a literal with no
        // digits, which returns false and exempts the value from the range check.
        base = 8;
    }
    int first = i;
    bool digitq = true;
    while (digitq && i < n) {
        u8 digit = 0;
        int hexq = algo::ParseHex1(value[i], digit);
        digitq = hexq != 0 && u64(digit) < base;
        if (digitq) {
            fit = fit && mag <= (u64(-1) - digit) / base;
            mag = mag * base + digit;
            i++;
        }
    }
    bool anydigit = i > first;
    while (i < n && (value[i] == 'u' || value[i] == 'U' || value[i] == 'l' || value[i] == 'L')) {
        i++;
    }
    return anydigit && i == n;
}

// -----------------------------------------------------------------------------

// Validate each fconst's value against the store of the field it names.  A ten-bit bitfield
// with arg u32 that carries an fconst of 2000 sets 976 through the generated Set, so a tuple
// naming that symbol comes back holding a number the schema never named.  Hold the value to
// the store's bounds (FieldMinStore, FieldMaxStore), which the field's reader already
// imposes; a value outside them fails the run naming the fconst and the range.
// The store bounds a magnitude one side at a time: the positive side reaches the store's
// maximum, and the negative side reaches the negation of its minimum, which is zero for an
// unsigned store.  Keeping sign and magnitude apart lets an unsigned store hold every value
// up to 18446744073709551615.
// Do not bound a value that is no complete integer literal (a shift expression, character
// literal, LE_STR, a name only the C++ compiler resolves), nor a field whose arg resolves
// to no integer type.  Report a magnitude that outruns 64 bits.
// The fconsts of a field that sources bitfields are masks, so a word using its top bit
// carries a mask past its own signed maximum by design; gen_check_bitfld bounds each.
void amc::gen_check_fconst() {
    ind_beg(amc::_db_fconst_curs, fconst, amc::_db) {
        amc::FField &field = *fconst.p_field;
        u64 mag = 0;
        bool neg = false;
        bool fit = false;
        u64 argmin = 0;
        u64 argmax = 0;
        u64 minstore = 0;
        u64 maxstore = 0;
        bool issigned = false;
        bool numeric = ReadIntlitMaybe(fconst.value.value, mag, neg, fit) && !FieldBitsetQ(field);
        bool known = numeric && amc::GetMinMax(*field.p_arg, argmin, argmax, issigned);
        known = known && amc::FieldMinStore(field, minstore);
        known = known && amc::FieldMaxStore(field, maxstore);
        bool inrange = true;
        if (known) {
            u64 magmax = neg ? u64(0) - minstore : maxstore;
            inrange = fit && mag <= magmax;
        }
        if (!inrange) {
            tempstr minstr;
            tempstr maxstr;
            if (issigned) {
                minstr << i64(minstore);
                maxstr << i64(maxstore);
            } else {
                minstr << minstore;
                maxstr << maxstore;
            }
            prerr("amc.fconst_range"
                  <<Keyval("fconst",fconst.fconst)
                  <<Keyval("value",fconst.value)
                  <<Keyval("min",minstr)
                  <<Keyval("max",maxstr)
                  <<Keyval("comment","fconst value does not fit the field's store and would be stored masked"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
}
