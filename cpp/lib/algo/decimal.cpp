// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/decimal.cpp
//

#include "include/algo.h"

// Normalize decimal, so mantissa does not contain tail 0
void algo::Decimal_Normalize(algo::Decimal &parent) {
    while (parent.exponent<63 && parent.mantissa && parent.mantissa % 10 == 0) {
        parent.mantissa /= 10;
        ++parent.exponent;
    }
    if (!parent.mantissa) {
        parent.exponent = 0;
    }
}

// Try parse Decimal [+-][0-9]*[.][0-9]*
// Stop after first non-conforming char, error if no digit has been met.
bool algo::TryParseDecimal(algo::StringIter &iter, algo::Decimal &result) {
    bool ret(true);
    algo::Decimal value;
    bool negate(false);
    bool fraction(false);
    int &index = iter.index;
    enum {ws, digits, end} state(ws);
    bool done(false);
    bool digit(false);
    while  (!done && index<elems_N(iter.expr)) {
        char c = iter.expr[index];
        switch (state) {
        case end:
            done = true;
            break;
        case ws:
            if (c=='-') {
                negate = true;
                state = digits;
                ++index;
            } else if (c== '+') {
                state = digits;
                ++index;
            } else if (c== '.') {
                fraction = true;
                state = digits;
                ++index;
            } else if (algo_lib::DigitCharQ(c)) {
                state = digits;
            } else if (algo_lib::WhiteCharQ(c)) {
                ++index;
            } else {
                ret = false;
                state = end;
            }
            break;
        case digits:
            if (c== '.') {
                if (!fraction) {
                    fraction = true;
                    ++index;
                } else {
                    state = end;
                }
            } else if (algo_lib::DigitCharQ(c)) {
                digit = true;
                if (value.mantissa < INT64_MIN/10 || value.mantissa > INT64_MAX/10) {
                    value.exponent += 1-fraction;
                } else {
                    c -= '0';
                    value.mantissa *= 10;
                    value.mantissa += negate ? -c : c;
                    value.exponent -= fraction;
                }
                ++index;
            } else {
                ret = digit;
                state = end;
            }
            break;
        }
    }
    if (ret) {
        Decimal_Normalize(value);
        result = value;
    }
    return ret;
}

// Print Decimal PARENT to STR: the mantissa scaled by its exponent (PrintScaled), with the
// exponent's zeros after it when the exponent is positive.
void algo::Decimal_Print(algo::Decimal parent, algo::cstring &str) {
    PrintScaled(i128(parent.mantissa), i32_Max(-parent.exponent, 0), str);
    char_PrintNTimes('0', str, i32_Max(parent.exponent, 0));
}

// Read Decimal from string
bool algo::Decimal_ReadStrptrMaybe(algo::Decimal &parent, algo::strptr in_str) {
    algo::StringIter iter(in_str);
    return TryParseDecimal(iter,parent);
}

// Read TEXT, a decimal number ([-]digits[.digits]), as UNSCALED times 10^-SCALE, and
// return whether it reads whole: a digit past SCALE other than a trailing zero, no digit,
// a character the number does not take, a SCALE outside [0,MAX_SCALED_DIGIT], or an
// unscaled value of more than MAXDIGIT significant digits (or MAX_SCALED_DIGIT) refuses,
// so no digit is lost.  MAXDIGIT is the precision of a decimal type; a leading zero is no
// digit of the value.
bool algo::ReadScaledMaybe(algo::strptr text, i32 scale, i32 maxdigit, i128 &unscaled) {
    i32 limit = i32_Min(maxdigit, algo::MAX_SCALED_DIGIT);
    bool neg = elems_N(text) > 0 && text[0] == '-';
    bool ok = scale >= 0 && scale <= algo::MAX_SCALED_DIGIT;
    u128 mag = 0;
    i64 nsig = 0;
    i64 ndigit = 0;
    i64 nfrac = -1;
    for (int i = neg; i < elems_N(text) && ok; i++) {
        char c = text[i];
        bool point = c == '.' && nfrac < 0;
        ok = point || algo_lib::DigitCharQ(c);
        nfrac = point ? 0 : nfrac + (nfrac >= 0);
        bool take = ok && !point && nfrac <= scale;
        ok = ok && (point || take || c == '0');
        ndigit += ok && !point;
        mag = take ? mag * 10 + u128(c - '0') : mag;
        nsig += take && (nsig > 0 || c != '0');
        ok = ok && nsig <= limit;
    }
    for (i64 i = i64_Max(nfrac, 0); i < scale && ok; i++) {
        mag *= 10;
        nsig += nsig > 0;
        ok = nsig <= limit;
    }
    ok = ok && ndigit >= 1;
    if (ok) {
        unscaled = neg ? -i128(mag) : i128(mag);
    }
    return ok;
}

// Print UNSCALED times 10^-SCALE to OUT as a decimal number: SCALE digits after the point
// and at least one before it, and no point when SCALE is 0 or less.  ReadScaledMaybe reads
// the text back for a SCALE of 0 to MAX_SCALED_DIGIT; Decimal_Print prints every algo::Decimal
// through it.
void algo::PrintScaled(i128 unscaled, i32 scale, algo::cstring &out) {
    u128 mag = unscaled < 0 ? u128(0) - u128(unscaled) : u128(unscaled);
    // a u128 has at most 39 digits, written last first
    char digit[40];
    int n = 0;
    do {
        digit[n++] = char('0' + int(mag % 10));
        mag /= 10;
    } while (mag != 0);
    if (unscaled < 0) {
        out << '-';
    }
    if (n <= scale) {
        out << "0.";
        char_PrintNTimes('0', out, scale - n);
    }
    for (int i = n - 1; i >= 0; i--) {
        out << digit[i];
        if (i == scale && i > 0) {
            out << '.';
        }
    }
}

// Convert Decimal PARENT to double by printing it and parsing the text back, so the parser is
// the one definition of what a decimal means, and libm's pow plays no part.
double algo::Decimal_GetDouble(algo::Decimal parent) {
    tempstr str;
    Decimal_Print(parent,str);
    double ret(0);
    double_ReadStrptrMaybe(ret,str);
    return ret;
}

// Convert double to Decimal
void algo::Decimal_SetDouble(algo::Decimal &parent, double value) {
    // need a better way
    tempstr temp;
    char buf[30];
    int len = snprintf(buf,sizeof buf - 1,"%.17g",value);
    algo::StringIter it(strptr(buf,len));
    i32 exponent(0);
    TryParseDecimal(it,parent) && SkipChar(it,'e') && TryParseI32(it,exponent);
    parent.exponent += exponent;
}
