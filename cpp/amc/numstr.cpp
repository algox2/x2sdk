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
// Source: cpp/amc/numstr.cpp -- Small strings
//

#include "include/amc.h"

// The pad budget of the generated SetnumMaybe.  Its on-stack format buffer is two
// budgets long and the digits fill at most the top budget (a u64 in base 2 is 64
// digits), so one budget of pad fits below them.  A larger min_len would under-pad
// and let the sign overwrite a pad character, so tclass_Numstr rejects it.
static const i32 numstr_pad_budget = 64;

// -----------------------------------------------------------------------------

// The character encoding digit zero in numstr base BASE: NUL in base 256, ' ' in
// base 95, '0' otherwise
static char ZeroDigit(i32 base) {
    return base == 256 ? '\0' : base == 95 ? ' ' : '0';
}

// True if CH encodes a digit of numstr base BASE: any byte in base 256, any
// printable character in base 95, and in bases 2..36 the digits and letters (either
// case) that Getnum accepts
static bool BaseDigitQ(i32 base, char ch) {
    bool retval = false;
    if (base == 256) {
        retval = true;
    } else if (base == 95) {
        retval = ch >= ' ' && ch <= '~';
    } else {
        retval = ch >= '0' && ch < '0' + i32_Min(base,10);
        retval |= base > 10 && ch >= 'a' && ch < 'a' + base - 10;
        retval |= base > 10 && ch >= 'A' && ch < 'A' + base - 10;
    }
    return retval;
}

// -----------------------------------------------------------------------------

