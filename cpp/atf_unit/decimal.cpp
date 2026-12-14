// Copyright (C) 2026 AlgoX2 Corp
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
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Source: cpp/atf_unit/decimal.cpp
//

#include "include/algo.h"
#include "include/atf_unit.h"

// --------------------------------------------------------------------------------

static void TestDecimalReadPrint(strptr str, i64 mantissa, i32 exponent) {
    verblog(str);
    {
        algo::Decimal result;
        vrfy_(Decimal_ReadStrptrMaybe(result,str));
        vrfyeq_(result.mantissa,mantissa);
        vrfyeq_(result.exponent,exponent);
    }
    {
        algo::Decimal value(exponent,mantissa);
        cstring result;
        Decimal_Print(value,result);
        vrfyeq_(result,str);
    }
}

static void TestDecimalGetSetDouble(strptr str, i64 mantissa, i32 exponent) {
    verblog(str);
    {
        algo::Decimal value(exponent,mantissa);
        double f = Decimal_GetDouble(value);
        tempstr result;
        double f0(0);
        double_ReadStrptrMaybe(f0,str);
        double e = algo::Abs(f0) * 1e-15;
        double delta = algo::Abs(f-f0);
        //prlog(e);
        //prlog(delta)
        vrfy_(algo::Abs(delta) <= e);
    }
    {
        double f(0);
        double_ReadStrptrMaybe(f,str);
        algo::Decimal d;
        Decimal_SetDouble(d,f);
        //prlog(d.mantissa<<"e"<<d.exponent);
        while (d.exponent > exponent) {
            d.mantissa += d.mantissa<0 ? -5 : 5;
            ++exponent;
        }
        while (d.exponent < exponent) {
            d.mantissa += d.mantissa<0 ? -5 : 5;
            d.mantissa /= 10;
            ++d.exponent;
        }
        vrfyeq_(d.mantissa,mantissa);
    }
}

void atf_unit::unittest_algo_lib_Decimal() {
    TestDecimalReadPrint("0",0,0);
    TestDecimalReadPrint("1",1,0);
    TestDecimalReadPrint("-1",-1,0);
    TestDecimalReadPrint("10",1,1);
    TestDecimalReadPrint("100",1,2);
    TestDecimalReadPrint("1000",1,3);
    TestDecimalReadPrint("-10",-1,1);
    TestDecimalReadPrint("-100",-1,2);
    TestDecimalReadPrint("-1000",-1,3);
    TestDecimalReadPrint("0.1",1,-1);
    TestDecimalReadPrint("0.01",1,-2);
    TestDecimalReadPrint("0.001",1,-3);
    TestDecimalReadPrint("-0.1",-1,-1);
    TestDecimalReadPrint("-0.01",-1,-2);
    TestDecimalReadPrint("-0.001",-1,-3);
    // max i64 mantissa
    TestDecimalReadPrint("-9223372036854775808000000000000000000000000000000000000000000000000000000000000000",-9223372036854775807-1,63);
    TestDecimalReadPrint("-0.000000000000000000000000000000000000000000009223372036854775808",-9223372036854775807-1,-63);
    TestDecimalReadPrint("9223372036854775807000000000000000000000000000000000000000000000000000000000000000",9223372036854775807,63);
    TestDecimalReadPrint("0.000000000000000000000000000000000000000000009223372036854775807",9223372036854775807,-63);

    TestDecimalGetSetDouble("0",0,0);
    TestDecimalGetSetDouble("1",1,0);
    TestDecimalGetSetDouble("-1",-1,0);
    TestDecimalGetSetDouble("10",1,1);
    TestDecimalGetSetDouble("100",1,2);
    TestDecimalGetSetDouble("1000",1,3);
    TestDecimalGetSetDouble("-10",-1,1);
    TestDecimalGetSetDouble("-100",-1,2);
    TestDecimalGetSetDouble("-1000",-1,3);
    TestDecimalGetSetDouble("0.1",1,-1);
    TestDecimalGetSetDouble("0.01",1,-2);
    TestDecimalGetSetDouble("0.001",1,-3);
    TestDecimalGetSetDouble("-0.1",-1,-1);
    TestDecimalGetSetDouble("-0.01",-1,-2);
    TestDecimalGetSetDouble("-0.001",-1,-3);
    // double guarantees print loop of 15 exact decimal digits
    TestDecimalGetSetDouble("-123456789012345000000000000000000000000000000000000000000000000000000000000000",-123456789012345,63);
    TestDecimalGetSetDouble("-0.000000000000000000000000000000000000000000000000123456789012345",-123456789012345,-63);
    TestDecimalGetSetDouble("123456789012345000000000000000000000000000000000000000000000000000000000000000",123456789012345,63);
    TestDecimalGetSetDouble("0.000000000000000000000000000000000000000000000000123456789012345",123456789012345,-63);
}

// Read TEXT at SCALE and at most MAXDIGIT digits with ReadScaledMaybe, and return the
// unscaled value, or "refused".
static tempstr ScaledText(algo::strptr text, i32 scale, i32 maxdigit) {
    i128 unscaled = 0;
    tempstr ret;
    if (algo::ReadScaledMaybe(text, scale, maxdigit, unscaled)) {
        algo::PrintScaled(unscaled, 0, ret);
    } else {
        ret << "refused";
    }
    return ret;
}