// Set up the numeric-range substitution variables shared by the numstr tfuncs, and
// fail the amc run on a spec whose stored strings would not parse back: a pad or
// base the sign is confused with, a pad that reads as a digit, or a min_len wider
// than the string, the pad budget, or the room for the sign
void amc::tclass_Numstr() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FSmallstr &smallstr = *field.c_smallstr;
    amc::FNumstr &numstr = *smallstr.c_numstr;
    bool numrange = GetMinMax(*numstr.p_numtype, numstr.nummin, numstr.nummax, numstr.issigned);
    if (!numrange) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numtype"
              <<Keyval("field",smallstr.field)
              <<Keyval("numtype",numstr.numtype)
              <<Keyval("comment","numstr numtype must resolve to an integer builtin"));
    }
    // Getnum returns the numtype and Geti64 reads it as an i64, so a wrapper numtype needs both the
    // construct and the read-out conversion.  Report the field here, not in cpp/gen.
    tempstr badcast = amc::BadBltinCast(*numstr.p_numtype);
    if (numrange && ch_N(badcast)) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numcast"
              <<Keyval("field",smallstr.field)
              <<Keyval("numtype",numstr.numtype)
              <<Keyval("comment",badcast));
    }

    tempstr min_str;
    tempstr max_str;
    u64_PrintHex(numstr.nummin, min_str, 0, true, true);
    u64_PrintHex(numstr.nummax, max_str, 0, true, true);

    Set(R, "$nummin", min_str);
    Set(R, "$nummax", max_str);
    if (numstr.issigned) {
        Set(R, "$nummin", "i64($nummin)");
        Set(R, "$nummax", "i64($nummax)");
    }
    Set(R,"$Rtype", amc::NsToCpp(numstr.numtype));
    // Pad rules judge the byte the generated code pads with, not the attr's spelling: pad:"" and
    // pad:0 both pad NUL.  An rpascal string carries its length, so no pad rule applies.
    char pad = PadChar(smallstr);
    bool leftpad = smallstr.strtype == dmmeta_Strtype_strtype_leftpad;
    bool rightpad = smallstr.strtype == dmmeta_Strtype_strtype_rightpad;
    // the NUL pad is refused on a signed numstr, in both the LnullStr and RnullStr styles
    if (numstr.issigned && (leftpad || rightpad) && pad == '\0') {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numstr"
              <<Keyval("field",smallstr.field)
              <<Keyval("comment","signed numstr cannot use the NUL pad"));
    }
    // In base 95 and 256 '-' is a digit, so SetnumMaybe(13) in base 95 writes '-', which Getnum
    // strips as a sign and reads as 0.  A signed numstr cannot use these bases.
    if (numstr.issigned && (numstr.base == 95 || numstr.base == 256)) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numstr"
              <<Keyval("field",smallstr.field)
              <<Keyval("base",numstr.base)
              <<Keyval("comment","signed numstr cannot use a base where '-' is a digit"));
    }
    // Reading strips the strtype pad, so a digit pad is ambiguous.  On the left only zero is safe;
    // on the right no digit is, since a stripped trailing zero divides the value by the base.
    if (leftpad && BaseDigitQ(numstr.base, pad) && pad != ZeroDigit(numstr.base)) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numstr"
              <<Keyval("field",smallstr.field)
              <<Keyval("pad",smallstr.pad)
              <<Keyval("base",numstr.base)
              <<Keyval("comment","left-pad that is a nonzero digit of the base corrupts values on read"));
    }
    if (rightpad && BaseDigitQ(numstr.base, pad)) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numstr"
              <<Keyval("field",smallstr.field)
              <<Keyval("pad",smallstr.pad)
              <<Keyval("base",numstr.base)
              <<Keyval("comment","right-pad that is a digit of the base corrupts values on read"));
    }
    // A left pad strips from the '-' end of a negative value: SetnumMaybe(-12) into five dash-
    // padded characters stores "---12", and Getnum reads +12.
    if (numstr.issigned && leftpad && pad == '-') {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numstr"
              <<Keyval("field",smallstr.field)
              <<Keyval("pad",smallstr.pad)
              <<Keyval("comment","signed numstr cannot use the sign character as a left pad"));
    }
    // a min_len wider than the string can never be stored: the padded digits always
    // fail SetnumMaybe's length gate
    if (numstr.min_len > smallstr.length) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numstr"
              <<Keyval("field",smallstr.field)
              <<Keyval("min_len",numstr.min_len)
              <<Keyval("length",smallstr.length)
              <<Keyval("comment","numstr min_len cannot exceed the string length"));
    }
    // a signed numstr prepends the sign before min_len digits, so with
    // min_len == length every negative value fails SetnumMaybe's length gate
    if (numstr.issigned && numstr.min_len == smallstr.length) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numstr"
              <<Keyval("field",smallstr.field)
              <<Keyval("min_len",numstr.min_len)
              <<Keyval("length",smallstr.length)
              <<Keyval("comment","signed numstr min_len leaves no room for the sign"));
    }
    // SetnumMaybe pads within one pad budget below the digits.  A min_len needing more
    // pad under-pads, and a sign would overwrite the first pad character
    if (numstr.min_len > numstr_pad_budget) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numstr"
              <<Keyval("field",smallstr.field)
              <<Keyval("min_len",numstr.min_len)
              <<Keyval("pad_budget",numstr_pad_budget)
              <<Keyval("comment","numstr min_len exceeds the pad budget"));
    }
    // Base 1 is unsupported: a unary numeral needs a digit per unit of value, and SetnumMaybe
    // formats into a fixed buffer (64 digits cover a u64 in base 2) plus the pad region.
    if (!(numstr.base == 256 || numstr.base == 95 || (numstr.base >= 2 && numstr.base <= 36))) {
        algo_lib::_db.exit_code++;
        prerr("amc.bad_numstr"
              <<Keyval("field",smallstr.field)
              <<Keyval("base",numstr.base)
              <<Keyval("comment","unsupported base (must be 2..36, 95, or 256)"));
    }
}

// Generate $name_Getnum: parse the stored digit string to the numeric type, clearing
// and_ok on an invalid digit or a value outside the numtype range; empty reads as zero
void amc::tfunc_Numstr_Getnum() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FSmallstr &smallstr = *field.c_smallstr;
    amc::FNumstr &numstr = *smallstr.c_numstr;
    double str_max  = pow(numstr.base, smallstr.length)-1;
    bool str_max_may_not_fit_in_u64 = ((smallstr.length * log2(numstr.base)) > 8*sizeof(u64));

    amc::FFunc& qgetnum = amc::CreateCurFunc();
    Set(R, "$base", tempstr() << numstr.base);
    Set(R, "$bthresh", tempstr() << u32_Min(10,numstr.base));
    Ins(&R, qgetnum.comment, "Convert field to numeric value. If the value is too large");
    Ins(&R, qgetnum.comment, "for the target type, or the string is invalid, the result");
    Ins(&R, qgetnum.comment, "is undefined, and and_ok is set to false.");
    Ins(&R, qgetnum.comment, "Empty string is evaluated to zero.");
    Ins(&R, qgetnum.ret  , "$Rtype", false);
    Ins(&R, qgetnum.proto, "$name_Getnum($Parent, bool &and_ok)", false);
    Ins(&R, qgetnum.body        , "u64 val = 0;");
    Ins(&R, qgetnum.body        , "algo::strptr str = $name_Getary($pararg);");
    bool fast_path = (numstr.base == 10 && smallstr.length <= 16); // fast path for base-10 conversion
    if (numstr.issigned) {
        Ins(&R, qgetnum.body    , "bool is_neg = (str.n_elems > 0) && (str.elems[0] == '-');");
        Ins(&R, qgetnum.body    , "if (is_neg) {");
        Ins(&R, qgetnum.body    , "    str.elems++;");
        Ins(&R, qgetnum.body    , "    str.n_elems--;");
        Ins(&R, qgetnum.body    , "}");
    }
    if (fast_path) {
        Set(R, "$Fcn"
            , smallstr.length <= 4 ? "aParseNum4"
            : smallstr.length <= 8 ? "aParseNum8"
            : "aParseNum16");
        Ins(&R, qgetnum.body    , "if (elems_N(str)>0) { // empty string maps to zero");
        Ins(&R, qgetnum.body    , "    u32 ok = 1;");
        Ins(&R, qgetnum.body    , "    val = $Fcn(str, ok);");
        Ins(&R, qgetnum.body    , "    and_ok &= (ok != 0);");
        Ins(&R, qgetnum.body    , "}");
    } else {
        Ins(&R, qgetnum.body    , "for (int i = 0; i < str.n_elems; i++) {");
        Ins(&R, qgetnum.body    , "    char ch = str.elems[i];");
        if (numstr.base >= 2 && numstr.base <= 36) {
            Ins(&R, qgetnum.body, "    int digit = ch;");
            Ins(&R, qgetnum.body, "    if (ch >= '0' && ch < '0' + $bthresh) {");
            Ins(&R, qgetnum.body, "        digit -= '0';");
        }
        if (numstr.base > 10 && numstr.base <= 36) {
            Ins(&R, qgetnum.body, "    } else if (ch >= 'a' && ch < 'a' + $base-10) {");
            Ins(&R, qgetnum.body, "        digit = digit - 'a' + 10;");
            Ins(&R, qgetnum.body, "    } else if (ch >= 'A' && ch < 'A' + $base-10) {");
            Ins(&R, qgetnum.body, "        digit = digit - 'A' + 10;");
        }
        if (numstr.base >= 2 && numstr.base <= 36) {
            Ins(&R, qgetnum.body, "    } else {");
            Ins(&R, qgetnum.body, "        and_ok = false;");
            Ins(&R, qgetnum.body, "    }");
        }
        if (numstr.base == 95) {
            // ' ' is digit zero; u8 wraparound maps every char below ' ' past 94, so one
            // comparison rejects everything outside ' '..'~'
            Ins(&R, qgetnum.body, "    int digit = u8((u8)ch - (u8)' ');");
            Ins(&R, qgetnum.body, "    and_ok &= digit < $base;");
        }
        if (numstr.base == 256) {
            // plain char may be signed: a byte >= 0x80 is a large digit, not a negative one
            Ins(&R, qgetnum.body, "    int digit = u8(ch);");
        }
        if (str_max_may_not_fit_in_u64) {
            Ins(&R, qgetnum.body, "    // Check for 64-bit overflow before multiplying: val*$base + digit fits");
            Ins(&R, qgetnum.body, "    // in 64 bits exactly when val < q, or val == q and digit <= r, where");
            Ins(&R, qgetnum.body, "    // q,r split 2^64-1 by $base; the constant divisions fold at compile time");
            Ins(&R, qgetnum.body, "    and_ok &= (val < 0xffffffffffffffffULL/$base || (val == 0xffffffffffffffffULL/$base && u64(digit) <= 0xffffffffffffffffULL%$base));");
            Ins(&R, qgetnum.body, "    val = val*$base + digit;");
        } else {
            Ins(&R, qgetnum.body, "    val = val*$base + digit;");
        }
        Ins(&R, qgetnum.body    , "}");
    }

    if (numstr.issigned) {
        // check the unsigned magnitude: an i64 result check cannot see val > i64max (the
        // cast wraps), and the negative bound is one larger
        if (str_max >= numstr.nummax) {
            Ins(&R, qgetnum.body    , "and_ok &= val <= u64($nummax) + u64(is_neg);");// check for overflow
        }
        Ins(&R, qgetnum.body    , "i64 ret = is_neg ? -val : val;");
        Ins(&R, qgetnum.body    , "return $Rtype(ret);");
    } else {
        // for a u64 numtype the in-loop 64-bit overflow check is the range check
        if ((str_max >= numstr.nummax) && numstr.nummax < 0xffffffffffffffffULL) {
            Ins(&R, qgetnum.body    , "and_ok &= val <= $nummax;");// check for overflow
        }
        Ins(&R, qgetnum.body    , "return $Rtype(val);");
    }
}