// Print UNSCALED at SCALE with PrintScaled.
static tempstr PrintText(i128 unscaled, i32 scale) {
    tempstr ret;
    algo::PrintScaled(unscaled, scale, ret);
    return ret;
}

// Write VALUE in N big-endian bytes and read it back; return the bytes in hex and the
// value read, or "refused".
static tempstr BEIntText(i128 value, i64 n) {
    algo::ByteAry bytes;
    algo::EncodeBEIntN(bytes, value, n);
    algo::memptr buf = ary_Getary(bytes);
    i128 back = 0;
    tempstr ret;
    ind_beg(algo::ByteAry_ary_curs, b, bytes) {
        ret << "0123456789abcdef"[b >> 4] << "0123456789abcdef"[b & 15];
    }ind_end;
    ret << " ";
    if (algo::DecodeBEIntN(buf, n, back)) {
        algo::PrintScaled(back, 0, ret);
    } else {
        ret << "refused";
    }
    return ret;
}

// Check ReadScaledMaybe, PrintScaled, DecodeBEIntN, EncodeBEIntN and SignedByteWidth
// against a table of accepted and refused inputs.
// 1. Check that a number reads at a scale, that a leading zero is no digit of the value,
//    and that a lost digit, an exponent, more than 38 digits or than the precision, and an
//    empty text are refused.
// 2. Check that PrintScaled places the point and pads a fraction with zeros.
// 3. Check that SignedByteWidth gives the fewest bytes at each sign boundary.
// 4. Check that a value round-trips in its fewest bytes and sign-extended to 20 bytes.
// 5. Check that 17 bytes of a value wider than 128 bits, and a zero length, are refused
//    and leave the buffer.
void atf_unit::unittest_algo_lib_ScaledInt() {
    TESTCMP(ScaledText("-12.34", 2, 18), "-1234");
    TESTCMP(ScaledText("7", 2, 18), "700");
    TESTCMP(ScaledText("0.05", 2, 18), "5");
    TESTCMP(ScaledText("1.50", 1, 18), "15");
    TESTCMP(ScaledText("0", 30, 18), "0");
    TESTCMP(ScaledText("0.123456789012345678", 18, 18), "123456789012345678");
    TESTCMP(ScaledText("00012", 0, 2), "12");
    TESTCMP(ScaledText("1.234", 2, 18), "refused");
    TESTCMP(ScaledText("1e3", 0, 18), "refused");
    TESTCMP(ScaledText("1.2.3", 0, 18), "refused");
    TESTCMP(ScaledText("1234567890123456789", 0, 18), "refused");
    TESTCMP(ScaledText("123456789012345678", 0, 18), "123456789012345678");
    TESTCMP(ScaledText("-99999999999999999999999999999999999999", 0, 38), "-99999999999999999999999999999999999999");
    TESTCMP(ScaledText("999999999999999999999999999999999999999", 0, 40), "refused");
    TESTCMP(ScaledText("1", 18, 18), "refused");
    TESTCMP(ScaledText("1", 39, 40), "refused");
    TESTCMP(ScaledText("", 0, 18), "refused");
    TESTCMP(ScaledText("-", 0, 18), "refused");
    TESTCMP(ScaledText("9.99", 2, 3), "999");
    TESTCMP(ScaledText("10.00", 2, 3), "refused");
    TESTCMP(PrintText(-1234, 2), "-12.34");
    TESTCMP(PrintText(5, 3), "0.005");
    TESTCMP(PrintText(0, 2), "0.00");
    TESTCMP(PrintText(700, 0), "700");
    TESTCMP(algo::SignedByteWidth(0), 1);
    TESTCMP(algo::SignedByteWidth(127), 1);
    TESTCMP(algo::SignedByteWidth(128), 2);
    TESTCMP(algo::SignedByteWidth(-128), 1);
    TESTCMP(algo::SignedByteWidth(-129), 2);
    TESTCMP(algo::SignedByteWidth(INT64_MIN), 8);
    TESTCMP(algo::SignedByteWidth(i128(INT64_MAX) + 1), 9);
    TESTCMP(algo::SignedByteWidth(i128(u128(1) << 127)), 16);
    TESTCMP(BEIntText(-1234, 2), "fb2e -1234");
    TESTCMP(BEIntText(-1234, 20), "fffffffffffffffffffffffffffffffffffffb2e -1234");
    TESTCMP(BEIntText(i128(INT64_MAX) + 1, 9), "008000000000000000 9223372036854775808");
    algo::ByteAry wide;
    algo::EncodeBEIntN(wide, 1, 17);
    wide.ary_elems[0] = 1;
    algo::memptr buf = ary_Getary(wide);
    i128 value = 0;
    TESTCMP(algo::DecodeBEIntN(buf, 17, value), false);
    TESTCMP(elems_N(buf), 17);
    TESTCMP(algo::DecodeBEIntN(buf, 0, value), false);
}