// Generate $name_GetnumDflt: read the stored value through Getnum, returning DFLT
// when the string does not parse
void amc::tfunc_Numstr_GetnumDflt() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FSmallstr &smallstr = *field.c_smallstr;
    amc::FNumstr &numstr = *smallstr.c_numstr;

    amc::FFunc& getnumdflt = amc::CreateCurFunc();
    Set(R, "$base", tempstr() << numstr.base);
    Set(R, "$bthresh", tempstr() << u32_Min(10,numstr.base));
    Ins(&R, getnumdflt.comment, "Convert field to numeric value. If the value is too large");
    Ins(&R, getnumdflt.comment, "for the target type, or the string is invalid, return default value.");
    Ins(&R, getnumdflt.comment, "Empty string is evaluated to zero.");
    Ins(&R, getnumdflt.ret  , "$Rtype", false);
    Ins(&R, getnumdflt.proto, "$name_GetnumDflt($Parent, $Rtype dflt)", false);
    Ins(&R, getnumdflt.body , "bool ok = true;");
    Ins(&R, getnumdflt.body , "$Rtype result = $name_Getnum($pararg, ok);");
    Ins(&R, getnumdflt.body , "return ok ? result : dflt;");
}


// Generate $name_Geti64: read the stored value as an i64, failing a value above
// i64max instead of wrapping it negative
void amc::tfunc_Numstr_Geti64() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FSmallstr &smallstr = *field.c_smallstr;
    amc::FNumstr &numstr = *smallstr.c_numstr;

    amc::FFunc& geti64 = amc::CreateCurFunc();
    Set(R, "$base", tempstr() << numstr.base);
    Ins(&R, geti64.comment, "Convert field to numeric value. If the value is too large");
    Ins(&R, geti64.comment, "for the target type, or the string is invalid, throw an exception.");
    Ins(&R, geti64.comment, "Empty string is evaluated to zero.");
    Ins(&R, geti64.ret  , "i64", false);
    Ins(&R, geti64.proto, "$name_Geti64($Parent, bool &out_ok)", false);
    Ins(&R, geti64.body , "out_ok = true;");
    // a u64 numtype holds values above i64max, which the plain cast wraps negative, so
    // they must fail
    if (!numstr.issigned && numstr.nummax > 0x7fffffffffffffffULL) {
        Ins(&R, geti64.body , "$Rtype num = $name_Getnum($pararg, out_ok);");
        Ins(&R, geti64.body , "out_ok &= num <= 0x7fffffffffffffffULL;");
        Ins(&R, geti64.body , "return i64(num);");
    } else {
        Ins(&R, geti64.body , "i64 result = $name_Getnum($pararg, out_ok);");
        Ins(&R, geti64.body , "return result;");
    }
}

// Generate $name_SetnumMaybe: format the number into the string through an auxiliary
// buffer, refusing a value outside the numtype range or digits that do not fit the
// string, and leaving the stored string unchanged
void amc::tfunc_Numstr_SetnumMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FSmallstr &smallstr = *field.c_smallstr;
    amc::FNumstr &numstr = *smallstr.c_numstr;

    amc::FFunc& setnum = amc::CreateCurFunc();
    Set(R, "$base", tempstr() << numstr.base);
    Set(R, "$budget", tempstr() << numstr_pad_budget);
    Set(R, "$bufsize", tempstr() << 2*numstr_pad_budget);
    Ins(&R, setnum.comment, "Set string to number specified in RHS performing base-$base conversion.");
    Ins(&R, setnum.comment, "If the number is out of range for the numeric type,");
    Ins(&R, setnum.comment, "or too large for the string, return false.");
    Ins(&R, setnum.ret  , "bool", false);
    Ins(&R, setnum.proto, "$name_SetnumMaybe($Parent, i64 rhs)", false);
    // A value outside the numtype range must fail: the base-10 fast path wraps rhs mod 2^32 in a
    // u32 FmtBuf before the length gate.  An i64 numtype needs no check; u64 needs rhs>=0.
    tempstr inrange_expr;
    if (numstr.issigned) {
        if (numstr.nummax < 0x7fffffffffffffffULL) {
            inrange_expr << "rhs >= $nummin && rhs <= $nummax";
        }
    } else {
        inrange_expr << "rhs >= 0";
        if (numstr.nummax < 0xffffffffffffffffULL) {
            inrange_expr << " && rhs <= $nummax";
        }
    }
    bool gated = ch_N(inrange_expr) > 0;
    // the conversion, built separately so the range gate can wrap it: an out-of-range
    // rhs then converts nothing
    cstring conv;
    Ins(&R, conv        , "char buf[$bufsize];");
    if (numstr.issigned) {
        // negate after widening to u64: -rhs in i64 is undefined for i64min
        Ins(&R, conv    , "u64 val = (rhs < 0 ? 0 - u64(rhs) : u64(rhs));");
    } else {
        Ins(&R, conv    , "u64 val = rhs;");
    }

    if ((numstr.base == 10) && ((numstr.numtype == "u16") || (numstr.numtype == "i16"))) {
        Ins(&R, conv    , "int charpos = $budget;");
        Ins(&R, conv    , "int length = algo::u16_FmtBuf(val, (u8*)buf + charpos);");
    } else if ((numstr.base == 10) && ((numstr.numtype == "u32") || (numstr.numtype == "i32"))) {
        Ins(&R, conv    , "int charpos = $budget;");
        Ins(&R, conv    , "int length = algo::u32_FmtBuf(val, (u8*)buf + charpos);");
    } else if ((numstr.base == 10) && ((numstr.numtype == "u64") || (numstr.numtype == "i64"))) {
        Ins(&R, conv    , "int charpos = $budget;");
        Ins(&R, conv    , "int length = algo::u64_FmtBuf(val, (u8*)buf + charpos);");
    } else {
        Ins(&R, conv    , "int charpos = sizeof(buf);");
        Ins(&R, conv    , "do {");
        Ins(&R, conv    , "    u32 rem = u32(val % $base);");
        Ins(&R, conv    , "    val = val / $base;");
        Ins(&R, conv    , "    char ch;");
        if (numstr.base == 256) {
            Ins(&R, conv, "    ch = char(rem);");
        } else if (numstr.base <= 10) {
            Ins(&R, conv, "    ch = char('0'+rem);");
        } else if (numstr.base > 10 && numstr.base <= 36) {
            Ins(&R, conv, "    ch = rem < 10 ? char('0' + rem) : char('A' + rem - 10);");
        } else {
            Ins(&R, conv, "    ch = char(rem + ' ');");
        }
        Ins(&R, conv    , "    buf[--charpos] = ch;");
        Ins(&R, conv    , "} while (val != 0);");
        Ins(&R, conv    , "int length = sizeof(buf) - charpos;");
    }
    Set(R, "$minlength", tempstr() << numstr.min_len);
    // the do-while above writes at least one character
    if (numstr.min_len > 1) {
        // the pad is the base's zero digit, so the padded string parses back to the same
        // value: '0' is digit 16 in base 95 and 48 in base 256
        Set(R, "$zerodigit", numstr.base == 256 ? "'\\0'" : numstr.base == 95 ? "' '" : "'0'");
        Ins(&R, conv        , "//pad string with zero digits up to min_length");
        Ins(&R, conv        , "while (charpos > 0 && length < $minlength) {");
        Ins(&R, conv        , "    buf[--charpos] = $zerodigit;");
        Ins(&R, conv        , "    ++length;");
        Ins(&R, conv        , "}");
    }
    // the sign goes in front of the digits, pad zeros included, so the string parses
    // back to the same value
    if (numstr.issigned) {
        Ins(&R, conv    , "if (rhs < 0) {");
        Ins(&R, conv    , "    if (charpos > 0) {");
        Ins(&R, conv    , "        --charpos;");
        Ins(&R, conv    , "        ++length;");
        Ins(&R, conv    , "    }");
        Ins(&R, conv    , "    buf[charpos] = '-';");
        Ins(&R, conv    , "}");
    }
    Set(R, "$retdecl", gated ? "retval" : "bool retval");
    Ins(&R, conv        , "$retdecl = length <= $max_length;");
    Ins(&R, conv        , "if (retval) {");
    Ins(&R, conv        , "    $name_SetStrptr($pararg, algo::strptr(buf + charpos, length));");
    Ins(&R, conv        , "}");
    if (gated) {
        Ins(&R, setnum.body, "bool retval = false;");
        Ins(&R, setnum.body, tempstr() << "if (" << inrange_expr << ") {");
    }
    setnum.body << conv;// emission re-indents the body from its brace structure
    if (gated) {
        Ins(&R, setnum.body, "}");
    }
    Ins(&R, setnum.body, "return retval;");
}


// Generate $ns::ForAllStrings: each numstr field appends a block that fills a
// descriptor (accessor pointers, shape facts) and calls the test function on it
void amc::tfunc_Numstr_ForAllStrings() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FSmallstr &smallstr = *field.c_smallstr;
    amc::FNumstr &numstr = *smallstr.c_numstr;
    Set(R, "$min_length", tempstr() << numstr.min_len);
    amc::FFunc& forallstr = amc::ind_func_GetOrCreate(Subst(R,"$ns...ForAllStrings"));
    Set(R, "$issigned", numstr.issigned ? "true" : "false");
    Set(R, "$Strtype", tempstr() << "\"" << smallstr.strtype << "\"");

    if (!ch_N(forallstr.proto)) {
        Ins(&R, forallstr.comment, "Test string conversion");
        Ins(&R, forallstr.ret   , "void", false);
        Ins(&R, forallstr.proto , "ForAllStrings(void (*fcn)(algo::StringDesc&) )", false);
        Ins(&R, forallstr.body  , "algo::StringDesc desc;");
        forallstr.glob = true;
    }
    Ins(&R, forallstr.body      , "// fill out descriptor for numstr:$field");

    Ins(&R, forallstr.body      , "{");
    Ins(&R, forallstr.body      , "    desc.Geti64      = "
        "Geti64Fcn(static_cast<i64(*)($Partype&,bool&)>($name_Geti64));");
    Ins(&R, forallstr.body      , "    desc.SetnumMaybe = "
        "SetnumFcn(static_cast<bool(*)($Partype&,i64)>($name_SetnumMaybe));");
    Ins(&R, forallstr.body      , "    desc.Init        = "
        "InitFcn(static_cast<void(*)($Partype&)>($name_Init));");
    Ins(&R, forallstr.body      , "    desc.Getary      = "
        "GetaryFcn(static_cast<algo::aryptr<char>(*)(const $Partype&)>($name_Getary));");
    Ins(&R, forallstr.body      , "    desc.smallstr    = \"$field\";");
    Ins(&R, forallstr.body      , "    desc.strtype     = $Strtype;");
    Ins(&R, forallstr.body      , "    desc.pad         = $pad;");
    Ins(&R, forallstr.body      , "    desc.base        = $base;");
    Ins(&R, forallstr.body      , "    desc.issigned    = $issigned;");
    Ins(&R, forallstr.body      , "    desc.min_length  = $min_length;");
    Ins(&R, forallstr.body      , "    desc.max_length  = $max_length;");
    Ins(&R, forallstr.body      , "    desc.numtype_max = $nummax;");
    Ins(&R, forallstr.body      , "    desc.numtype_min = $nummin;");
    Ins(&R, forallstr.body      , "    fcn(desc); // call test function");
    Ins(&R, forallstr.body      , "}");
}

// -----------------------------------------------------------------------------

// TYPE is the return type; VALTYPE the temporary type for calculations; ISSIGNED
// says TYPE supports negative numbers; MAXVAL is the maximum value of TYPE;
// CHECK_OVERFLOW is true if VALTYPE cannot represent MAXVAL*10+9, so overflow needs
// an extra check
static void GenParseNum(strptr type, strptr valtype, bool issigned, strptr maxval, bool check_overflow, int maxdig) {
    algo_lib::Replscope R;
    Set(R, "$type", type);
    Set(R, "$valtype", valtype);
    Set(R, "$maxval", maxval);
    // the two's-complement negative range is one larger: for a negative sign allow
    // magnitude up to MAX+1 so INT_MIN is reachable
    Set(R, "$cap", issigned ? "($maxval + $valtype(neg))" : "$maxval");
    Set(R, "$maxdig", tempstr()<<maxdig);
    amc::FFunc *_func = amc::ind_func_Find(Subst(R,"$type..ReadStrptrMaybe"));
    vrfy(_func,tempstr()<<"amc: function "<<Subst(R,"$type..ReadStrptrMaybe")<<" not found, make sure cfmt:$type.String exists");
    amc::FFunc& func = *_func;
    func.extrn=false;
    Ins(&R, func.comment, "Attempt to parse $type from in_str");
    Ins(&R, func.comment, "Leading whitespace is silently skipped");
    Ins(&R, func.comment, "Return success value; if false, PARENT is unchanged");
    Ins(&R, func.comment, "An empty string parses as 0; a whitespace-only string fails");
    Ins(&R, func.comment, "Number may be prefixed with + or - (with no space after); a sign alone parses as 0");
    Ins(&R, func.comment, "A sign is followed by decimal digits alone: -0x5 parses as 0, the x5 being trailing text");
    Ins(&R, func.comment, "Parsing stops at the first non-digit character; trailing text is silently ignored");
    Ins(&R, func.comment, "A decimal value outside the type's range fails, as does a nonzero negative one for an unsigned type");
    Ins(&R, func.comment, "Supported bases: 10, 16 (if string starts with 0x or 0X)");
    Ins(&R, func.comment, "For hex numbers, there is no overflow (just take last N digits that fit the type)");

    Ins(&R, func.body, "int index = 0;");
    Ins(&R, func.body, "bool neg=false;");
    Ins(&R, func.body, "bool hex=false;");
    Ins(&R, func.body, "$valtype num=0;");
    Ins(&R, func.body, "char c;");
    Ins(&R, func.body, "while (index < in_str.n_elems && algo_lib::WhiteCharQ(in_str.elems[index])) {");
    Ins(&R, func.body, "    index++;");
    Ins(&R, func.body, "}");
    Ins(&R, func.body, "if (index < in_str.n_elems) {");
    Ins(&R, func.body, "    c = in_str.elems[index];");
    Ins(&R, func.body, "    index++;");
    Ins(&R, func.body, "    if (c=='+') {");
    Ins(&R, func.body, "    } else if (c=='-') {");
    Ins(&R, func.body, "        neg=true;");
    Ins(&R, func.body, "    } else if (algo_lib::DigitCharQ(c)) {");
    Ins(&R, func.body, "        num = c-'0';");
    Ins(&R, func.body, "        if (num==0 && index < in_str.n_elems) {");
    Ins(&R, func.body, "            c = in_str.elems[index];");
    Ins(&R, func.body, "            if (c == 'x' || c == 'X') {");
    Ins(&R, func.body, "                hex=true;");
    Ins(&R, func.body, "                index++;");
    Ins(&R, func.body, "            }");
    Ins(&R, func.body, "        }");
    Ins(&R, func.body, "    } else {");
    Ins(&R, func.body, "        retval=false;");// bad char
    Ins(&R, func.body, "    }");
    Ins(&R, func.body, "} else {");
    Ins(&R, func.body, "    retval= index == 0;");
    Ins(&R, func.body, "}");
    Ins(&R, func.body, "if (hex) {");
    Ins(&R, func.body, "    if (index == in_str.n_elems) {");
    Ins(&R, func.body, "        retval=false;");
    Ins(&R, func.body, "    }");
    Ins(&R, func.body, "    for (; index < in_str.n_elems; index++) {");
    Ins(&R, func.body, "        c = in_str.elems[index];");
    Ins(&R, func.body, "        u8 val;");
    Ins(&R, func.body, "        if (!algo::ParseHex1(c, val)) {");
    Ins(&R, func.body, "            break;");
    Ins(&R, func.body, "        }");
    Ins(&R, func.body, "        num = num*16 + val;");
    Ins(&R, func.body, "    }");
    Ins(&R, func.body, "} else {");
    Ins(&R, func.body, "    // leading zeros carry no magnitude: skip them so the digit window that");
    Ins(&R, func.body, "    // bounds overflow detection counts significant digits only");
    Ins(&R, func.body, "    while (num == 0 && index < in_str.n_elems && in_str.elems[index] == '0') {");
    Ins(&R, func.body, "        index++;");
    Ins(&R, func.body, "    }");
    Ins(&R, func.body, "    int lim = u32_Min(index + $maxdig - (num != 0 ? 1 : 0), in_str.n_elems); // count the digit already in num");
    Ins(&R, func.body, "    for (; index < lim; index++) {");
    Ins(&R, func.body, "        c = in_str.elems[index];");
    Ins(&R, func.body, "        if (!algo_lib::DigitCharQ(c)) {");
    Ins(&R, func.body, "            break;");
    Ins(&R, func.body, "        }");
    Ins(&R, func.body, "        num = num*10 + (c-'0');");
    Ins(&R, func.body, "    }");
    if (check_overflow) {
        Ins(&R, func.body, "// 2nd batch of digits");
        Ins(&R, func.body, "if (index < in_str.n_elems) {");
        Ins(&R, func.body, "    lim = u32_Min(index+$maxdig, in_str.n_elems);");
        Ins(&R, func.body, "    $valtype num2 = 0;");
        Ins(&R, func.body, "    $valtype div = 1;");
        Ins(&R, func.body, "    for (; index < lim; index++) {");
        Ins(&R, func.body, "        c = in_str.elems[index];");
        Ins(&R, func.body, "        if (!algo_lib::DigitCharQ(c)) {");
        Ins(&R, func.body, "            break;");
        Ins(&R, func.body, "        }");
        Ins(&R, func.body, "        num2 = num2*10 + (c-'0');");
        Ins(&R, func.body, "        div = div*10;");
        Ins(&R, func.body, "    }");
        Ins(&R, func.body, "    // out of range: num > cap/div alone misses the boundary batch, where");
        Ins(&R, func.body, "    // num == cap/div but the second batch pushes past cap");
        Ins(&R, func.body, "    $valtype cap = $cap;");
        Ins(&R, func.body, "    if (num > cap/div || (num == cap/div && num2 > cap - num*div)) {");
        Ins(&R, func.body, "        retval = false;");
        Ins(&R, func.body, "    } else {");
        Ins(&R, func.body, "        num = num*div + num2;");
        Ins(&R, func.body, "    }");
        Ins(&R, func.body, "}");
    } else {
        Ins(&R, func.body, "if (num > $cap) {");
        Ins(&R, func.body, "    retval = false;");
        Ins(&R, func.body, "}");
    }
    Ins(&R, func.body, "}");
    if (issigned) {
        Ins(&R, func.body, "if (neg) {");
        Ins(&R, func.body, "    num = -num;");
        Ins(&R, func.body, "}");
    } else {
        Ins(&R, func.body, "if (neg && num != 0) {");
        Ins(&R, func.body, "    retval = false;");
        Ins(&R, func.body, "}");
    }
    Ins(&R, func.body, "if (retval) {");
    Ins(&R, func.body, "    parent = num;");
    Ins(&R, func.body, "} else {");
    Ins(&R, func.body, "    algo_lib::AppendErrtext(\"comment\", \"$type_ReadStrptrMaybe: bad number\");");
    Ins(&R, func.body, "    algo_lib::AppendErrtext(\"value\",in_str);");
    Ins(&R, func.body, "}");
}

void amc::gen_parsenum() {
    GenParseNum("i8", "u32", true, "0x7f", false, 4);
    GenParseNum("u8", "u32", false, "0xff", false, 4);

    GenParseNum("i16", "u32", true, "0x7fff", false, 6);
    GenParseNum("u16", "u32", false, "0xffff", false, 6);

    GenParseNum("i32", "u64", true, "0x7fffffff", false, 12);
    GenParseNum("u32", "u64", false, "0xffffffff", false, 12);

    GenParseNum("i64", "u64", true, "0x7fffffffffffffffULL", true, 14);
    GenParseNum("u64", "u64", false, "0xffffffffffffffffULL", true, 14);

    GenParseNum("u128", "u128", false, "((u128(0xffffffffffffffffULL) << 64) | 0xffffffffffffffffULL)", true, 25);
}
