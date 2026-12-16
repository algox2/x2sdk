// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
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
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Source: cpp/atf_unit/algo_lib.cpp
//

#include "include/atf_unit.h"
#include "include/lib_http.h"
#include <algorithm>
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/resource.h>
#ifndef WIN32
#include <unistd.h>
#endif
#ifdef __linux__
#include <sched.h>
#include <sys/prctl.h>
#endif


void atf_unit::unittest_algo_lib_PopCnt1() {
    vrfy_(algo::u32_Count1s(u32(0)) == 0);
    u32 N = sizeof(u32) * 8;
    rep_(i,int(N-1)) {
        vrfy_(algo::u32_Count1s(   u32(1) << i    ) == u32(1  ));
        vrfy_(algo::u32_Count1s(~( u32(1) << i   )) ==     N-1);
        vrfy_(algo::u32_Count1s(  (u32(1) << i)-1 ) == u32(i  ));
        vrfy_(algo::u32_Count1s(~((u32(1) << i)-1)) ==     N-i);
    }
}

void atf_unit::unittest_algo_lib_PopCnt2() {
    vrfy_(algo::u32_Count1s(u32(0)) == 0);
    u32 N = sizeof(u64) * 8;
    rep_(i,int(N-1)) {
        vrfy_(algo::u64_Count1s(   u64(1) << i    ) == u32(1  ));
        vrfy_(algo::u64_Count1s(~( u64(1) << i   )) ==     N-1);
        vrfy_(algo::u64_Count1s(  (u64(1) << i)-1 ) == u32(i  ));
        vrfy_(algo::u64_Count1s(~((u64(1) << i)-1)) ==     N-i);
    }
}

struct RandomTypeName { // ignore:struct_in_src
    char c[18];
    RandomTypeName(){memset(this,0,sizeof(*this));}
};

// -----------------------------------------------------------------------------

static void DoTest(double d) {
    vrfyeq_(  algo::DFloor(d),floor(d));
    vrfyeq_(algo::DCeiling(d),ceil(d));
    vrfyeq_(  algo::DTrunc(d),d-fmod(d,1));
}

void atf_unit::unittest_algo_lib_DoTestRounding() {
    DoTest(0.5);
    DoTest(1.5);
    DoTest(1.0);
    DoTest(0.999999999);
    DoTest(0.111111111);
    DoTest(1000000.01);
    DoTest(1000000.9999);
    DoTest(10000000000.9999);
    DoTest(1000000000000.9999);
    DoTest(-0.00000001);
    DoTest(-0.5);
    DoTest(-0.50000001);
    DoTest(-0.999999);
}

// CPU should only use the lower 5 bits for shifting
void atf_unit::unittest_algo_lib_CheckShiftMask() {
    static volatile int _g;
    rep_(i,32) {
        // gcc bug: gcc folds (1000000>>32) to zero
        _g = (i+32);
        vrfy_((1000000 >> i) == (1000000 >> _g));
        _g = (i+64);
        vrfy_((1000000 >> i) == (1000000 >> _g));
        _g = (i+128);
        vrfy_((1000000 >> i) == (1000000 >> _g));
    }
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_ReadLine() {
    LineBuf acc;
    strptr str("abcde\n\n");
    algo::memptr data=strptr_ToMemptr(str);
    strptr line;
    LinebufBegin(acc,data,false);
    vrfy_(LinebufNext(acc,line) && line == "abcde");
    vrfy_(LinebufNext(acc,line) && !elems_N(line));
    vrfy_(!LinebufNext(acc,line));

    str = strptr("fgh");
    data=strptr_ToMemptr(str);
    LinebufBegin(acc,data,false);
    vrfy_(!LinebufNext(acc,line));
    str = strptr("ijk\n");
    data=strptr_ToMemptr(str);
    LinebufBegin(acc,data,false);
    vrfy_(LinebufNext(acc,line) && line == "fghijk");

    str = strptr("abc\ndef\n");
    data=strptr_ToMemptr(str);
    LinebufBegin(acc,data,false);
    vrfy_(LinebufNext(acc,line) && line == "abc");
    vrfy_(LinebufNext(acc,line) && line == "def");

    str = strptr("abc\ndef");
    data=strptr_ToMemptr(str);
    LinebufBegin(acc,data,false);
    vrfy_(LinebufNext(acc,line) && line == "abc");
    vrfy_(!LinebufNext(acc,line));
    acc.implied_eof = true;
    vrfy_(LinebufNext(acc,line) && line == "def");

    str = strptr("abc\ndef");
    data=strptr_ToMemptr(str);
    LinebufBegin(acc,data,true);
    vrfy_(LinebufNext(acc,line) && line == "abc");
    vrfy_(LinebufNext(acc,line) && line == "def");

}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Ceiling() {
    vrfyeq_(algo::CeilingLog2(u32(0)), 0);
    vrfyeq_(algo::CeilingLog2(u32(1)), 0);
    vrfyeq_(algo::CeilingLog2(u32(2)), 1);
    vrfyeq_(algo::CeilingLog2(u32(4)), 2);
    vrfyeq_(algo::CeilingLog2(u32(8)), 3);
    vrfyeq_(algo::CeilingLog2(u32(16)), 4);
    vrfyeq_(algo::CeilingLog2(u32(32)), 5);
    vrfyeq_(algo::CeilingLog2(u32(64)), 6);

    //vrfyeq_(algo::CeilingLog2(u32(0)), 0);
    vrfyeq_(algo::CeilingLog2(u32(1)), 0);
    vrfyeq_(algo::CeilingLog2(u32(3)), 2);
    vrfyeq_(algo::CeilingLog2(u32(7)), 3);
    vrfyeq_(algo::CeilingLog2(u32(15)), 4);
    vrfyeq_(algo::CeilingLog2(u32(31)), 5);
    vrfyeq_(algo::CeilingLog2(u32(63)), 6);

    vrfyeq_(algo::u32_CeilPow2((u32)4 ,(u32)8), 8);
    vrfyeq_(algo::u32_CeilPow2((u32)4, (u32)16), 16);
    vrfyeq_(algo::u32_CeilPow2((u32)4, (u32)64), 64);

    vrfyeq_(algo::u32_CeilPow2((u32)0 ,(u32)8), 0);
    vrfyeq_(algo::u32_CeilPow2((u32)0, (u32)16), 0);
    vrfyeq_(algo::u32_CeilPow2((u32)0, (u32)64), 0);

    vrfyeq_(algo::u32_CeilPow2((u32)7  ,(u32)8), 8);
    vrfyeq_(algo::u32_CeilPow2((u32)15, (u32)16), 16);
    vrfyeq_(algo::u32_CeilPow2((u32)63, (u32)64), 64);
}


// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_CSVTokens() {
    {
        algo_lib::CsvParse parsecsv;
        parsecsv.input = "a, ,   'c', \"d\"    ,,";
        RunCsvParse(parsecsv);

        vrfyeq_(ary_tok_N(parsecsv),6);
        vrfy_(ary_tok_qFind(parsecsv, 0)=="a");
        vrfy_(ary_tok_qFind(parsecsv, 1)=="");
        vrfy_(ary_tok_qFind(parsecsv, 2)=="c");
        vrfy_(ary_tok_qFind(parsecsv, 3)=="d");
        vrfy_(ary_tok_qFind(parsecsv, 4)=="");
        vrfy_(ary_tok_qFind(parsecsv, 5)=="");
    }
    {
        algo_lib::CsvParse parsecsv;
        parsecsv.input = strptr("");
        RunCsvParse(parsecsv);

        vrfy_(ary_tok_N(parsecsv)==0);
    }

    {
        algo_lib::CsvParse parsecsv;
        parsecsv.input = "a,,b,";
        RunCsvParse(parsecsv);

        vrfyeq_(ary_tok_N(parsecsv),4);
        vrfyeq_(ary_tok_qFind(parsecsv, 0),"a");
        vrfyeq_(ary_tok_qFind(parsecsv, 1),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 2),"b");
        vrfyeq_(ary_tok_qFind(parsecsv, 3),"");
    }

    {
        algo_lib::CsvParse parsecsv;
        parsecsv.input = "a,b\"c\",d'e'";
        RunCsvParse(parsecsv);

        vrfyeq_(ary_tok_N(parsecsv),3);
        vrfyeq_(ary_tok_qFind(parsecsv, 0),"a");
        vrfyeq_(ary_tok_qFind(parsecsv, 1),"b\"c\"");
        vrfyeq_(ary_tok_qFind(parsecsv, 2),"d'e'");
    }

    {
        algo_lib::CsvParse parsecsv;
        parsecsv.input = "a,b\"\"c\"\",d''e'',,, ";
        RunCsvParse(parsecsv);

        vrfyeq_(ary_tok_N(parsecsv),6);
        vrfyeq_(ary_tok_qFind(parsecsv, 0),"a");
        vrfyeq_(ary_tok_qFind(parsecsv, 1),"b\"\"c\"\"");
        vrfyeq_(ary_tok_qFind(parsecsv, 2),"d''e''");
        vrfyeq_(ary_tok_qFind(parsecsv, 3),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 4),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 5),"");
    }

    {   // from adrian
        algo_lib::CsvParse parsecsv;
        parsecsv.input = "IT0004105653,CONAFI PRESTITO',,19286,,,,,19286,,100.00%,,,,";
        RunCsvParse(parsecsv);

        vrfyeq_(ary_tok_N(parsecsv),15);
        vrfyeq_(ary_tok_qFind(parsecsv, 0),"IT0004105653");
        vrfyeq_(ary_tok_qFind(parsecsv, 1),"CONAFI PRESTITO'");
        vrfyeq_(ary_tok_qFind(parsecsv, 2),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 3),"19286");
        vrfyeq_(ary_tok_qFind(parsecsv, 4),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 5),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 6),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 7),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 8),"19286");
        vrfyeq_(ary_tok_qFind(parsecsv, 9),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 10),"100.00%");
        vrfyeq_(ary_tok_qFind(parsecsv, 11),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 12),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 13),"");
        vrfyeq_(ary_tok_qFind(parsecsv, 14),"");
    }
}

void atf_unit::unittest_algo_lib_Strfind() {
    strptr s("abcde");

    vrfyeq_(substr_FindFirst(s, strptr("a"))        ,algo::i32_Range(0,1));
    vrfyeq_(substr_FindFirst(s, strptr(""))         ,algo::i32_Range(0,0));
    vrfyeq_(substr_FindFirst(s, strptr("test"))     ,algo::i32_Range(elems_N(s),elems_N(s)));
    vrfyeq_(substr_FindFirst(s, strptr("abcde"))    ,algo::i32_Range(0,5));


    vrfyeq_(substr_FindLast(s, strptr("a"))     ,algo::i32_Range(0,1));
    vrfyeq_(substr_FindLast(s, strptr(""))      ,algo::i32_Range(5,5));
    vrfyeq_(substr_FindLast(s, strptr("test"))  ,algo::i32_Range(0,0));
    vrfyeq_(substr_FindLast(s, strptr("abcde")) ,algo::i32_Range(0,5));

    s = "b,c,\nd\n";

    s = "12345";
    vrfy_(TRevFind(s, '6') == algo::i32_Range(0,0));
    vrfy_(TFind(s, '6') == algo::i32_Range(elems_N(s),elems_N(s)));

    frep_(i,elems_N(s)) {
        vrfy_(TFind(s,s[i]) == algo::i32_Range(i,i+1));
        vrfy_(TRevFind(s,s[i]) == algo::i32_Range(i,i+1));
    }
}

// -----------------------------------------------------------------------------

template<class T> static void TestPrint(T x, strptr result) {
    cstring s;
    s<<x;
    vrfy_(s == result);
}
static void CheckPos(i64 N, strptr result) {
    TestPrint<i32>(N,result);
    TestPrint<i64>(N,result);
    if (N>0) {
        TestPrint<u32>(N,result);
        TestPrint<u64>(N,result);
    }
}

void atf_unit::unittest_algo_lib_PrintSsim() {
    CheckPos(0,"0");
    CheckPos(1,"1");
    CheckPos(1000000000,"1000000000");
    CheckPos(-1,"-1");
}

// -----------------------------------------------------------------------------
//
// Min, Max, Floor, Round, Ceiling, UpdateMin, UpdateMax
//
//
//
//
void atf_unit::unittest_algo_lib_MinMax() {
    vrfy_(be16toh(0xff00) == 0x00ff);
    vrfy_(be32toh(0xaabbccdd) == 0xddccbbaa);
    vrfy_(be64toh(0x1122334455667788) == 0x8877665544332211);
    vrfy_(be64toh(0x1122334455667788) == 0x8877665544332211);

    vrfy_(i32_Min(0,1)==0);
    vrfy_(i32_Max(0,1)==1);
    vrfy_(i32_Min(-1,1)==-1);
    vrfy_(i32_Max(-1,1)==1);
    vrfy_(i32_Min(i32(0x80000000),i32(0x7fffffff))==i32(0x80000000));
    vrfy_(i32_Max(i32(0x80000000),i32(0x7fffffff))==i32(0x7fffffff));

    vrfy_(i32_Max( 0x7fffffff,-0x7fffffff) ==  0x7fffffff);
    vrfy_(i32_Max( 0x7fffffff, 0x7fffffff) ==  0x7fffffff);
    vrfy_(i32_Max(-0x7fffffff,-0x7fffffff) == -0x7fffffff);
    vrfy_(i32_Max(-0x7fffffff, 0x7fffffff) ==  0x7fffffff);
    vrfy_(i32_Max( 10, 20) == 20);
    vrfy_(i32_Max(  0,  0) == 0);
    vrfy_(i32_Max(-10,-20) == -10);
    vrfy_(i32_Max(  1, -1) == 1);
    vrfy_(i32_Max( -1,  1) == 1);

    vrfy_(i64_Max( 0x7fffffff,-0x7fffffff) ==  0x7fffffff);
    vrfy_(i64_Max( 0x7fffffff, 0x7fffffff) ==  0x7fffffff);
    vrfy_(i64_Max(-0x7fffffff,-0x7fffffff) == -0x7fffffff);
    vrfy_(i64_Max(-0x7fffffff, 0x7fffffff) ==  0x7fffffff);
    vrfy_(i64_Max( 10, 20) == 20);
    vrfy_(i64_Max(  0,  0) == 0);
    vrfy_(i64_Max(-10,-20) == -10);
    vrfy_(i64_Max(  1, -1) == 1);
    vrfy_(i64_Max( -1,  1) == 1);

    vrfy_(i32_Min(0x7fffffff,-0x7fffffff) == -0x7fffffff);
    vrfy_(i32_Min(0x7fffffff,0x7fffffff) == 0x7fffffff);
    vrfy_(i32_Min(-0x7fffffff,-0x7fffffff) == -0x7fffffff);
    vrfy_(i32_Min(-0x7fffffff,0x7fffffff) == -0x7fffffff);
    vrfy_(i32_Min(10,20) == 10);
    vrfy_(i32_Min(0,0) == 0);
    vrfy_(i32_Min(-10,-20) == -20);
    vrfy_(i32_Min(1,-1) == -1);
    vrfy_(i32_Min(-1,1) == -1);

    vrfy_(i64_Min(0x7fffffff,-0x7fffffff) == -0x7fffffff);
    vrfy_(i64_Min(0x7fffffff,0x7fffffff) == 0x7fffffff);
    vrfy_(i64_Min(-0x7fffffff,-0x7fffffff) == -0x7fffffff);
    vrfy_(i64_Min(-0x7fffffff,0x7fffffff) == -0x7fffffff);
    vrfy_(i64_Min(10,20) == 10);
    vrfy_(i64_Min(0,0) == 0);
    vrfy_(i64_Min(-10,-20) == -20);
    vrfy_(i64_Min(1,-1) == -1);
    vrfy_(i64_Min(-1,1) == -1);

    vrfy_(u64_Min(0,ULLONG_MAX) == 0);
    vrfy_(u64_Min(2,ULLONG_MAX) == 2);
    vrfy_(u64_Max(0,ULLONG_MAX) == ULLONG_MAX);
    vrfy_(u64_Min(0,1) == 0);
    vrfy_(u64_Max(0,1) == 1);

    vrfy_(u32_Min(0,UINT_MAX) == 0);
    vrfy_(u32_Max(0,UINT_MAX) == UINT_MAX);
    vrfy_(u32_Min(0,1) == 0);
    vrfy_(u32_Max(0,1) == 1);

    int a=0;
    a = i32_Max(a,2);
    vrfy_(a==2);
    a = i32_Max(a,1);
    vrfy_(a==2);
    a = i32_Min(a,1);
    vrfy_(a==1);
    a = i32_Min(a,2);
    vrfy_(a==1);
}

void atf_unit::unittest_algo_lib_NToh() {
    vrfy_(be16toh(0xff00) == 0x00ff);
    vrfy_(be32toh(0xaabbccdd) == 0xddccbbaa);
    vrfy_(be64toh(0x1122334455667788LL) == 0x8877665544332211LL);
}

void atf_unit::unittest_algo_lib_ParseNumber_Overflow1() {
    algo::LnumStr7_U32_Base36 x;
    ch_SetStrptr(x, "1234XYZ");
    u32 val = ch_GetnumDflt(x,0);
    vrfyeq_(val, u32(2302984187));

    ch_SetStrptr(x, "XYZ1234");
    val = ch_GetnumDflt(x,0);
    vrfyeq_(val,u32(0));
}

void atf_unit::unittest_algo_lib_ParseNumber_Overflow2() {
    algo::LnumStr20_U64 x;
    ch_SetStrptr(x, "1234567891234567890");
    u64 val = ch_GetnumDflt(x,0);
    vrfyeq_(val, u64(1234567891234567890));

    ch_SetStrptr(x, "98765432109876543210");
    val = ch_GetnumDflt(x,0);
    vrfyeq_(val, u64(0));
}

void atf_unit::unittest_algo_lib_ParseNumber_Overflow3() {
    algo::LnumStr22_U64 x;
    ch_SetStrptr(x, "1234567891234567890");
    u64 val = ch_GetnumDflt(x,0);
    vrfyeq_(val, u64(1234567891234567890));

    ch_SetStrptr(x, "98765432109876543210");
    val = ch_GetnumDflt(x,0);
    vrfyeq_(val, u64(0));
}

// -----------------------------------------------------------------------------

static void TestDoubleWithCommas(double d, int prec, strptr result) {
    tempstr t;
    double_PrintWithCommas(d,t,prec);
    vrfyeq_(t,result);
}

void atf_unit::unittest_algo_lib_PrintDoubleWithCommas() {
    // test integers
    for (int prec=-1; prec<20; prec++) {
        TestDoubleWithCommas(0, prec, "0");
        TestDoubleWithCommas(1, prec, "1");
        TestDoubleWithCommas(10, prec, "10");
        TestDoubleWithCommas(12, prec, "12");
        TestDoubleWithCommas(100  , prec, "100");
        TestDoubleWithCommas(1000 , prec, "1,000");
        TestDoubleWithCommas(10000, prec, "10,000");
        TestDoubleWithCommas(100000, prec, "100,000");
        TestDoubleWithCommas(101, prec, "101");
        TestDoubleWithCommas(-101, prec, "-101");
        TestDoubleWithCommas(-1001, prec, "-1,001");
        TestDoubleWithCommas(1001, prec, "1,001");
        TestDoubleWithCommas(10001, prec, "10,001");
        TestDoubleWithCommas(100001, prec, "100,001");
        TestDoubleWithCommas(12341234, prec, "12,341,234");
    }

    TestDoubleWithCommas(0.1, 0, "0");
    TestDoubleWithCommas(0.1, 1, "0.1");
    TestDoubleWithCommas(0.1, 2, "0.1");
    TestDoubleWithCommas(0.1, 3, "0.1");

    TestDoubleWithCommas(-0.000001, 0, "-0");
    TestDoubleWithCommas(-0.000001, 1, "-0");
    TestDoubleWithCommas(-0.000001, 2, "-0");
    TestDoubleWithCommas(-0.000001, 3, "-0");
    TestDoubleWithCommas(-0.000001, 4, "-0");
    TestDoubleWithCommas(-0.000001, 5, "-0");
    TestDoubleWithCommas(-0.000001, 6, "-0.000001");

    TestDoubleWithCommas(12.0001, 0, "12");
    TestDoubleWithCommas(12.0001, 1, "12");
    TestDoubleWithCommas(12.0001, 2, "12");
    TestDoubleWithCommas(12.0001, 3, "12");
    TestDoubleWithCommas(12.0001, 4, "12.0001");

    TestDoubleWithCommas(12341234.333, 1, "12,341,234.3");
    TestDoubleWithCommas(12341234.333, 5, "12,341,234.333");

    TestDoubleWithCommas(1000.0*1000*1000*1000*1000, 0, "1,000,000,000,000,000");
}

// -----------------------------------------------------------------------------

static void CheckCppStr(strptr orig, strptr printed, char quote_char) {
    cstring s;
    strptr_PrintCppQuoted(orig,s,quote_char);
    vrfyeq_(s,printed);
}

void atf_unit::unittest_algo_lib_PrintCppQuoted() {
    CheckCppStr("", "\"\"", '"');// empty string, double quote
    CheckCppStr("", "''", '\'');// empty string, single quote
    CheckCppStr("", "!!", '!');// empyy string, bang quote
    CheckCppStr("!", "!\\!!", '!');// bang quote escape
    CheckCppStr(".", "\".\"", '"');// just a dot
    CheckCppStr("\n", "\"\\n\"", '"');// newline
    CheckCppStr("\r", "\"\\r\"", '"');// carriage return
    CheckCppStr("\t", "\"\\t\"", '"');// tab
    CheckCppStr("\"", "\"\\\"\"", '"');// backslash
    CheckCppStr("11111111111111111111111111111111111111111111111111111111111 "
                "2222222222222222222222222222222222222222222 "
                "33333333333333333333333333333333333333"
                ,"\"11111111111111111111111111111111111111111111111111111111111 "
                "2222222222222222222222222222222222222222222 "
                "33333333333333333333333333333333333333\"", '"');// longish string
    // check octal char printing
    u8 buf[] = {255};
    CheckCppStr(strptr((char*)buf,1), "\'\\377\'", '\'');
    // check that the reserve holds a multiline run of newlines, 5 bytes each
    cstring newlines;
    strptr_PrintCppQuoted(strptr("\n\n\n\n\n\n\n\nx"), newlines, '"', true);
    vrfy_(newlines.ch_n <= newlines.ch_max);
}

// -----------------------------------------------------------------------------

static void TestPrintPadLeft(i64 value, int nplace, strptr result) {
    cstring str;
    i64_PrintPadLeft(value,str, nplace);
    vrfyeq_(str, result);
}

static void TestPrintPadRight(strptr in, int nplace, char padchar, strptr result) {
    cstring str;
    strptr_PrintPadRight(in, str, nplace, padchar);
    vrfyeq_(str, result);
}

static void TestPrintPadLeft(strptr in, int nplace, char padchar, strptr result) {
    cstring str;
    strptr_PrintPadLeft(in, str, nplace, padchar);
    vrfyeq_(str, result);
}

void atf_unit::unittest_algo_lib_PrintPad() {
    TestPrintPadLeft(10, 3, "010");
    TestPrintPadLeft(412, 3, "412");
    TestPrintPadLeft(2222, 3, "2222");
    TestPrintPadRight("test",  10, ' ', "test      ");
    TestPrintPadRight("test",  1, ' ', "test");
    TestPrintPadLeft("test", 1, ' ', "test");
    TestPrintPadLeft("test", 10, ' ', "      test");
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_PrintHex() {
    cstring str;
    u64_PrintHex(0xffffffffffffffffULL,str, 16,true,false);
    vrfyeq_(str,"0xffffffffffffffff");
}

// -----------------------------------------------------------------------------

static void TestString(strptr before, strptr printed) {
    tempstr in;
    tempstr out;
    out << MaybeSpace;
    PrintAttr(out, "", before);
    vrfy_(out == printed);
    algo::StringIter iter(out);
    cstring_ReadCmdarg(in, iter, false);
}

void atf_unit::unittest_algo_lib_TestString() {
    // test other strings -- non-printable characteres, apostrophe, etc.
    TestString(""         , "\"\""           );
    TestString("abcde"    , "abcde"          );
    TestString("ab'cde"   , "\"ab'cde\""     );
    TestString("ab\"cde"  , "'ab\"cde'"      );
    TestString("ab\" cde" , "'ab\" cde'"     );
    TestString("ab\"' cde", "\"ab\\\"' cde\"");
}

void atf_unit::unittest_algo_lib_TestStringFmt() {
    cstring s;
    u128 val = u128(1) * u32(1000) * u32(1000) * u32(1000) * u32(1000); // 12 zeros
    val = val * val;//24 zeros
    u128_Print(val,s);
    vrfyeq_(s, "1000000000000000000000000");
}

void atf_unit::unittest_algo_lib_TestStringFmt2() {
    cstring s;
    u128 val = 0;
    u128_Print(val,s);
    vrfyeq_(s, "0");
}

void atf_unit::unittest_algo_lib_TestStringFmt3() {
    cstring s;
    // gcc doesn't support 128-bit constants
    u128 val = u128(12345678901234567890ULL) * 1000000000000000000ULL;
    u128_Print(val,s);
    vrfyeq_(s, "12345678901234567890000000000000000000");
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Smallstr() {
    {
        algo::RspaceStr4 a;
        algo::RspaceStr4 b;
        a=algo::RspaceStr4(strptr("A"));
        b=algo::RspaceStr4(strptr("A"));
        vrfy_(algo::ch_N(a) == 1);
        vrfy_(algo::ch_N(b) == 1);
        vrfy_(strptr(a)==strptr(b));
        b=algo::RspaceStr4(strptr("A "));
        vrfy_(strptr(a)==strptr(b));
        vrfy_(algo::ch_N(strptr(a)) == 1);
        vrfy_(strptr(a)==strptr(b));
    }
    {
        LspaceStr4 a;
        LspaceStr4 b;
        a=LspaceStr4(strptr("A"));
        b=LspaceStr4(strptr("A"));
        vrfy_(ch_N(a) == 1);
        vrfy_(ch_N(b) == 1);
        vrfy_(strptr(a)==strptr(b));
        b=LspaceStr4(strptr(" A"));
        vrfy_(ch_N(b) == 1);
        vrfy_(strptr(a)==strptr(b));
        vrfy_(ch_N(strptr(a)) == 1);
        vrfy_(strptr(a)==strptr(b));
    }

    vrfy_(algo::Smallstr10("ABCD") == "ABCD");

    {
        algo::RspaceStr4 a;
        algo::RspaceStr4 b;
        a=algo::RspaceStr4(strptr("A"));
        b=algo::RspaceStr4(strptr("A"));
        b=algo::RspaceStr4(strptr("A "));
        vrfy_(algo::ch_N(strptr(a)) == 1);
        vrfy_(strptr(a)==strptr(b));
    }
}

// -----------------------------------------------------------------------------

static void CheckWordIter(strptr a, strptr b) {// Rewrite string using Word_curs
    tempstr out;
    ind_beg(Word_curs,word,a) {
        out<<" "<<word;
    }ind_end;
    vrfyeq_(out,b);
}

// -----------------------------------------------------------------------------

// Return the eleven words alpha through lambda in a string of their own.
static tempstr GetElevenWords() {
    tempstr out;
    out << "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda";
    return out;
}

// Return true, chosen only when Word_curs_Reset accepts an argument of type ARG.
template<class Arg> static constexpr auto WordResetQ(int) -> decltype(algo::Word_curs_Reset(std::declval<algo::Word_curs&>(), std::declval<Arg>()), true) {
    return true;
}

// Return false, chosen when Word_curs_Reset refuses an argument of type ARG.
template<class Arg> static constexpr bool WordResetQ(...) {
    return false;
}

// Return true, chosen only when Sep_curs_Reset accepts an argument of type ARG.
template<class Arg> static constexpr auto SepResetQ(int) -> decltype(algo::Sep_curs_Reset(std::declval<algo::Sep_curs&>(), std::declval<Arg>(), ','), true) {
    return true;
}

// Return false, chosen when Sep_curs_Reset refuses an argument of type ARG.
template<class Arg> static constexpr bool SepResetQ(...) {
    return false;
}

// Return true, chosen only when u64_Ranges_curs_Reset accepts an argument of type ARG.
template<class Arg> static constexpr auto RangesResetQ(int) -> decltype(algo::u64_Ranges_curs_Reset(std::declval<algo::u64_Ranges_curs&>(), std::declval<Arg>()), true) {
    return true;
}

// Return false, chosen when u64_Ranges_curs_Reset refuses an argument of type ARG.
template<class Arg> static constexpr bool RangesResetQ(...) {
    return false;
}

// Return true, chosen only when Attr_curs_Reset accepts an argument of type ARG.
template<class Arg> static constexpr auto AttrResetQ(int) -> decltype(algo::Attr_curs_Reset(std::declval<algo::Attr_curs&>(), std::declval<Arg>()), true) {
    return true;
}

// Return false, chosen when Attr_curs_Reset refuses an argument of type ARG.
template<class Arg> static constexpr bool AttrResetQ(...) {
    return false;
}

// Return true, chosen only when lib_http::List_curs_Reset accepts an argument of type ARG.
template<class Arg> static constexpr auto ListResetQ(int) -> decltype(lib_http::List_curs_Reset(std::declval<lib_http::List_curs&>(), std::declval<Arg>()), true) {
    return true;
}

// Return false, chosen when lib_http::List_curs_Reset refuses an argument of type ARG.
template<class Arg> static constexpr bool ListResetQ(...) {
    return false;
}

// Check that a cursor that views its text refuses an owning temporary, and sees every
// word of a function's tempstr result:
// 1. Check that the Reset of each such cursor refuses a cstring or tempstr rvalue.
// 2. Bind the eleven words from GetElevenWords to a local.
// 3. Walk them with Word_curs, allocating a tempstr in each step.
// 4. Check that the walk counts 11 words and ends at lambda.
void atf_unit::unittest_algo_lib_WordCursTempstr() {
    static_assert(!WordResetQ<algo::cstring>(0) && !WordResetQ<algo::tempstr>(0), "Word_curs_Reset accepts an owning temporary");
    static_assert(WordResetQ<algo::strptr>(0) && WordResetQ<algo::cstring&>(0), "Word_curs_Reset refuses a view or an lvalue");
    static_assert(!SepResetQ<algo::cstring>(0) && !SepResetQ<algo::tempstr>(0), "Sep_curs_Reset accepts an owning temporary");
    static_assert(SepResetQ<algo::strptr>(0) && SepResetQ<algo::cstring&>(0), "Sep_curs_Reset refuses a view or an lvalue");
    static_assert(!RangesResetQ<algo::cstring>(0) && !RangesResetQ<algo::tempstr>(0), "u64_Ranges_curs_Reset accepts an owning temporary");
    static_assert(RangesResetQ<algo::strptr>(0) && RangesResetQ<algo::cstring&>(0), "u64_Ranges_curs_Reset refuses a view or an lvalue");
    static_assert(!AttrResetQ<algo::cstring>(0) && !AttrResetQ<algo::tempstr>(0), "Attr_curs_Reset accepts an owning temporary");
    static_assert(AttrResetQ<algo::strptr>(0) && AttrResetQ<algo::cstring&>(0), "Attr_curs_Reset refuses a view or an lvalue");
    static_assert(!ListResetQ<algo::cstring>(0) && !ListResetQ<algo::tempstr>(0), "List_curs_Reset accepts an owning temporary");
    static_assert(ListResetQ<algo::strptr>(0) && ListResetQ<algo::cstring&>(0), "List_curs_Reset refuses a view or an lvalue");
    int nword = 0;
    tempstr last;
    cstring text(GetElevenWords());
    ind_beg(Word_curs, word, text) {
        tempstr pad;
        for (int i = 0; i < 67; i++) {
            pad << 'X';
        }
        last = word;
        nword++;
    }ind_end;
    vrfyeq_(nword, 11);
    vrfyeq_(last, strptr("lambda"));
}

// -----------------------------------------------------------------------------

static void CheckWordcharf(strptr a, strptr b) {// Rewrite string using GetWordCharf
    tempstr out;
    algo::StringIter iter(a);
    while (true) {
        strptr word = GetWordCharf(iter);
        if (word != "") {
            out << " "<< word;
        } else {
            break;
        }
    }
    vrfyeq_(out,b);
}

static void TestParseDouble(strptr str, bool ok, double result) {
    algo::StringIter iter(str);
    double d;
    vrfy_(TryParseDouble(iter, d)==ok && (!ok || d==result));
}

static void TestParseDigits(strptr str, bool ok, double result) {
    algo::StringIter iter(str);
    double d;
    vrfy(TryParseDigits(iter, d)==ok && (!ok || d==result), tempstr()<<str<<" "<<ok<<" "<<result);
}

// -----------------------------------------------------------------------------

static void TestGetLine() {
    algo::StringIter iter;
    iter = algo::StringIter("\nxx\n\n");
    vrfy_(GetLine(iter) == strptr());
    iter = algo::StringIter("\nxx\n\n");
    GetLine(iter);
    vrfy_(GetLine(iter) == "xx");
    iter =algo::StringIter("xyz\r\n\n");
    vrfy_(GetLine(iter) == "xyz");
}

void atf_unit::unittest_algo_lib_StringIter() {
    TestParseDouble("1", true, 1);
    TestParseDouble("+1", true, 1);
    TestParseDouble("-1", true, -1);
    TestParseDouble(".1", true, .1);
    TestParseDouble("+.1", true, .1);
    TestParseDouble("-.1", true, -.1);
    TestParseDouble("+.1e5", true, 1e4);
    TestParseDouble("1.1", true, 1.1);
    TestParseDouble("1.11", true, 1.11);
    TestParseDouble("11.11", true, 11.11);
    TestParseDouble("111.11", true, 111.11);
    TestParseDouble("111.111", true, 111.111);
    TestParseDigits("502394875029348", true, 502394875029348LL);
    TestParseDouble("502394875029348", true, 502394875029348LL);
    TestParseDouble(".502394875029348", true, .502394875029348);
    TestParseDigits("12345", true, 12345);
    TestParseDouble("12345", true, 12345);
    TestParseDigits("", false, 0);
    TestParseDouble("", false, 0);
    TestParseDigits("y", false, 0);
    TestParseDouble("y", false, 0);
    TestParseDigits(".", false, 0);
    TestParseDouble(".", false, 0);
    TestParseDigits(".e", false, 0);
    TestParseDouble(".e", false, 0);
    TestParseDouble("1e", false, 0);
    TestParseDouble("1e+", false, 0);
    TestGetLine();

    CheckWordcharf("abc def", " abc def");
    CheckWordcharf("   abc  def ", " abc def");
    CheckWordcharf("", "");
    CheckWordcharf("a", " a");
    CheckWordcharf("aaa bbb d ", " aaa bbb d");
    CheckWordcharf("   ", "");
    CheckWordIter("   abc  def ", " abc def");
    CheckWordIter("", "");
    CheckWordIter("a", " a");
    CheckWordIter("aaa bbb d ", " aaa bbb d");
    CheckWordIter("   ", "");
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_test_strptr() {
    vrfy_( StartsWithQ(strptr("testabab"), "test"));
    vrfy_(!StartsWithQ(strptr("testabab"), "testababc"));
    vrfy_( StartsWithQ(strptr("testabab"), "testabab"));

    vrfy_( StartsWithQ(strptr("testabab"), "test",false));
    vrfy_(!StartsWithQ(strptr("testabab"), "testAbAbc",false));
    vrfy_( StartsWithQ(strptr("testabab"), "testabAb",false));

    vrfy_( EndsWithQ(strptr("ababtest"), "test"));
    vrfy_(!EndsWithQ(strptr("ababtest"), "testx"));
    vrfy_( EndsWithQ(strptr("ababtest"), "ababtest"));

    union { char c[5]; u32 i;} c1234 ={"1234"};
    char *c = c1234.c;
    vrfy_(c1234.i == u32(MULTICHAR_CONST4('4','3','2','1')));
    vrfy_((c[0]<<24|c[1]<<16|c[2]<<8|c[3]) == MULTICHAR_CONST4('1','2','3','4'));

    vrfy_(strptr("abc") == strptr("abc"));
    vrfy_(!(strptr("abc") == strptr("abd")));
    vrfy_(!(strptr("abc") == strptr("abcd")));

    vrfy_(strptr("abc") != strptr("abd"));
    vrfy_(strptr("abc") != strptr("abcd"));

    vrfy_(strptr("ab") < strptr("abc"));
    vrfy_(strptr("aba") < strptr("abc"));

    vrfy_(strptr("abc") == "abc");
    vrfy_(!(strptr("abc") == "abcd"));
    vrfy_(!(strptr("abc") == "ab"));

    vrfy_(strptr("abc") != "abb");

    vrfy_(CompareNoCase(strptr("abc"), "aBc")==0);
    vrfy_(CompareNoCase(strptr("abc"), "Abd")<0);
    vrfy_(CompareNoCase(strptr("abc"), "aBB")>0);

    vrfy_(CompareNoCase(strptr("abc"), "ab")>0);
    vrfy_(CompareNoCase(strptr("ab"), "abc")<0);

    vrfy_(FindStr(strptr("/Default"), strptr("/")) == 0);

    vrfy_( StrEqual(strptr("abc"), "aBc" ,false));
    vrfy_(!StrEqual(strptr("abc"), "Abd" ,false));
    vrfy_(!StrEqual(strptr("abc"), "abCd",false));

    vrfy_(algo::CompareNoCase("a","b")<0);
    vrfy_(algo::CompareNoCase("a","A")==0);
    vrfy_(algo::CompareNoCase("a","aa")<0);
    vrfy_(algo::CompareNoCase("a","AA")<0);

    strptr s("abc");
    s = RestFrom(s, 1);
    vrfy_(s == "bc");
    s = RestFrom(s, 2);
    vrfy_(s == "");
}


// Fixtures avoid library calls: the test condition stays clean, and the library under
// test cannot interfere.
void atf_unit::unittest_algo_lib_ParseOct1() {
    // be exhaustive ... (this will catch "shift" error)
    frep_(i,255) {
        u8 res  = 0xff;
        // .. and straightforward (this will catch "encoding" error)
        switch (i) {
        case '0': vrfyeq_(algo::ParseOct1(i,res),1); vrfyeq_(res,0); break;
        case '1': vrfyeq_(algo::ParseOct1(i,res),1); vrfyeq_(res,1); break;
        case '2': vrfyeq_(algo::ParseOct1(i,res),1); vrfyeq_(res,2); break;
        case '3': vrfyeq_(algo::ParseOct1(i,res),1); vrfyeq_(res,3); break;
        case '4': vrfyeq_(algo::ParseOct1(i,res),1); vrfyeq_(res,4); break;
        case '5': vrfyeq_(algo::ParseOct1(i,res),1); vrfyeq_(res,5); break;
        case '6': vrfyeq_(algo::ParseOct1(i,res),1); vrfyeq_(res,6); break;
        case '7': vrfyeq_(algo::ParseOct1(i,res),1); vrfyeq_(res,7); break;
        default : vrfyeq_(algo::ParseOct1(i,res),0);                 break;
        }
    }
}

void atf_unit::unittest_algo_lib_ParseHex1() {
    // be exhaustive ... (this will catch "shift" error)
    frep_(i,256) {
        u8 res  = 0xff;
        // .. and straightforward (this will catch "encoding" error)
        switch (i) {
        case '0': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,0);  break;
        case '1': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,1);  break;
        case '2': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,2);  break;
        case '3': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,3);  break;
        case '4': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,4);  break;
        case '5': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,5);  break;
        case '6': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,6);  break;
        case '7': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,7);  break;
        case '8': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,8);  break;
        case '9': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,9);  break;
        case 'a':
        case 'A': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,10); break;
        case 'b':
        case 'B': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,11); break;
        case 'c':
        case 'C': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,12); break;
        case 'd':
        case 'D': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,13); break;
        case 'e':
        case 'E': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,14); break;
        case 'f':
        case 'F': vrfyeq_(algo::ParseHex1(i,res),1); vrfyeq_(res,15); break;
        default : vrfyeq_(algo::ParseHex1(i,res),0);
        }
    }
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_ParseOct3() {
    u8 res;

    // nominal cases for 1..3 digits

    res = 0xff;
    vrfyeq_(1,algo::ParseOct3(*(const u32 *)("0000"),1,res));
    vrfyeq_(0,res);

    res = 0xff;
    vrfyeq_(1,algo::ParseOct3(*(const u32 *)("0\0\0\0"),4,res));
    vrfyeq_(0,res);

    res = 0xff;
    vrfyeq_(2,algo::ParseOct3(*(const u32 *)("0000"),2,res));
    vrfyeq_(0,res);

    res = 0xff;
    vrfyeq_(2,algo::ParseOct3(*(const u32 *)("00\0\0"),4,res));
    vrfyeq_(0,res);

    res = 0xff;
    vrfyeq_(3,algo::ParseOct3(*(const u32 *)("0000"),3,res));
    vrfyeq_(0,res);

    res = 0xff;
    vrfyeq_(3,algo::ParseOct3(*(const u32 *)("000\0"),4,res));
    vrfyeq_(0,res);

    // check that 4th digit is not taken

    res = 0xff;
    vrfyeq_(3,algo::ParseOct3(*(const u32 *)("0001"),4,res));
    vrfyeq_(0,res);

    // verify range

    res = 0;
    vrfyeq_(3,algo::ParseOct3(*(const u32 *)("3770"),4,res));
    vrfyeq_(0377,res);

    // verify order

    res = 0;
    vrfyeq_(1,algo::ParseOct3(*(const u32 *)("1\0\0\0"),4,res));
    vrfyeq_(1,res);

    res = 0;
    vrfyeq_(2,algo::ParseOct3(*(const u32 *)("13\0\0"),4,res));
    vrfyeq_(013,res);

    res = 0;
    vrfyeq_(3,algo::ParseOct3(*(const u32 *)("135\0\0"),4,res));
    vrfyeq_(0135,res);

    res = 0;
    vrfyeq_(3,algo::ParseOct3(*(const u32 *)("1350"),4,res));
    vrfyeq_(0135,res);

    // verify hole

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
    res = 0;
    vrfyeq_(1,algo::ParseOct3(*(const u32 *)("1\35000"),4,res));
    vrfyeq_(1,res);

    vrfyeq_(0,algo::ParseOct3(*(const u32 *)("\135000"),4,res));
#ifdef WIN32
#pragma warning(pop)
#endif
#pragma GCC diagnostic pop

    // verify non-octal digit

    vrfyeq_(0,algo::ParseOct3(*(const u32 *)("8000"),4,res));
    vrfyeq_(1,algo::ParseOct3(*(const u32 *)("0800"),4,res));
    vrfyeq_(2,algo::ParseOct3(*(const u32 *)("0080"),4,res));
    vrfyeq_(3,algo::ParseOct3(*(const u32 *)("0008"),4,res));
}


void atf_unit::unittest_algo_lib_ParseHex2() {
    u8 res;

    // nominal cases for 1..2 digits

    res = 0xff;
    vrfyeq_(1,algo::ParseHex2(*(const u32 *)("0000"),1,res));
    vrfyeq_(0,res);

    res = 0xff;
    vrfyeq_(1,algo::ParseHex2(*(const u32 *)("0\0\0\0"),4,res));
    vrfyeq_(0,res);

    res = 0xff;
    vrfyeq_(2,algo::ParseHex2(*(const u32 *)("0000"),2,res));
    vrfyeq_(0,res);

    res = 0xff;
    vrfyeq_(2,algo::ParseHex2(*(const u32 *)("00\0\0"),4,res));
    vrfyeq_(0,res);

    // check that 3rd and 4th digits are not taken

    res = 0xff;
    vrfyeq_(2,algo::ParseHex2(*(const u32 *)("001\0"),4,res));
    vrfyeq_(0,res);

    res = 0xff;
    vrfyeq_(2,algo::ParseHex2(*(const u32 *)("0012"),4,res));
    vrfyeq_(0,res);

    // verify range

    res = 0;
    vrfyeq_(2,algo::ParseHex2(*(const u32 *)("fF\0\0"),4,res));
    vrfyeq_(0xff,res);

    // some interesting nominal cases

    res = 0;
    vrfyeq_(2,algo::ParseHex2(*(const u32 *)("9A\0\0"),4,res));
    vrfyeq_(0x9a,res);

    res = 0;
    vrfyeq_(2,algo::ParseHex2(*(const u32 *)("a1\0\0"),4,res));
    vrfyeq_(0xa1,res);


    // verify order

    res = 0;
    vrfyeq_(1,algo::ParseHex2(*(const u32 *)("1\0\0\0"),4,res));
    vrfyeq_(1,res);

    res = 0;
    vrfyeq_(2,algo::ParseHex2(*(const u32 *)("13\0\0"),4,res));
    vrfyeq_(0x13,res);

    // verify hole

    vrfyeq_(0,algo::ParseHex2(*(const u32 *)("\13\0\0"),4,res));

    // verify non-hexadecimal

    vrfyeq_(0,algo::ParseOct3(*(const u32 *)("/000"),4,res));
    vrfyeq_(0,algo::ParseOct3(*(const u32 *)(":000"),4,res));
    vrfyeq_(0,algo::ParseOct3(*(const u32 *)("@000"),4,res));
    vrfyeq_(0,algo::ParseOct3(*(const u32 *)("G000"),4,res));
    vrfyeq_(0,algo::ParseOct3(*(const u32 *)("`000"),4,res));
    vrfyeq_(0,algo::ParseOct3(*(const u32 *)("g000"),4,res));

    vrfyeq_(1,algo::ParseOct3(*(const u32 *)("0/00"),4,res));
    vrfyeq_(2,algo::ParseOct3(*(const u32 *)("00:0"),4,res));

}

struct AliasedU32 { // ignore:struct_in_src
    u32 val;
} __attribute__((__may_alias__));

void atf_unit::unittest_algo_lib_UnescapeC() {
    u8 res;

    // again be exhaustive and paranoic
    frep_(i,256) {
        u8 buf[4];
        AliasedU32 *buf_val = (AliasedU32*)buf;
        memset(buf,0xff,sizeof(buf));
        bool check = true;
        u8 chk_val=0;
        switch(i) {
        case 'n' : chk_val = '\n' ; break;
        case 't' : chk_val = '\t' ; break;
        case 'v' : chk_val = '\v' ; break;
        case 'b' : chk_val = '\b' ; break;
        case 'r' : chk_val = '\r' ; break;
        case 'f' : chk_val = '\f' ; break;
        case 'a' : chk_val = '\a' ; break;
        case '\\': chk_val = '\\' ; break;
        case '\?': chk_val = '\?' ; break;
        case '\'': chk_val = '\'' ; break;
        case '\"': chk_val = '\"' ; break;
        case '\0': chk_val = '\0' ; break;
        case '0' :
        case '1' :
        case '2' :
        case '3' :
        case '4' :
        case '5' :
        case '6' :
        case '7' :
        case 'X' :
        case 'x' : check = false  ; break;
        default  : chk_val = u8(i); break;
        }
        if (check) {
            memset(buf,0xff,sizeof(buf));
            buf[0] = u8(i);
            res = 0xff;
            vrfyeq_(1,algo::UnescapeC(buf_val->val,4,res));
            vrfyeq_(chk_val,res);
        }
        // octal
        buf[0] = u8(((i >> 6) & 3) + '0');
        buf[1] = u8(((i >> 3) & 7) + '0');
        buf[2] = u8(((i     ) & 7) + '0');
        buf[3] = u8(0xff);

        res = 0xff;
        vrfyeq_(3,algo::UnescapeC(buf_val->val,4,res));
        vrfyeq_(i,res);

        // w/o leading zeroes
        int cnt=3;
        while(buf[0] == '0' && cnt > 1) {
            memmove(&buf[0],&buf[1],3);
            --cnt;
        }
        res = 0xff;
        vrfyeq_(cnt,algo::UnescapeC(buf_val->val,4,res));
        vrfyeq_(i,res);

        // hexadecimal
        buf[0] = 'x';
        buf[1] = u8(((i >> 4) & 0x0f));
        if (buf[1] <= 9) { buf[1] += '0'; } else { buf[1] += 'A' - 10; }
        buf[2] = u8(i & 0x0f);
        if (buf[2] <= 9) { buf[2] += '0'; } else { buf[2] += 'a' - 10; }
        buf[3] = 0xff;

        res = 0xff;
        vrfyeq_(3,algo::UnescapeC(buf_val->val,4,res));
        vrfyeq_(i,res);

        buf[0] = 'X';
        res = 0xff;
        vrfyeq_(3,algo::UnescapeC(buf_val->val,4,res));
        vrfyeq_(i,res);

        // w/o leading zero
        if (buf[1]==0) {
            buf[0] = 'x';
            memmove(&buf[1],&buf[2],2);
            res = 0xff;
            vrfyeq_(2,algo::UnescapeC(buf_val->val,4,res));
            vrfyeq_(i,res);
            buf[0] = 'X';
            res = 0xff;
            vrfyeq_(2,algo::UnescapeC(buf_val->val,4,res));
            vrfyeq_(i,res);
        }
    }
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_ParseURL1() {
    {
        URL str;
        vrfy(URL_ReadStrptrMaybe(str, "http://x:y@a:1<-0.0.0.0/x"), algo_lib::_db.errtext);
        vrfyeq_(str.username, "x");
        vrfyeq_(str.password, "y");
        vrfyeq_(str.server, "a");
        vrfyeq_(str.port, 1);
        vrfyeq_(str.protocol, "http");
        vrfyeq_(str.host, "0.0.0.0");
        vrfyeq_(str.dir, "/x");
        vrfy(URL_ReadStrptrMaybe(str, "(10.0.10.0,224.0.0.0)"), algo_lib::_db.errtext);
        vrfyeq_(str.source_addr_host, u64(10<<24|0<<16|10<<8|0));
        vrfyeq_(str.server, "224.0.0.0");
        vrfy(URL_ReadStrptrMaybe(str, "<-0.0.0.0"), algo_lib::_db.errtext);
        vrfyeq_(str.host, "0.0.0.0");
    }
    {
        URL test;
        vrfy(URL_ReadStrptrMaybe(test, "ftp://a@b@c.com/dir"), algo_lib::_db.errtext);

        vrfy(URL_ReadStrptrMaybe(test, "a://b:c@d.e:11111~-1.2.3.4/g"), algo_lib::_db.errtext);
        vrfy_(test.protocol == "a");
        vrfy_(test.username == "b");
        vrfy_(test.password == "c");
        vrfy_(test.server == "d.e");
        vrfy_(test.port == 11111);
        vrfy_(test.dir == "/g");
        vrfy_(test.host == "1.2.3.4");
    }
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_PerfParseNum() {
    algo::RnullStr24 str;
    // NUL-terminated by construction
    str = algo::strptr("12345");
    {
        prlog("clear caches...");
        algo::ByteAry xxx;
        Fill(ary_AllocN(xxx, 20*1024*1024), (unsigned char)0xff);
        u64 m = 0;
        frep_(i,ary_N(xxx)) {
            m+=ary_qFind(xxx, i);
        }
        tempstr t;
        t<<m;
    }
    rep_(i,2) {
        u32 len = algo::ch_N(str);

        if (len<=8) {
            u64 c = algo::rdtscp();
            u32 ok=false;
            u64 result=atoi((char*)str.ch);
            c = algo::rdtscp() -c;
            prlog(result<<": "<<c<<" cycles (atoi). ok:"<<ok);
        }

        if (len<=8) {
            u64 c = algo::rdtscp();
            u32 ok;
            u64 result=algo::ParseNum8(algo::ReadBE64(str.ch),len,ok);
            c = algo::rdtscp() -c;
            prlog(result<<": "<<c<<" cycles (ParseNum8). ok:"<<ok);
        }

        {
            u64 c = algo::rdtscp();
            u32 ok;
            u64 result=algo::aParseNum16(str,ok);
            c = algo::rdtscp() -c;
            prlog(result<<": "<<c<<" cycles (aParseNum16). ok:"<<ok);
        }

        if (len<=4) {
            u64 c = algo::rdtscp();
            u32 ok;
            u64 result=algo::ParseNum4(algo::ReadBE32(str.ch),len,ok);
            c = algo::rdtscp() -c;
            prlog(result<<": "<<c<<" cycles (ParseNum4). ok:"<<ok);
        }
    }
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_DirBeg() {
    algo::RemDirRecurse("temp/testdirbeg", true);
    errno_vrfy(0==mkdir("temp/testdirbeg", 0755), "mkdir");
    prlog("Iterate over empty directory (must not pick up ., ..)");
    {
        cstring check;
        ind_beg(algo::Dir_curs,E,"temp/testdirbeg/*") {
            check<<E.filename<<";";
        }ind_end;
        vrfyeq_(check,"");
    }

    algo::StringToFile("something","temp/testdirbeg/.file");

    prlog("Directory with .-file (must see .-file)");
    {
        cstring check;
        ind_beg(algo::Dir_curs,E,"temp/testdirbeg/*.*") {
            check<<E.filename<<";";
        }ind_end;
        vrfyeq_(check,".file;");
    }

    algo::StringToFile("something","temp/testdirbeg/file2");

    prlog("Directory with regular file as well");
    {
        cstring check;
        ind_beg(algo::Dir_curs,E,"temp/testdirbeg/*") {
            check<<E.filename<<";";
        }ind_end;
        vrfy_(check == "file2;.file;" || check == ".file;file2;");
    }

    errno_vrfy(chdir("temp/testdirbeg")==0, "chdir");

    prlog("No directory name (assume ./)");
    {
        cstring check;
        ind_beg(algo::Dir_curs,E,"*") {
            check<<E.filename<<";";
        }ind_end;
        vrfy_(check == "file2;.file;" || check == ".file;file2;");
    }

    errno_vrfy(chdir("..")==0, "chdir");
    algo::RemDirRecurse("temp/testdirbeg", true);
}

void atf_unit::unittest_algo_lib_RemDirRecurse() {
    {
        algo::CreateDirRecurse("temp");
        algo::StringToFile("test", "temp/RemDirRecurse_unrelated");
        vrfyeq_(algo::FileQ("temp/RemDirRecurse_unrelated"), true);

        algo::RemDirRecurse("temp/RemDirRecurse_unrelated", true);//

        vrfyeq_(algo::FileQ("temp/RemDirRecurse_unrelated"), true);//file must exist
        vrfyeq_(unlink("temp/RemDirRecurse_unrelated"), 0);// delete the file
    }

    {
        algo::CreateDirRecurse("temp");
        algo::RemDirRecurse("temp/RemDirRecurse", true);
        algo::CreateDirRecurse("temp/RemDirRecurse");
        vrfyeq_(algo::DirectoryQ("temp/RemDirRecurse"), true);

        algo::RemDirRecurse("temp/RemDirRecurse", true);

        vrfyeq_(algo::DirectoryQ("temp/RemDirRecurse"), false);
    }

    {
        algo::CreateDirRecurse("temp");
        algo::CreateDirRecurse("temp/RemDirRecurse");
        algo::StringToFile("test"        , "temp/RemDirRecurse/unrelated");// this file should not get deleted

        algo::RemDirRecurse("temp/RemDirRecurse", false);// do not remove topmost -- returns true

        vrfyeq_(algo::DirectoryQ("temp/RemDirRecurse"), true);// dir must exist
        vrfyeq_(algo::FileQ("temp/RemDirRecurse/unrelated"), false);// file must not exist
        vrfyeq_(rmdir("temp/RemDirRecurse"), 0);// wipe the dir
    }

    {
        algo::CreateDirRecurse("temp");
        algo::RemDirRecurse("temp/RemDirRecurse", true);
        algo::CreateDirRecurse("temp/RemDirRecurse/");
        algo::CreateDirRecurse("temp/RemDirRecurse2");

        algo::StringToFile("Test 1", "temp/RemDirRecurse/file1");
        algo::StringToFile("Test 2", "temp/RemDirRecurse2/file2");
        vrfyeq_(symlink("../RemDirRecurse2", "temp/RemDirRecurse/dir2"), 0);

        algo::RemDirRecurse("temp/RemDirRecurse", true);

        vrfyeq_(algo::DirectoryQ("temp/RemDirRecurse"), false);
        vrfyeq_(algo::DirectoryQ("temp/RemDirRecurse2"), true); // must exist!

        algo::RemDirRecurse("temp/RemDirRecurse2", true); // delete it too

        vrfyeq_(algo::DirectoryQ("temp/RemDirRecurse2"), false);// must not exist now
    }

    {
        algo::CreateDirRecurse("temp");
        algo::RemDirRecurse("temp/RemDirRecurse", true);
        algo::CreateDirRecurse("temp/RemDirRecurse/subdir/level3");

        algo::StringToFile("Level 1 file", "temp/RemDirRecurse/file1");
        algo::StringToFile("Level 2 file", "temp/RemDirRecurse/subdir/plain-l2");
        algo::StringToFile("Level 3 file", "temp/RemDirRecurse/subdir/level3/plain-l3");
        algo::StringToFile("test"        , "temp/RemDirRecurse_unrelated");// this file should not get deleted

        vrfyeq_(link("temp/RemDirRecurse/subdir/plain-l2", "temp/RemDirRecurse/hardlink1"), 0);
        vrfyeq_(link("temp/RemDirRecurse/file1"          , "temp/RemDirRecurse/subdir/hardlink2"), 0);
        vrfyeq_(symlink("../level3/plain-l3"             , "temp/RemDirRecurse/subdir/softlink2"), 0);
        vrfyeq_(symlink("../subdir/plain-l2"             , "temp/RemDirRecurse/subdir/level3/softlink3"), 0);

        // check that unrelated file was not deleted!
        algo::RemDirRecurse("temp/RemDirRecurse", true);

        vrfyeq_(algo::DirectoryQ("temp/RemDirRecurse"), false);
        vrfyeq_(algo::FileToString("temp/RemDirRecurse_unrelated"), "test");
        algo::DeleteFile("temp/RemDirRecurse_unrelated");
    }
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_ReadModuleId() {
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Tempfile() {
    cstring fname;
    {
        algo_lib::FTempfile tempfile;
        TempfileInitX(tempfile,"unit");
        fname = tempfile.filename;
        vrfyeq_(FileQ(fname), true);
    }

    vrfyeq_(FileQ(fname), false);// check that tempfile was deleted
}

// --------------------------------------------------------------------------------

static void TestNextSep(strptr before, char sep, strptr after, strptr left) {
    strptr actual_after=before,actual_left;
    algo::NextSep(actual_after,sep,actual_left);
    vrfyeq_(actual_left,left);
    vrfyeq_(actual_after,after);
}

void atf_unit::unittest_algo_lib_NextSep() {
    TestNextSep("abc.def" , '.', "def", "abc");
    TestNextSep("abc-def" , '.', "", "abc-def");
    TestNextSep(""        , '.', "", "");
    TestNextSep("."       , '.', "", "");
    TestNextSep(".."      , '.', ".", "");
    TestNextSep("-"       , '.', "", "-");
}

// --------------------------------------------------------------------------------

static void TestI32Dec3Uns(i32 value, strptr str) {
    algo::I32Dec3 num;
    num.value = value;
    cstring out;
    I32Dec3_Print(num,out);
    vrfyeq_(out,str);// prints correctly

    algo::I32Dec3 num2;
    vrfy(I32Dec3_ReadStrptrMaybe(num2,out), algo_lib::_db.errtext);
    vrfyeq_(num,num2);// round trips correctly
}

static void TestI32Dec3(i32 value, strptr str) {
    TestI32Dec3Uns(value,str);
    if (value > 0) {
        TestI32Dec3Uns(-value,tempstr()<<"-"<<str);
    }
}

void atf_unit::unittest_algo_lib_I32Dec3Fmt() {
    TestI32Dec3(0, "0.000");
    TestI32Dec3(1, "0.001");
    TestI32Dec3(10, "0.010");
    TestI32Dec3(100, "0.100");
    TestI32Dec3(999, "0.999");
    TestI32Dec3(1000, "1.000");
    TestI32Dec3(10000, "10.000");
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_OrderID() {
    u64 x = 0x1122334455667788;
    u64 y = be64toh(x);
    vrfy_(y == 0x8877665544332211);
}

// -----------------------------------------------------------------------------

// DecodeNBytes and DecodeNChars take their length from the wire, so a negative length or
// one past the bytes left is refused for every integer type a caller passes.  A refused
// call leaves the buffer and the empty result as they were.
void atf_unit::unittest_algo_lib_DecodeNRange() {
    u8 wire[] = {'a','b','c'};
    algo::memptr result;
    strptr chars;
    // zero bytes: accepted, buffer untouched
    algo::memptr buf(wire,sizeof(wire));
    vrfyeq_(algo::DecodeNBytes(buf,0,result),true);
    vrfyeq_(elems_N(result),0);
    vrfyeq_(elems_N(buf),3);
    // a length inside the buffer, then the whole remainder
    vrfyeq_(algo::DecodeNBytes(buf,1,result),true);
    vrfyeq_(ToStrPtr(result),strptr("a"));
    vrfyeq_(algo::DecodeNBytes(buf,2,result),true);
    vrfyeq_(ToStrPtr(result),strptr("bc"));
    vrfyeq_(elems_N(buf),0);
    // one byte past the end
    buf = algo::memptr(wire,sizeof(wire));
    vrfyeq_(algo::DecodeNBytes(buf,4,result),false);
    vrfyeq_(elems_N(result),0);
    vrfyeq_(elems_N(buf),3);
    // i32 lengths that a signed varint can produce
    vrfyeq_(algo::DecodeNBytes(buf,i32(-1),result),false);
    vrfyeq_(algo::DecodeNBytes(buf,i32(-2147483647-1),result),false);
    // u32 lengths that an unsigned varint can produce
    vrfyeq_(algo::DecodeNBytes(buf,u32(0x80000000),result),false);
    vrfyeq_(algo::DecodeNBytes(buf,u32(0xFFFFFFFF),result),false);
    // the widest lengths a caller can spell
    u64 u64max = ~u64(0);
    vrfyeq_(algo::DecodeNBytes(buf,u64max,result),false);
    vrfyeq_(algo::DecodeNBytes(buf,i64(-1),result),false);
    vrfyeq_(elems_N(buf),3);
    // DecodeNChars answers the same table
    vrfyeq_(algo::DecodeNChars(buf,0,chars),true);
    vrfyeq_(algo::DecodeNChars(buf,3,chars),true);
    vrfyeq_(chars,strptr("abc"));
    buf = algo::memptr(wire,sizeof(wire));
    vrfyeq_(algo::DecodeNChars(buf,4,chars),false);
    vrfyeq_(algo::DecodeNChars(buf,i32(-1),chars),false);
    vrfyeq_(algo::DecodeNChars(buf,u32(0xFFFFFFFF),chars),false);
    vrfyeq_(algo::DecodeNChars(buf,u64max,chars),false);
    vrfyeq_(elems_N(chars),0);
    vrfyeq_(elems_N(buf),3);
}

// -----------------------------------------------------------------------------

// Decode WIRE as a u32 varint into RESULT, and report the bytes taken in NREAD.
static bool DecodeVlcU32(algo::memptr wire, u32 &result, int &nread) {
    algo::memptr buf = wire;
    bool ret = algo::DecodeVLCLEU32(buf,result);
    nread = elems_N(wire) - elems_N(buf);
    return ret;
}

// Decode WIRE as a u64 varint into RESULT, and report the bytes taken in NREAD.
static bool DecodeVlcU64(algo::memptr wire, u64 &result, int &nread) {
    algo::memptr buf = wire;
    bool ret = algo::DecodeVLCLEU64(buf,result);
    nread = elems_N(wire) - elems_N(buf);
    return ret;
}

// A varint names a value that the fixed-width accumulator may not hold, so the decoder
// refuses it: a group shifted past the width, or whose top bits fall off, fails.
// A varint past the width or never terminated leaves the buffer and the result zero.
void atf_unit::unittest_algo_lib_DecodeVLCLERange() {
    u32 v32(0);
    int nread(0);
    // one group per byte; four groups always fit u32
    u8 one32[] = {0x7f};
    vrfyeq_(DecodeVlcU32(algo::memptr(one32,sizeof(one32)),v32,nread),true);
    vrfyeq_(v32,u32(0x7f));
    vrfyeq_(nread,1);
    u8 four32[] = {0xff,0xff,0xff,0x7f};
    vrfyeq_(DecodeVlcU32(algo::memptr(four32,sizeof(four32)),v32,nread),true);
    vrfyeq_(v32,u32(0x0fffffff));
    vrfyeq_(nread,4);
    // the fifth group fits when it is 0x0f or less, which spans u32 to its top
    u8 max32[] = {0xff,0xff,0xff,0xff,0x0f};
    vrfyeq_(DecodeVlcU32(algo::memptr(max32,sizeof(max32)),v32,nread),true);
    vrfyeq_(v32,u32(0xffffffff));
    vrfyeq_(nread,5);
    // a fifth group of zero pads the encoding without naming a wider value
    u8 pad32[] = {0x80,0x80,0x80,0x80,0x00};
    vrfyeq_(DecodeVlcU32(algo::memptr(pad32,sizeof(pad32)),v32,nread),true);
    vrfyeq_(v32,u32(0));
    vrfyeq_(nread,5);
    // 0x10 is the smallest fifth group that does not fit: 2^32 and 2^32+3
    u8 over32[] = {0x80,0x80,0x80,0x80,0x10};
    vrfyeq_(DecodeVlcU32(algo::memptr(over32,sizeof(over32)),v32,nread),false);
    vrfyeq_(v32,u32(0));
    vrfyeq_(nread,0);
    u8 wide32[] = {0x83,0x80,0x80,0x80,0x10};
    vrfyeq_(DecodeVlcU32(algo::memptr(wide32,sizeof(wide32)),v32,nread),false);
    vrfyeq_(v32,u32(0));
    vrfyeq_(nread,0);
    // a sixth group is past the width whatever it holds
    u8 six32[] = {0x80,0x80,0x80,0x80,0x80,0x01};
    vrfyeq_(DecodeVlcU32(algo::memptr(six32,sizeof(six32)),v32,nread),false);
    vrfyeq_(nread,0);
    // ten and eleven groups are refused for the same reason, small value or not
    u8 ten32[] = {0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x01};
    vrfyeq_(DecodeVlcU32(algo::memptr(ten32,sizeof(ten32)),v32,nread),false);
    vrfyeq_(nread,0);
    u8 eleven32[] = {0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x01};
    vrfyeq_(DecodeVlcU32(algo::memptr(eleven32,sizeof(eleven32)),v32,nread),false);
    vrfyeq_(nread,0);
    // a varint the buffer never terminates
    u8 cut32[] = {0x80,0x80};
    vrfyeq_(DecodeVlcU32(algo::memptr(cut32,sizeof(cut32)),v32,nread),false);
    vrfyeq_(nread,0);
    // the u32 zigzag decoder answers the same table and consumes nothing
    algo::memptr zbuf(wide32,sizeof(wide32));
    i32 z32(1);
    vrfyeq_(algo::DecodeVLCLEI32Z(zbuf,z32),false);
    vrfyeq_(z32,0);
    vrfyeq_(elems_N(zbuf),5);
    // nine groups always fit u64
    u64 v64(0);
    u8 one64[] = {0x01};
    vrfyeq_(DecodeVlcU64(algo::memptr(one64,sizeof(one64)),v64,nread),true);
    vrfyeq_(v64,u64(1));
    vrfyeq_(nread,1);
    u8 nine64[] = {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x7f};
    vrfyeq_(DecodeVlcU64(algo::memptr(nine64,sizeof(nine64)),v64,nread),true);
    vrfyeq_(v64,u64(0x7fffffffffffffff));
    vrfyeq_(nread,9);
    // the tenth group fits when it is 0x01, which spans u64 to its top
    u8 max64[] = {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x01};
    vrfyeq_(DecodeVlcU64(algo::memptr(max64,sizeof(max64)),v64,nread),true);
    vrfyeq_(v64,~u64(0));
    vrfyeq_(nread,10);
    // 0x02 is the smallest tenth group that does not fit
    u8 over64[] = {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x02};
    vrfyeq_(DecodeVlcU64(algo::memptr(over64,sizeof(over64)),v64,nread),false);
    vrfyeq_(v64,u64(0));
    vrfyeq_(nread,0);
    // an eleventh group is past the width, and shifting by it is not defined
    u8 eleven64[] = {0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x01};
    vrfyeq_(DecodeVlcU64(algo::memptr(eleven64,sizeof(eleven64)),v64,nread),false);
    vrfyeq_(v64,u64(0));
    vrfyeq_(nread,0);
    // a varint the buffer never terminates
    u8 cut64[] = {0x80};
    vrfyeq_(DecodeVlcU64(algo::memptr(cut64,sizeof(cut64)),v64,nread),false);
    vrfyeq_(nread,0);
    // the u64 zigzag decoder answers the same table and consumes nothing
    algo::memptr zbuf64(eleven64,sizeof(eleven64));
    i64 z64(1);
    vrfyeq_(algo::DecodeVLCLEI64Z(zbuf64,z64),false);
    vrfyeq_(z64,0);
    vrfyeq_(elems_N(zbuf64),11);
}

// Count the varint bytes of values at each byte boundary with VLCLEU64Bytes, and check
// that each count equals the bytes EncodeVLCLEU64 writes and the expected length.
void atf_unit::unittest_algo_lib_VLCLEU64Bytes() {
    u64 value[] = {0, 127, 128, 16383, 16384, u64(1) << 63, ~u64(0)};
    int nbyte[] = {1, 1, 2, 2, 3, 10, 10};
    for (int i = 0; i < int(sizeof(value) / sizeof(value[0])); i++) {
        algo::ByteAry buf;
        algo::EncodeVLCLEU64(buf, value[i]);
        vrfyeq_(algo::VLCLEU64Bytes(value[i]), nbyte[i]);
        vrfyeq_(i64(algo::VLCLEU64Bytes(value[i])), ary_N(buf));
    }
}

// -----------------------------------------------------------------------------

// The Dec reader refuses a string whose scaled value exceeds the field's type, and
// reads the type's own extremes, the signed minimum included.  Digits past the scale
// are dropped, and an unsigned field refuses a leading minus.
void atf_unit::unittest_algo_lib_DecReadRange() {
    algo::U16Dec2 dec16;
    vrfyeq_(value_ReadStrptrMaybe(dec16,"655.35"),true);
    vrfyeq_(dec16.value,65535);
    vrfyeq_(value_ReadStrptrMaybe(dec16,"700.00"),false);
    algo::U32Dec1 dec32;
    vrfyeq_(value_ReadStrptrMaybe(dec32,"429496729.5"),true);
    vrfyeq_(dec32.value,4294967295);
    vrfyeq_(value_ReadStrptrMaybe(dec32,"429496729.6"),false);
    algo::U64Dec2 dec64;
    vrfyeq_(value_ReadStrptrMaybe(dec64,"184467440737095516.15"),true);
    vrfyeq_(dec64.value,u64(18446744073709551615ULL));
    vrfyeq_(value_ReadStrptrMaybe(dec64,"184467440737095516.16"),false);
    vrfyeq_(value_ReadStrptrMaybe(dec64,"495765611597143987"),false);
    vrfyeq_(value_ReadStrptrMaybe(dec64,"276701161105643274.00"),false);
    vrfyeq_(dec64.value,u64(18446744073709551615ULL));
    algo::I64Dec2 dec64s;
    vrfyeq_(value_ReadStrptrMaybe(dec64s,"92233720368547758.07"),true);
    vrfyeq_(dec64s.value,i64(9223372036854775807LL));
    vrfyeq_(value_ReadStrptrMaybe(dec64s,"92233720368547758.08"),false);
    vrfyeq_(value_ReadStrptrMaybe(dec64s,"431955459045440910"),false);
    vrfyeq_(value_ReadStrptrMaybe(dec64s,"-431955459045440910"),false);
    vrfyeq_(dec64s.value,i64(9223372036854775807LL));
    vrfyeq_(value_ReadStrptrMaybe(dec64s,"-92233720368547758.08"),true);
    vrfyeq_(dec64s.value,i64(-9223372036854775807LL-1));
    vrfyeq_(value_ReadStrptrMaybe(dec64s,"-92233720368547758.09"),false);
    vrfyeq_(dec64s.value,i64(-9223372036854775807LL-1));
    algo::I32Dec1 dec32s;
    vrfyeq_(value_ReadStrptrMaybe(dec32s,"214748364.7"),true);
    vrfyeq_(dec32s.value,2147483647);
    vrfyeq_(value_ReadStrptrMaybe(dec32s,"214748364.8"),false);
    vrfyeq_(value_ReadStrptrMaybe(dec32s,"-214748364.8"),true);
    vrfyeq_(dec32s.value,i32(-2147483647-1));
    vrfyeq_(value_ReadStrptrMaybe(dec32s,"-214748364.85"),true);
    vrfyeq_(dec32s.value,i32(-2147483647-1));
    vrfyeq_(value_ReadStrptrMaybe(dec32s,"-214748364.9"),false);
    vrfyeq_(value_ReadStrptrMaybe(dec32s,"-2147483648"),false);
    vrfyeq_(dec32s.value,i32(-2147483647-1));
    // the printed minimum reads back as the same value
    tempstr out;
    value_Print(dec32s,out);
    vrfyeq_(out,strptr("-214748364.8"));
    algo::I32Dec1 dec32back;
    vrfyeq_(value_ReadStrptrMaybe(dec32back,out),true);
    vrfyeq_(dec32back.value,dec32s.value);
    // an unsigned field refuses a leading minus
    vrfyeq_(value_ReadStrptrMaybe(dec16,"-1.00"),false);
    vrfyeq_(value_ReadStrptrMaybe(dec32,"-1.0"),false);
}

// -----------------------------------------------------------------------------

// SetDoubleMaybe stores the value rounded to the nearest scaled integer, so it accepts
// half a unit past each end of the range and refuses a value that rounds beyond it.
void atf_unit::unittest_algo_lib_DecSetDoubleRange() {
    algo::I32Dec1 dec32;
    vrfyeq_(value_SetDoubleMaybe(dec32,214748364.7),true);
    vrfyeq_(dec32.value,2147483647);
    vrfyeq_(value_SetDoubleMaybe(dec32,214748364.74),true);
    vrfyeq_(dec32.value,2147483647);
    vrfyeq_(value_SetDoubleMaybe(dec32,-214748364.8),true);
    vrfyeq_(dec32.value,-2147483648);
    vrfyeq_(value_SetDoubleMaybe(dec32,-214748364.84),true);
    vrfyeq_(dec32.value,-2147483648);
    vrfyeq_(value_SetDoubleMaybe(dec32,-214748364.9),false);
    vrfyeq_(value_SetDoubleMaybe(dec32,-300000000.0),false);
    algo::U16Dec2 dec16;
    vrfyeq_(value_SetDoubleMaybe(dec16,655.35),true);
    vrfyeq_(dec16.value,65535);
    vrfyeq_(value_SetDoubleMaybe(dec16,655.4),false);
    vrfyeq_(value_SetDoubleMaybe(dec16,-0.004),true);
    vrfyeq_(dec16.value,0);
    vrfyeq_(value_SetDoubleMaybe(dec16,-0.01),false);
    algo::I64Dec1 dec64;
    vrfyeq_(value_SetDoubleMaybe(dec64,922337203685477580.8),false);
    vrfyeq_(value_SetDoubleMaybe(dec64,-922337203685477580.8),false);
    vrfyeq_(value_SetDoubleMaybe(dec64,1e30),false);
    vrfyeq_(value_SetDoubleMaybe(dec64,-1e30),false);
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_IntPrice() {
    // start with integer
    algo::I64Dec4 price4 = algo::I64Dec4(i64(50000));
    vrfy_(price4.value == 50000);
    vrfy_(value_GetDouble(price4) == 5);

    // same, with double as the source
    algo::I64Dec4 price4_2;
    value_qSetDouble(price4_2, 5.0);
    vrfy_(value_GetDouble(price4_2) == 5);

    // have to get the same result
    vrfy_(price4==price4_2);
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Keyval() {
    cstring str;
    str<<Keyval("a",0);      vrfyeq_(str,"a:0");// integer
    str<<Keyval("b","blah"); vrfyeq_(str,"a:0  b:blah");// space + string
    str<<Keyval("c","");     vrfyeq_(str,"a:0  b:blah  c:\"\"");// empty string
    str<<Keyval("","d");     vrfyeq_(str,"a:0  b:blah  c:\"\"  d");// no name
    str<<Keyval("e"," ");    vrfyeq_(str,"a:0  b:blah  c:\"\"  d  e:\" \"");// quoted
}

// -----------------------------------------------------------------------------

static i64 GetInode(strptr fname) {
    struct stat st;
    algo::ZeroBytes(st);
    (void)stat(Zeroterm(tempstr()<<fname),&st);
    return st.st_ino;
}

// -----------------------------------------------------------------------------

static i64 GetMode(strptr fname) {
    struct stat st;
    algo::ZeroBytes(st);
    (void)stat(Zeroterm(tempstr()<<fname),&st);
    return st.st_mode;
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_StringToFile() {
    cstring fname;
    fname << "temp/tempfile.1";
    cstring str;
    str<<"test";
    // write string to file
    {
        StringToFile(str, fname, algo_FileFlags_write, false);
        vrfyeq_(FileToString(fname), str);
    }
    // append string to file
    {
        StringToFile(str, fname, algo_FileFlags_append, false);
        vrfyeq_(FileToString(fname), "testtest");
    }
    // use tempfile
    {
        i64 inode=GetInode(fname);
        (void)chmod(Zeroterm(fname),0642);// change mode
        bool ok =SafeStringToFile(str, fname);// file had 'testtest', replacing it with 'test'

        vrfyeq_(ok,true);
        vrfyeq_(FileToString(fname), "test");// yep, it's there
        i64 inode2=GetInode(fname);
        vrfyeq_(GetMode(fname) & 0x1ff,0642);// mode should have been preserved
        vrfyeq_(inode==inode2, false);// inode changed -- tempfile was used


        ok =SafeStringToFile(str, fname);// save same string to file
        vrfyeq_(FileToString(fname), "test");// yep, it's there
        i64 inode3=GetInode(fname);
        vrfyeq_(ok,true);
        vrfyeq_(inode2==inode3, true);// inode should not have changed because no save occured

        ok = SafeStringToFile("test2",fname); // new string to file
        vrfyeq_(FileToString(fname),"test2");// must be there
    }
}

// --------------------------------------------------------------------------------

// Check that a failed rename in SafeStringToFile, forced by making the target a
// directory, reports failure and removes the mkstemp tempfile.
void atf_unit::unittest_algo_lib_SsfRenameFail() {
    strptr target("temp/algo_lib_ssf_renamefail");
    // the tempfile is <target>-XXXXXX, so both scans derive their glob from the target and
    // the leak check cannot pass vacuously
    tempstr pattern;
    pattern << target << "-*";
    // clean droppings of a previous failed run, collecting first and deleting after the
    // walk, because an unlink mid-walk can make Dir_curs skip entries
    cstring stale;
    ind_beg(algo::Dir_curs,entry,pattern) {
        stale << entry.pathname << eol;
    }ind_end;
    ind_beg(algo::Line_curs,line,stale) {
        (void)DeleteFile(line);
    }ind_end;
    CreateDirRecurse(target);
    bool ok = SafeStringToFile("test",target);
    vrfyeq_(ok,false);
    bool leaked = false;
    ind_beg(algo::Dir_curs,entry,pattern) {
        (void)entry;
        leaked = true;
    }ind_end;
    vrfyeq_(leaked,false);
    (void)RemDirRecurse(target,true);
}

// --------------------------------------------------------------------------------

static void TestU128PrintHex(u128 num, bool prefix, strptr result) {
    cstring str;
    u128_PrintHex(num, str, prefix);
    vrfyeq_(str, result);
}

void atf_unit::unittest_algo_lib_U128PrintHex() {
    TestU128PrintHex(0, true, "0X0");
    TestU128PrintHex(0, false, "0");
    TestU128PrintHex(-1, false, "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF");
    TestU128PrintHex(0x123456789ABCDEF, false, "123456789ABCDEF");
    TestU128PrintHex(0x123456789ABCDEF0, false, "123456789ABCDEF0");
    TestU128PrintHex(1, false, "1");
    TestU128PrintHex(0x10000000000000, false, "10000000000000");
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_FileToString() {
    algo::CreateDirRecurse("temp");

    // test basic operation
    {
        algo_lib::FTempfile tempfile;
        TempfileInitX(tempfile,"x");

        cstring str("blah\n");
        StringToFile(str,tempfile.filename);
        vrfy_(FileToString(tempfile.filename) == str);
    }

    // a file that holds a zero byte: FileToBytes returns every byte, and FileToString the
    // text before the zero
    {
        algo_lib::FTempfile tempfile;
        TempfileInitX(tempfile,"x");
        cstring bytes(strptr("\037\213\010\000tar",7));
        StringToFile(bytes,tempfile.filename);
        vrfyeq_(ch_N(FileToBytes(tempfile.filename)), 7);
        vrfy_(FileToBytes(tempfile.filename) == bytes);
        vrfy_(FileToString(tempfile.filename) == strptr("\037\213\010",3));
    }

#ifdef __linux__
    // check that FileToString can read /proc/cpuinfo
    // mac doesn't have these files.
    vrfyeq_(algo::FileToString("/proc/iomem")
            ,SysEval("cat /proc/iomem",FailokQ(true)));
#endif
}

// --------------------------------------------------------------------------------

static void TestIpmask(strptr str, bool valid) {
    vrfyeq_(algo_lib::IpmaskValidQ(str),valid);
}

void atf_unit::unittest_algo_lib_CheckIpmask() {
    TestIpmask("170.19.56.1/32", true);
    TestIpmask("0.0.0.0/0", true);
    TestIpmask("10.148.115.64/27", true);
    TestIpmask("10.148.114.0/23", true);
    TestIpmask("10.148.115.0/23", false);
    TestIpmask("170.19.56.0/0", false);
    TestIpmask("170.19.56.0/1", false);
    TestIpmask("170.19.56.0/10", false);
    TestIpmask("170.19.56.0/", false);
    TestIpmask("170.19.56.0/33", false);
    TestIpmask("10.148.115.68/27", false);
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_TimeConstants() {
    vrfyeq_(algo::SECS_PER_DAY * 1000, algo::MSECS_PER_DAY);
    vrfyeq_(algo::SECS_PER_HOUR * 24, algo::SECS_PER_DAY);
    vrfyeq_(algo::SECS_PER_MIN * 60, algo::SECS_PER_HOUR);
    vrfyeq_(algo::UNTIME_PER_MSEC * 1000, algo::UNTIME_PER_SEC);
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Datecache() {
    algo::UnTime from;
    algo::UnTime to;
    vrfy_(UnTime_ReadStrptrMaybe(from,"2016/01/01 00:00:00"));
    vrfy_(UnTime_ReadStrptrMaybe(to,"2016/31/31 23:59:59"));
    algo::DateCache cache;
    while (from < to) {
        vrfy_(DateCache_LocalDate(cache,from) == LocalDate(from));
        from.value += algo::UNTIME_PER_SEC * 60 * 15; // 15 minutes at a time.
    }
    u64 c=0;
    DO_PERF_TEST("LocalDate",c+=LocalDate(from).value);
    DO_PERF_TEST("DateCache_LocalDate",c+=DateCache_LocalDate(cache,from).value);
    prlog(c);
}

// --------------------------------------------------------------------------------

template<class T> inline void TestCmp(i32 (*fcn)(T,T)) {
    vrfy_(fcn(0,1) < 0);
    vrfy_(fcn(0,0) == 0);
    vrfy_(fcn(1,0) > 0);

    vrfy_(fcn(10,11) < 0);
    vrfy_(fcn(10,10) == 0);
    vrfy_(fcn(11,10) > 0);
}

void atf_unit::unittest_algo_lib_Cmp() {
    TestCmp<u8>(u8_Cmp);
    TestCmp<u16>(u16_Cmp);
    TestCmp<u32>(u32_Cmp);
    TestCmp<u64>(u64_Cmp);
    TestCmp<u128>(u128_Cmp);
    TestCmp<i8>(i8_Cmp);
    TestCmp<i16>(i16_Cmp);
    TestCmp<i32>(i32_Cmp);
    TestCmp<i64>(i64_Cmp);
    TestCmp<char>(char_Cmp);
    TestCmp<float>(float_Cmp);
    TestCmp<double>(double_Cmp);

    vrfy_(bool_Cmp(false,true)==-1);
    vrfy_(bool_Cmp(true,false)==1);
    vrfy_(bool_Cmp(false,false)==0);
    vrfy_(bool_Cmp(true,true)==0);
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_SchedTime() {
    // TODO
}
// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_StringSubrange() {
    cstring s("tempstr");
    vrfy_(ch_FirstN(s,1) == "t");
    vrfy_(ch_FirstN(s,4) == "temp");
    vrfy_(ch_FirstN(s,100) == "tempstr");

    vrfy_(ch_LastN(s,1) == "r");
    vrfy_(ch_LastN(s,4) == "pstr");
    vrfy_(ch_LastN(s,100) == "tempstr");

    vrfy_(ch_RestFrom(s,0) == "tempstr");
    vrfy_(ch_RestFrom(s,4) == "str");
    vrfy_(ch_RestFrom(s,100) == "");

    vrfy_(ch_GetRegion(s,0,1) == "t");
    vrfy_(ch_GetRegion(s,0,4) == "temp");
    vrfy_(ch_GetRegion(s,0,100) == "tempstr");
    vrfy_(ch_GetRegion(s,1,1) == "e");
    vrfy_(ch_GetRegion(s,1,10) == "empstr");
    vrfy_(ch_GetRegion(s,100,100) == "");
#ifdef WIN32
#pragma warning(push)
#pragma warning(disable:4245) // conversion from int to u32, signed/unsigned mismatch
#endif
    vrfy_(ch_GetRegion(s,-1,-100) == "");
#ifdef WIN32
#pragma warning(pop)
#endif
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Clipped() {
    vrfy_(algo::Clipped(0,0,1) == 0);
    vrfy_(algo::Clipped(-1,0,1) == 0);
    vrfy_(algo::Clipped(1,0,1) == 0);

    vrfy_(algo::Clipped(0,0,1) == 0);
    vrfy_(algo::Clipped(-1,0,1) == 0);
    vrfy_(algo::Clipped(1,0,1) == 0);

    vrfy_(algo::Clipped(1,10) == 1);
    vrfy_(algo::Clipped(10,10) == 9);

    vrfy_(algo::Clippedf(-0.1, 0.0, 1.0) == 0.0);
    vrfy_(algo::Clippedf(0.0, 0.0, 1.0) == 0.0);
    vrfy_(algo::Clippedf(0.1, 0.0, 1.0) == 0.1);
    vrfy_(algo::Clippedf(1.0, 0.0, 1.0) == 1.0);
    vrfy_(algo::Clippedf(1.1, 0.0, 1.0) == 1.0);

    vrfy_(algo::u16_SubClip(1,0)==1);
    vrfy_(algo::u16_SubClip(1,1)==0);
    vrfy_(algo::u16_SubClip(1,2)==0);

    vrfy_(algo::u32_SubClip(1,0)==1);
    vrfy_(algo::u32_SubClip(1,1)==0);
    vrfy_(algo::u32_SubClip(1,2)==0);
    vrfy_(algo::u32_SubClip(1516,~0LL)==0);
    vrfy_(algo::u32_SubClip(UINT_MAX,UINT_MAX)==0);
    vrfy_(algo::u32_SubClip(UINT_MAX,UINT_MAX-1)==1);

    vrfy_(algo::u64_SubClip(1,0)==1);
    vrfy_(algo::u64_SubClip(1,1)==0);
    vrfy_(algo::u64_SubClip(1,2)==0);
    vrfy_(algo::u64_SubClip(1516,ULLONG_MAX)==0);
}

// --------------------------------------------------------------------------------

template<class T> void TestAbs(T t, T result) {
    vrfy_(algo::Abs(t)==result);
}
template<class T> void TestAbs2() {
    TestAbs<T>(0,0);
    TestAbs<T>(-1,1);
    TestAbs<T>(1,1);
}

void atf_unit::unittest_algo_lib_Abs() {
    TestAbs2<i8>();
    TestAbs2<i16>();
    TestAbs2<i32>();
    TestAbs2<i64>();
    TestAbs2<float>();
    TestAbs2<double>();
}

// -----------------------------------------------------------------------------


void atf_unit::unittest_algo_lib_PerfMinMaxAvg() {
}

void atf_unit::unittest_algo_lib_PerfIntrinsics() {
    int temp = 50;
    int accumulator=0;
    prlog(temp);
    DO_PERF_TEST("signed division",accumulator += temp/4);
    DO_PERF_TEST("unsigned division",accumulator += unsigned(temp)/4);
    prlog(accumulator);
}

void atf_unit::unittest_algo_lib_PerfTruncVsFtol() {
    int i=0;
    double x=double(time(NULL));
    prlog(int(double(INT_MAX)));
    prlog(int(double(INT_MAX)+1));
    DO_PERF_TEST("ftol",{i+=int(x); x++;});
    prlog(i);
}

void atf_unit::unittest_algo_lib_PerfParseDouble() {
    {
        strptr data("");
        u32 d;
        prlog("input: "<<data);
        DO_PERF_TEST("u32_ReadStrPtrMaybe",
                     vrfy(u32_ReadStrptrMaybe(d, data), algo_lib::_db.errtext)
                     );
        vrfy_(d==0);
    }
    {
        strptr data("12345678");
        u32 d;
        prlog("input: "<<data);
        DO_PERF_TEST("u32_ReadStrPtrMaybe",
                     vrfy(u32_ReadStrptrMaybe(d, data), algo_lib::_db.errtext)
                     );
        vrfy_(d==12345678);
        char *endptr = data.elems  + data.n_elems;
        DO_PERF_TEST("strtoull",d=strtoull(data.elems,&endptr,10));
        vrfy_(d==12345678);
    }
    {
        strptr data("1234567812345678");
        u64 d;
        prlog("input: "<<data);
        DO_PERF_TEST("u64_ReadStrPtrMaybe",
                     vrfy(u64_ReadStrptrMaybe(d, data), algo_lib::_db.errtext)
                     );
        vrfy_(d==1234567812345678);
        char *endptr = data.elems  + data.n_elems;
        DO_PERF_TEST("strtoull",d=strtoull(data.elems,&endptr,10));
        vrfy_(d==1234567812345678);
    }
    {
        strptr data("1234567812345678");
        u128 d;
        prlog("input: "<<data);
        DO_PERF_TEST("u128_ReadStrPtrMaybe",
                     vrfy(u128_ReadStrptrMaybe(d, data), algo_lib::_db.errtext)
                     );
        vrfy_(d==1234567812345678);
    }
    {
        strptr data("12345678123456781234567812345678");
        u128 d;
        prlog("input: "<<data);
        DO_PERF_TEST("u128_ReadStrPtrMaybe",
                     vrfy(u128_ReadStrptrMaybe(d, data), algo_lib::_db.errtext)
                     );
        vrfy_(d==u128(1234567812345678)*10000000000000000+1234567812345678);
    }
    {
        strptr data("123.1432");
        double d;
        algo::StringIter iter(data);
        DO_PERF_TEST("ParseDouble 123.1432",
                     vrfy(double_ReadStrptrMaybe(d, data), algo_lib::_db.errtext)
                     );
        DO_PERF_TEST("atof",d=atof("123.1432"));
    }
    {
        strptr data("12345");
        int d;
        DO_PERF_TEST("ParseI32 12345",
                     vrfy(i32_ReadStrptrMaybe(d, data), algo_lib::_db.errtext)
                     );
        DO_PERF_TEST("atoi",d=atoi("12345"));
    }
    {
        strptr data("0.1");
        double d;
        algo::StringIter iter(data);
        DO_PERF_TEST("ParseDouble 0.1",
                     vrfy(double_ReadStrptrMaybe(d, data), algo_lib::_db.errtext)
                     );
        DO_PERF_TEST("atof",d=atof("0.1"));
    }
}

namespace atf_unit { // ignore:namespace_block
    inline bool operator >(const atf_unit::Dbl &a, const atf_unit::Dbl &b) {
        return a.val > b.val;
    }
    inline bool operator >(const atf_unit::Cstr &a, const atf_unit::Cstr &b) {
        return ::operator <(a.val, b.val);
    }
}

void atf_unit::unittest_algo_lib_PerfSort() {
    atf_unit::FPerfSort frame;
    frep_(input,5) {
        int N = 100000;
        const char *method = "";
        frep_(i,N) {
            atf_unit::Dbl &elem = orig_Alloc(frame);
            switch(input) {
            case 0: elem.val = algo::double_WeakRandom(1.0); method="random double"; break;
            case 1: elem.val = i; method = "ascending double"; break;
            case 2: elem.val = -i; method = "descending double"; break;
            case 3: elem.val = 0; method="zeros"; break;
            case 4: elem.val = algo::i32_WeakRandom(2); method="zeros and ones"; break;
            }
        }
        frep_(iter,2) {
            sorted_RemoveAll(frame);
            sorted_Addary(frame, orig_Getary(frame));
            u64 c = algo::get_cycles();
            std::sort(frame.sorted_elems, frame.sorted_elems + frame.sorted_n);
            u64 stl_cycles_elem = (algo::get_cycles() - c)/N;

            sorted_RemoveAll(frame);
            sorted_Addary(frame, orig_Getary(frame));
            c = algo::get_cycles();
            sorted_QuickSort(frame);
            u64 amc_cycles_elem = (algo::get_cycles() - c)/N;

            prlog("atf_unit.PerfSort"
                  <<Keyval("method",method)
                  <<Keyval("N",N)
                  <<Keyval("iteration",iter)
                  <<Keyval("stl_cycles_elem",stl_cycles_elem)
                  <<Keyval("amc_cycles_elem",amc_cycles_elem));
        }
    }
}
// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Replscope() {
    {
        algo_lib::Replscope R;
        R.eatcomma=true;
        Set(R,"$xyz","y");
        vrfy_(Subst(R, "") == "");    // empty substitution
        vrfy_(Subst(R, "[$xyz]") == "[y]");    // simple substitution
        Set(R, "$abc", "$xyz");
        vrfy_(Subst(R,"$abc") == "y");    // Set with evaluation

        Set(R, "$abc", "$xyz", false);
        vrfy_(Subst(R,"$abc") == "$xyz");    // Set without evaluation

        Set(R,"$testvar","z");
        // back-to-back substitutions
        // end-of-string substitution
        vrfyeq_(Subst(R,"$xyz$testvar$xyz"), "yzy");
        vrfyeq_(Subst(R,"$xyz$bad$xyz"), "y$bady");    // failed substitution -- variable is left in place
        R.strict=2;
        Set(R, "$empty", "");
        vrfyeq_(Subst(R,"$empty, blah"), "blah");    // comma-eating
        eatcomma_Set(R,false);
        vrfyeq_(Subst(R,"$empty, blah"), ", blah");    // no comma-eating
    }

    // Check $$
    {
        algo_lib::Replscope R;
        R.eatcomma=false;
        Set(R, "$$", "$");
        vrfyeq_(Subst(R,"$$HOME"), "$HOME");// dollar-substitution
    }

    // Other cases
    {
        algo_lib::Replscope R;
        Set(R, "$var1", "blah");
        Set(R, "$var12", "foo");
        vrfyeq_(Subst(R,"$var12"), "blah2");// minimal match
        vrfyeq_(Subst(R,"$var"), "$var");// no match
        vrfyeq_(Subst(R,"$var$var1"), "$varblah");// first substitution fails, second succeeds
        vrfyeq_(Subst(R,"${var12}"), "foo");// curly syntax near end of string
        vrfyeq_(Subst(R,"${var12}x"), "foox");// curly syntax inside string
        vrfyeq_(Subst(R,"${var12"), "${var12");// unclosed curly
    }
}

// -----------------------------------------------------------------------------


void atf_unit::unittest_algo_lib_ReplscopeSharedPrefix() {
    // Check that adding a prefix of another variable fails
    {
        algo_lib::Replscope R;
        R.strict=2;
        Set(R,"$xyz","");
        bool good=false;
        try {
            Set(R,"$xy","");
        }  catch (...) {
            good=true;
        }
        vrfy(good, "new prefix was not detected");
    }

    // Check that adding a variable whose prefix is already added, fails
    {
        algo_lib::Replscope R;
        R.strict=2;
        Set(R,"$xy","");
        bool good=false;
        try {
            Set(R,"$xyz","");
        }  catch (...) {
            good=true;
        }
        vrfy(good, "old prefix was not detected");
    }
}

// -----------------------------------------------------------------------------

#include <set>


typedef std::multiset<int> Numset;


static void InsertNumber(i32 num){
    atf_unit::FNumber& fnum = atf_unit::number_Alloc();
    fnum.num = num;
    number_XrefMaybe(fnum);
}

static void IncrementingInsert(int num){
    for(int i = 0; i < num; ++i){
        InsertNumber(i);
    }
}

static void IncrementingInsertSet(int n, Numset& numset){
    for(int i = 0; i < n; ++i){
        //atf_unit::atf_unit::number_Alloc();
        numset.insert(i);
    }
}

static i32 IterateAvl(){
    i32 res = 0;
    ind_beg(atf_unit::_db_tr_number_curs, num, atf_unit::_db){
        res += num.num;
    }ind_end;
    return res;
}

static i32 IterateSet(Numset& numset){
    i32 res = 0;
    Numset::const_iterator it = numset.begin();
    Numset::const_iterator end = numset.end();
    for(; it != end; ++it){
        res += *it;
    }
    return res;
}


static int FindAvl(){
    int res = 0;
    for(int i = 0; i < 10000; ++i){
        res += atf_unit::tr_number_FirstGe(i) == NULL ? 0 : 1;
    }
    return res;
}

static int FindSet(Numset& numset){
    Numset::const_iterator it;;
    Numset::const_iterator end = numset.end();
    int res = 0;
    for(int i = 0; i < 10000; ++i){
        it = numset.find(i);
        res += it == end ? 0 : 1;
    }
    return res;
}

static void RandomInsertAvl(int n){
    for(int i = 0 ; i < n; ++i){
        InsertNumber(algo::i32_WeakRandom(n));
    }
}

static void RandomInsertSet(int n, Numset& numset){
    for(int i = 0 ; i < n; ++i){
        numset.insert(algo::i32_WeakRandom(n));
    }
}

static void RemoveSet(int n, Numset& numset){
    for(int i = 0 ; i < n; ++i){
        numset.erase(numset.begin());
    }
}

static void RemoveAvl(int n){
    for(int i = 0 ; i < n; ++i){
        atf_unit::tr_number_Remove(*atf_unit::tr_number_First());
    }
}

void atf_unit::unittest_algo_lib_AvlvsMap(){
    //number_Reserve(10000);
    int n = 10000;
    i64 c = algo::get_cycles();
    IncrementingInsert(n);
    c = algo::get_cycles() - c;
    prlog("AvlInsert"<< Keyval("n", n)<< Keyval("t(Sec)",algo::ToSecs(algo::SchedTime(c))));
    Numset numset;
    c = algo::get_cycles();
    IncrementingInsertSet(n, numset);
    c = algo::get_cycles() - c;
    prlog("SetInsert"<< Keyval("n", n)<< Keyval("t(Sec)",algo::ToSecs(algo::SchedTime(c))));
    u64 res=0;
    DO_PERF_TEST("AvlIterate",res+=IterateAvl());
    DO_PERF_TEST("SetIterate",res+=IterateSet(numset));
    DO_PERF_TEST("AvlFind",res+=FindAvl());
    DO_PERF_TEST("SetFind",res+=FindSet(numset));

    c = algo::get_cycles();
    RandomInsertAvl(n);
    c = algo::get_cycles() - c;
    prlog("AvlInsertRandom"<< Keyval("n", n)<< Keyval("t(Sec)",algo::ToSecs(algo::SchedTime(c))));
    c = algo::get_cycles();
    RandomInsertSet(n, numset);
    c = algo::get_cycles() - c;
    prlog("SetInsertRandom"<< Keyval("n", n)<< Keyval("t(Sec)",algo::ToSecs(algo::SchedTime(c))));
    DO_PERF_TEST("AvlIterate",res+=IterateAvl());
    DO_PERF_TEST("SetIterate",res+=IterateSet(numset));
    DO_PERF_TEST("AvlFind",res+=FindAvl());
    DO_PERF_TEST("SetFind",res+=FindSet(numset));

    c = algo::get_cycles();
    RemoveAvl(n);
    c = algo::get_cycles() - c;
    prlog("AvlRemove"<< Keyval("n", n)<< Keyval("t(Sec)",algo::ToSecs(algo::SchedTime(c))));
    c = algo::get_cycles();
    RemoveSet(n, numset);
    c = algo::get_cycles() - c;
    prlog("SetRemove"<< Keyval("n", n)<< Keyval("t(Sec)",algo::ToSecs(algo::SchedTime(c))));
}
// --------------------------------------------------------------------------------

#ifndef __CYGWIN__
// Check that SleepMsec gives up after roughly SEC seconds of up to 60 tries.  The upper
// bound adds 100ms of absolute slack for scheduler delay, which does not scale with SEC.
static void CheckSleep(double sec) {
    bool success=false;
    double elapsed=0;
    for (int i=0; i<60 && !success; i++,sleep(1)) {
        algo::SchedTime c(algo::get_cycles());
        algo::SleepMsec(sec*1000.0);
        algo::SchedTime c2(algo::get_cycles());
        elapsed = algo::ElapsedSecs(c,c2);
        success = elapsed >= sec*0.5 && elapsed <= sec*1.5 + 0.1;
        verblog("atf_unit.check_sleep"
                <<Keyval("want",sec)
                <<Keyval("elapsed",elapsed)
                <<Keyval("success",success));
    }
    vrfy(success,tempstr()<<"SleepMsec test failed"
         <<Keyval("want",sec)
         <<Keyval("elapsed",elapsed));
}
#endif

void atf_unit::unittest_algo_lib_Sleep() {
#ifdef __CYGWIN__
    prlog("atf_unit: skipping Sleep test as it sometimes fails under Cygwin");
#else
    CheckSleep(0.01);
    CheckSleep(1.0);
    CheckSleep(2.9);
#endif
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_strptr_Eq() {
    for (int len = 0; len < 200; len++) {
        tempstr a;
        tempstr b;
        for (int i=0; i<len; i++) {
            a << 'x';
            b << 'x';
        }
        for (int i=0; i<len; i++) {
            b.ch_elems[i]='y';
            vrfy_(!strptr_Eq(a,b));
            vrfy_(!StrEqual(a,b,true));
            vrfy_(!StrEqual(a,b,false));

            b.ch_elems[i]='X';
            vrfy_(!strptr_Eq(a,b));
            vrfy_(!StrEqual(a,b,true));
            vrfy_(StrEqual(a,b,false));

            b.ch_elems[i]='x';
            vrfy_(strptr_Eq(a,b));
            vrfy_(StrEqual(a,b,true));
            vrfy_(StrEqual(a,b,false));
        }
    }
}

// -----------------------------------------------------------------------------

static void CheckSysEval(strptr cmd, strptr expect_output, int limit, bool expect_success) {
    bool test_ok=true;
    cstring out;
    // test command
    try {
        out=SysEval(cmd,FailokQ(true),limit);
        test_ok = out==expect_output;
        out="";
    } catch(algo_lib::ErrorX &) {
        test_ok=expect_success==false;
    }
    // re-test same command with FailokQ(false)
    if (test_ok && !expect_success) {
        try {
            out=SysEval(cmd,FailokQ(false),limit);
            test_ok = false;// must have thrown!!
        } catch(algo_lib::ErrorX &) {
            test_ok = true;
        }
    }
    vrfy(test_ok,
         tempstr("syseval_fail")
         <<Keyval("cmd",cmd)
         <<Keyval("expect_output",expect_output)
         <<Keyval("output",out)
         <<Keyval("limit",limit));
}

void atf_unit::unittest_algo_lib_SysEval() {
    CheckSysEval("printf %s blah","blah",10,true);
    CheckSysEval("printf %s longstring","",1,false);// will fail because of output limit
    CheckSysEval("cat /dev/zero","",100000,false);// will fail because of output limit
    CheckSysEval("false","",100000,false);// will fail
    CheckSysEval("echo blah; false","blah\n",100000,true);// fail_ok + nonzero exit returns captured output
    CheckSysEval("echo blah","blah\n",5,true);// check newline
    int status = -1;
    vrfy(SysEval("exit 7",FailokQ(true),100000,false,&status)=="" && status==7*256
         ,"syseval_status: silent nonzero exit must be reported via out_status");
    vrfy(SysEval("printf ok",FailokQ(true),100000,false,&status)=="ok" && status==0
         ,"syseval_status: successful run must report status 0");

}

#ifndef WIN32
// Do nothing: a handler whose only effect is to interrupt a blocking call.
static void SysEvalEintrHandler(int) {
}
#endif

// Interrupt SysEval's read with a signal, and check that the output arrives whole:
// 1. Install a SIGALRM handler without SA_RESTART, so a blocking read returns EINTR,
//    and set the real-time timer to fire after 200 milliseconds.
// 2. Run `sleep 1; echo done` through SysEval, so the read is blocked when the
//    signal arrives.
// 3. Restore the old timer and SIGALRM action, and check that the output is `done`.
void atf_unit::unittest_algo_lib_SysEvalEintr() {
#ifndef WIN32
    struct sigaction act;
    struct sigaction old;
    algo::ZeroBytes(act);
    act.sa_handler = SysEvalEintrHandler;
    sigemptyset(&act.sa_mask);
    vrfy_(sigaction(SIGALRM, &act, &old) == 0);
    struct itimerval itv;
    struct itimerval oldtick;
    algo::ZeroBytes(itv);
    itv.it_value.tv_usec = 200000;
    vrfy_(setitimer(ITIMER_REAL, &itv, &oldtick) == 0);
    tempstr out(SysEval("sleep 1; echo done", FailokQ(true)));
    vrfy_(setitimer(ITIMER_REAL, &oldtick, NULL) == 0);
    vrfy_(sigaction(SIGALRM, &old, NULL) == 0);
    vrfyeq_(out, "done\n");
#endif
}

// --------------------------------------------------------------------------------

static void TestTrimZeros(strptr const_str, strptr result) {
    tempstr str(const_str);
    strptr buf(str);
    algo::strptr_TrimZerosRight(buf);
    vrfy_(buf==result);
}

void atf_unit::unittest_algo_lib_TrimZerosRight() {
    TestTrimZeros(""          , "");
    TestTrimZeros("0"         , "0");
    TestTrimZeros("0.1"       , "0.1");
    TestTrimZeros("0.0"       , "0");
    TestTrimZeros("12345.000" , "12345");
    TestTrimZeros("-0"        , "-0");// not touched
    TestTrimZeros(".0"        , "0");
    TestTrimZeros("-.0"       , "0");
    TestTrimZeros("-0.0"      , "-0");
    TestTrimZeros("-10.0"     , "-10");
}

// --------------------------------------------------------------------------------

static void TestPrintWithCommas(strptr str, strptr result) {
    tempstr out;
    algo::strptr_PrintWithCommas(str,out);
    vrfy_(out==result);
}

void atf_unit::unittest_algo_lib_PrintWithCommas() {
    TestPrintWithCommas("0","0");
    TestPrintWithCommas("11","11");
    TestPrintWithCommas("222","222");
    TestPrintWithCommas("3333","3,333");
    TestPrintWithCommas("4567.3","4,567.3");
    TestPrintWithCommas("4567.3","4,567.3");
    TestPrintWithCommas("12341234123412341234123412341234","12,341,234,123,412,341,234,123,412,341,234");
    TestPrintWithCommas("2341234123412341234123412341234","2,341,234,123,412,341,234,123,412,341,234");
    TestPrintWithCommas("1.11111","1.11111");
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_FTruncate() {
    cstring s("1234567890");
    strptr fname("temp/truncated");
    DeleteFile(fname);
    StringToFile(s,fname);
    {
        algo::Fildes fildes=OpenWrite(fname,algo_FileFlags_append);
        TruncateFile(fildes,4);
        close(fildes.value);
        vrfy_(FileToString(fname) == "1234");
    }
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_GetCpuHz() {
    prlog("cpu hz: "<<algo::get_cpu_hz_int());
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_flock() {
    algo::Fildes fd1= algo::OpenWrite("lock/file1");
    vrfy_(ValidQ(fd1));
    algo::Fildes fd2= algo::OpenWrite("lock/file1");
    vrfy_(ValidQ(fd1));
    vrfy_(fd1.value != fd2.value);

    vrfy_(flock(fd1.value,LOCK_NB|LOCK_EX)==0);

    // exclusive lock should fail on the second file
    vrfy_(flock(fd2.value,LOCK_NB|LOCK_EX)==-1);

    // unlock via fd1
    vrfy_(flock(fd1.value,LOCK_UN)==0);

    // lock via fd2 -- must succeed
    vrfy_(flock(fd2.value,LOCK_NB|LOCK_EX)==0);

    close(fd1.value);
    close(fd2.value);
}
// --------------------------------------------------------------------------------

static void ShowVal(i64 val, U128 u128val) {
    (void)val;
    (void)u128val;
    // TODO
    // prerr(Keyval("val",val)
    //       <<Keyval("u128val",u128val));
}
#define vrfy_x(a,b) if (!(a)) { ShowVal(b,U128(b)); vrfy(0,#a); }

// Test that construging is the same as assigning
// And that resulting value matches
static void U128TestConstruct(i64 val) {
    if (val >= 0 && val <= 0x7fffffff) {
        U128 x = U128(u32(val));
        U128 y;
        y=val;
        vrfy_(u32(x)==val);
        vrfy_(u32(y)==val);
    }
    if (val > -0x7fffffff && val < 0x7fffffff) {
        U128 x = U128(i32(val));
        U128 y;
        y=val;
        vrfy_(i32(x)==val);
        vrfy_(i32(y)==val);
    }
    if (val > -0x7fffffffffffffff && val < 0x7fffffffffffffff) {
        U128 x = U128(i64(val));
        U128 y;
        y=val;
        vrfy_(u64(x)==u64(val));
        vrfy_(u64(y)==u64(val));
    }
}

static void u128_TestSmallIntConvert(i64 val) {
    // true for all numbers
    vrfy_x(U128(val) == U128(val), val);
    vrfy_x(U128(val) != U128(val+1), val);
    vrfy_x(U128(val) != u32(val+1), val);// always differs
    vrfy_x(U128(val) != u64(val+1), val);// always differs
    vrfy_x(u32(val+1) != U128(val), val);// always differs
    vrfy_x(u32(val+1) != U128(val), val);// always differs
    vrfy_x(U128(val) == U128(val), val);
    vrfy_x(U128(val) == ~~U128(val), val);

    if (val>=0) {
        // initialize to a value and read that value back
        vrfy_x(U128(u32(val)) == u32(val), val);
        vrfy_x(U128(u64(val)) == u64(val), val);
        // test with u128 on the right
        vrfy_x(u32(val) == U128(u32(val)), val);
        vrfy_x(u64(val) == U128(u64(val)), val);
    }
    if (val < 0) {
        // construct u128, convert back to unsigne,d test
        vrfy_x(-U128(i32(val)) == u32(-val), val);
        vrfy_x(-U128(i64(val)) == u64(-val), val);
    }
    U128TestConstruct(val);
    if (val > -0x7fffffff && val < 0x7fffffff) {
        // construct from i32 same as from i64
        vrfy_x(U128(i32(val)) == U128(i64(val)), val);
    }
    if (val >= 0 && val < 0x7fffffffffffffff) {
        for (int shift=0; shift<64; shift++) {
            vrfy_x((U128(val)>>shift)  == (u64(val)>>shift),val); // shifted right
        }
        vrfy_x(U128(val)   <  U128(val+1), val); // u128 vs u128
        vrfy_x(U128(val+1) >  U128(val), val);   // u128 vs u128
        vrfy_x(u64(U128(val))   <  u64(val+1), val);             // u128 vs i64
        // not supported
        vrfy_x(i64(val+1)             >  i64(u64(U128(val))), val);   // i64 vs u128

        vrfy_x(!(U128(val) <  U128(val)), val);  // number against itself
        vrfy_x(!(U128(val) >  U128(val)), val);  // same

        vrfy_x(U128(val)     == U128(val), val);  // number equals itself
        vrfy_x(!(U128(val)   != U128(val)), val); // doesn't differ from itself

        vrfy_x(!(U128(val)   == U128(val+1)), val); // different numbers don't equal
        vrfy_x(!(U128(val+1) == U128(val)), val);   // same

        U128 a = U128(val);
        U128 b = a;
        vrfy_x(a == b,val);
    }
    if (val >= 0 && val < 0x7fffffffffffffff/2) {
        // basic addition
        vrfy_x(U128(val) + U128(val) == U128(val+val), val);
    }
    if (val >= 0 && val < 0x7fffffffffffffff/2) {
        // #AL# TODO
        // division by numberes higher than u32 doesn't work
        for (u64 arg=1; arg <= 0x7fffffffffff; arg = arg*2) {
            // multiply and divide by same number, should get same number back
            vrfy_(U128(val)*arg / arg == U128(val));
            // add and sutract same number - should get the same result
            vrfy_x(U128(val) + U128(arg) - U128(arg) == U128(val), val);
        }
    }
    // conversion to bool
    vrfy_x(bool(U128(val)) == (val!=0), val);
}

static U128 U128Rand() {
    U128 ret;
    for (int i=0; i<8; i++) {
        ret  = (ret<<u32(16)) | rand();
    }
    return ret;
}

void atf_unit::unittest_algo_lib_u128() {
    u128_TestSmallIntConvert(0);
    u128_TestSmallIntConvert(-1);
    u128_TestSmallIntConvert(1);
    u128_TestSmallIntConvert(0x7fffffff);
    u128_TestSmallIntConvert(0xffffffffffffffff);
    u128_TestSmallIntConvert(0x8000000000000000);
    u128_TestSmallIntConvert(0x8000000000000000);

    {
        // set and clear all bits 1 through 127
        U128 a(1);
        for (int i=1; i<=127; i++) {
            U128 b = U128(i64(1)) << i;
            //verblog(Keyval("i",i)<<Keyval("a",a)<<Keyval("b",b));
            vrfy_((a | b)  != a);
            vrfy_((a & ~b) == a);
            vrfy_((a & b) == U128(i32(0)));
            vrfy_(((a | b) & ~b) == a);
            vrfy_((b << 0) == b);
            vrfy_((b >> 0) == b);

            // add = shift left by 1
            vrfy_((U128(1)<<(i-1)) + (U128(1)<<(i-1)) == (U128(1)<<i));
            // so does multiply by 2
            {
                U128 s1_0 = U128(1)<<(i-1);
                U128 s1 = s1_0*u32(2);
                U128 s2 = (U128(1)<<i);
                // verblog("i:"<<i
                //         <<"  s1_0:"<<s1_0
                //         <<"  s1:"<<s1
                //         <<"  s2:"<<s2);
                vrfy_(s1 == s2);
            }
            // non-zero
            vrfy_(bool(U128(1)<<i) == true);
        }
        vrfy_(bool(U128(0)) == false);
    }

    for (int i=0; i<10000; i++) {
        U128 a = U128Rand();
        U128 b = U128Rand();
        // test symmetry of bitwise operators
        vrfy_((a & b) == (b & a));
        vrfy_((a | b) == (b | a));

        vrfy_(U128(u64(a))*U128(u64(b)) / U128(u64(b)) == U128(u64(a)));

        // test that in-place operators match value operators
        {
            U128 c = a;
            c &= b;
            vrfy_(c == (a & b));
        }
        {
            U128 c = a;
            c |= b;
            vrfy_(c == (a | b));
        }
        // shift number left/right, should stay the same
        {
            U128 c(a);
            c<<=1;
            c>>=2;
            c<<=1;
            U128 d(a);
            d = d & ~U128(1);
            d = d & ~(U128(1)<<127);
            vrfy_(c==d);
        }

        // test that shift in-place matches shift by value
        for (int shift=0; shift<128; shift++) {
            U128 c = a;
            c>>=shift;
            vrfy_((a>>i32(shift)) == c);
            vrfy_((a>>u32(shift)) == c);
            vrfy_((a>>u64(shift)) == c);
            c = a;
            c<<=shift;
            vrfy_((a<<i32(shift)) == c);
            vrfy_((a<<u32(shift)) == c);
            vrfy_((a<<u64(shift)) == c);
        }
    }

}
// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Mmap() {
    strptr fname("temp/mmapfile");
    // initial state
    DeleteFile(fname);

    // write string to file
    StringToFile("sample text",fname);
    algo_lib::MmapFile mmapfile;
    algo_lib::FFildes readfd;
    readfd.fd = OpenRead(fname);
    vrfy_(MmapFile_LoadFd(mmapfile,readfd.fd));

    // check that file view sees the string
    vrfy_(mmapfile.text == "sample text");

    // write to file via OS file api
    {
        algo_lib::FFildes writefd;
        writefd.fd = OpenWrite(fname,algo_FileFlags_write|algo_FileFlags_read);
        lseek(writefd.fd.value,0,SEEK_SET);
        ssize_t ret_val = write(writefd.fd.value, "123456", 6);
        (void) ret_val;
    }

    // file mapping should have been updated
    vrfy_(mmapfile.text == "123456 text");
}
// --------------------------------------------------------------------------------

// MountpointQ answers the same with and without a trailing separator: /dev is a mount
// point, and a directory under temp/ is not.
void atf_unit::unittest_algo_lib_MountpointQ() {
    algo::CreateDirRecurse("temp/mountpointq");
    vrfy_(algo::MountpointQ("/dev"));
    vrfy_(algo::MountpointQ("/dev/"));
    vrfy_(!algo::MountpointQ("temp/mountpointq"));
    vrfy_(!algo::MountpointQ("temp/mountpointq/"));
    vrfy_(!algo::MountpointQ("temp/mountpointq-absent"));
}

// -----------------------------------------------------------------------------

// Resolve paths under temp/fullpathmissing whether or not they exist, and check that
// each lands where the kernel would put a file created there.
// 1. Check that an existing path resolves as GetFullPath resolves it.
// 2. Check that a new file, and a new file under missing directories, resolve beneath
//    the real directory, with . and .. taken lexically past the missing part.
// 3. Check that .. leaves the directory for its real parent.
// 4. Check that a link to / takes a new file out of the directory, a relative link
//    stays inside, a dangling link resolves to its target, and .. after a link
//    takes the parent of the link's target.
// 5. Check that a link loop resolves to empty.
void atf_unit::unittest_algo_lib_GetFullPathMissing() {
    algo::RemDirRecurse("temp/fullpathmissing", true);
    algo::CreateDirRecurse("temp/fullpathmissing/sub");
    tempstr base(algo::GetFullPath("temp/fullpathmissing"));
    vrfy_(base != "");
    vrfyeq_(algo::GetFullPathMissing("temp/fullpathmissing/sub"), algo::GetFullPath("temp/fullpathmissing/sub"));
    vrfyeq_(algo::GetFullPathMissing(base), base);
    vrfyeq_(algo::GetFullPathMissing("temp/fullpathmissing/new.txt"), tempstr() << base << "/new.txt");
    vrfyeq_(algo::GetFullPathMissing("temp/fullpathmissing/a/b/../c/./x"), tempstr() << base << "/a/c/x");
    vrfyeq_(algo::GetFullPathMissing("temp/fullpathmissing/../../x"), tempstr() << algo::Pathcomp(base, "/RL/RL") << "/x");
    vrfy_(0 == symlink("/", Zeroterm(tempstr() << base << "/out")));
    vrfy_(0 == symlink("sub", Zeroterm(tempstr() << base << "/rel")));
    vrfy_(0 == symlink("/nonexistent-fullpathmissing/y", Zeroterm(tempstr() << base << "/dangle")));
    vrfy_(0 == symlink("loop", Zeroterm(tempstr() << base << "/loop")));
    vrfyeq_(algo::GetFullPathMissing("temp/fullpathmissing/out/x"), tempstr("/x"));
    // /etc is itself a link on Darwin (to /private/etc), so .. takes the parent of its target
    vrfyeq_(algo::GetFullPathMissing("temp/fullpathmissing/out/etc/../x"), tempstr() << algo::Pathcomp(algo::GetFullPath("/etc"), "/RL") << "/x");
    vrfyeq_(algo::GetFullPathMissing("temp/fullpathmissing/rel/new"), tempstr() << base << "/sub/new");
    vrfyeq_(algo::GetFullPathMissing("temp/fullpathmissing/rel/../new"), tempstr() << base << "/new");
    vrfyeq_(algo::GetFullPathMissing("temp/fullpathmissing/dangle"), tempstr("/nonexistent-fullpathmissing/y"));
    vrfyeq_(algo::GetFullPathMissing("temp/fullpathmissing/loop/x"), tempstr(""));
    algo::RemDirRecurse("temp/fullpathmissing", true);
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_FileQ() {
    strptr fname("temp/linktest");
    // clear state
    DeleteFile(fname);
    prlog("phase 1");
    // file must not exist
    vrfy_(!FileQ(fname));
    vrfy_(!FileObjectExistsQ(fname));

    prlog("phase 2");
    // create a regular file
    StringToFile("x",fname);
    // check that it exists
    vrfy_(FileQ(fname));
    vrfy_(FileObjectExistsQ(fname));

    // clear again
    algo::DeleteFile(fname);
    algo::DeleteFile("temp/non-existent");
    prlog("phase 3");
    // create a symlink to a non-existent entity
    vrfy_(0==symlink(Zeroterm(tempstr()<<"non-existent"),Zeroterm(tempstr()<<fname)));
    vrfy_(FileObjectExistsQ(fname));
    // unfortunate platform difference
#ifdef WIN32
    vrfy_(FileQ(fname));
#else
    vrfy_(!FileQ(fname));
#endif
    vrfy_(algo::FileToString(algo::GetFullPath(fname),algo::FileFlags())=="");

    DeleteFile(fname);
    prlog("phase 4");
    algo::StringToFile("x","temp/target");
    vrfy_(0==symlink("target",Zeroterm(tempstr()<<fname)));
    vrfy_(FileObjectExistsQ(fname));
    vrfy_(FileQ(fname));
    prlog(fname);
    // under cygwin, FileToString(<symlink>) would return
    // the contents of the symlink file
    vrfy_(algo::FileToString(algo::GetFullPath(fname),algo::FileFlags())=="x");
}
// --------------------------------------------------------------------------------

static void CheckExitCode(algo::strptr cmd, int code, int exit_code, int exit_signal) {
    command::bash_proc bash;
    bash.cmd.c = cmd;
    int rc = bash_Exec(bash);
    vrfyeq_(rc,code);
    algo_lib::ExportWaitStatus(rc);
    vrfyeq_(algo_lib::_db.exit_code,exit_code);
    vrfyeq_(algo_lib::_db.exit_signal,exit_signal);
}

// ExportWaitStatus decomposes the raw wait status of _Exec: exit_code is the shell
// convention (exit N is N, death by signal is 128+signal), exit_signal the signal alone.
void atf_unit::unittest_algo_lib_ExitCode() {
    int save_code = algo_lib::_db.exit_code;
    int save_signal = algo_lib::_db.exit_signal;
    CheckExitCode("true", 0, 0, 0);
    CheckExitCode("false", 256, 1, 0);
    CheckExitCode("exit 3", 3*256, 3, 0);
    CheckExitCode("kill $$", 15, 143, 15);
    algo_lib::_db.exit_code = save_code;
    algo_lib::_db.exit_signal = save_signal;
}

// --------------------------------------------------------------------------------

static void CreateProcessTreeRecurse(int width, int levels, int sleep_sec) {
    if (levels>0) {
        frep_(i,width) {
            if (!fork()) {
                CreateProcessTreeRecurse(width,levels-1,sleep_sec);
                sleep(sleep_sec);
                exit(0);
            }
        }
    }
}

void atf_unit::unittest_algo_lib_KillRecurse() {
#ifdef __linux__
    CreateProcessTreeRecurse(2,3,5);
    sleep(1); // give some time to establish process tree
    // the walk runs once, outside the macro that re-evaluates its arguments
    int nproc_probe = algo_lib::KillRecurse(getpid(),0,true);
    vrfyeq_(15,nproc_probe);
    int nproc_kill = algo_lib::KillRecurse(getpid(),SIGKILL,false);
    vrfyeq_(14,nproc_kill);
#else
    (void)CreateProcessTreeRecurse;
#endif
}
// --------------------------------------------------------------------------------

// Check that SetupHangupSignal unblocks SIGHUP for a daemon whose parent blocked it:
// block SIGHUP, install the handler, raise the signal, and check that the flag is set.
void atf_unit::unittest_algo_lib_SetupHangupSignal() {
    sigset_t hup;
    sigemptyset(&hup);
    sigaddset(&hup, SIGHUP);
    sigset_t mask;
    (void)sigprocmask(SIG_BLOCK, &hup, &mask);
    struct sigaction sigact;
    (void)sigaction(SIGHUP, 0, &sigact);
    bool hup_was = algo_lib::_db.hup;
    algo_lib::_db.hup = false;
    algo::SetupHangupSignal();
    raise(SIGHUP);
    bool heard = algo_lib::_db.hup;
    (void)sigprocmask(SIG_SETMASK, &mask, 0);
    (void)sigaction(SIGHUP, &sigact, 0);
    algo_lib::_db.hup = hup_was;
    vrfy_(heard);
}
// --------------------------------------------------------------------------------

// check that all characters print from memptr, and get parsed
// back as a string
void atf_unit::unittest_algo_lib_PrintMemptr() {
    algo::ByteAry bytes;
    for (int i=0; i<256; i++) {
        ary_Alloc(bytes)=i;
    }
    tempstr out;
    algo::strptr_PrintSsim(memptr_ToStrptr(ary_Getary(bytes)), out);
    prlog("out: "<<out);
    cstring in;
    algo::StringIter iter(out);
    vrfy_(cstring_ReadCmdarg(in,iter,true));
    prlog("in: "<<strptr_ToSsim(in));
    vrfy_(in == strptr((char*)bytes.ary_elems,bytes.ary_n));
}

bool atf_unit::Smallstr150_Eq(const algo::Smallstr150 & lhs,const algo::Smallstr150 & rhs) {
    bool retval = true;
    retval = algo::strptr_Eq(ch_Getary(lhs), ch_Getary(rhs));
    return retval;
}

// --------------------------------------------------------------------------------

static void TestStringEq(algo::strptr a, algo::strptr b, bool eq) {
    if (ch_N(a)<=2 && ch_N(b)<=2) vrfyeq_(algo::RspaceStr2(a) == algo::RspaceStr2(b), eq);
    if (ch_N(a)<=7 && ch_N(b)<=7) vrfyeq_(algo::RspaceStr7(a) == algo::RspaceStr7(b), eq);

    if (ch_N(a)<=3 && ch_N(b)<=3) vrfyeq_(algo::LspaceStr3(a) == algo::LspaceStr3(b), eq);
    if (ch_N(a)<=4 && ch_N(b)<=4) vrfyeq_(algo::LspaceStr4(a) == algo::LspaceStr4(b), eq);
    if (ch_N(a)<=5 && ch_N(b)<=5) vrfyeq_(algo::LspaceStr5(a) == algo::LspaceStr5(b), eq);
    if (ch_N(a)<=6 && ch_N(b)<=6) vrfyeq_(algo::LspaceStr6(a) == algo::LspaceStr6(b), eq);
    if (ch_N(a)<=8 && ch_N(b)<=8) vrfyeq_(algo::LspaceStr8(a) == algo::LspaceStr8(b), eq);
    if (ch_N(a)<=8 && ch_N(b)<=8) vrfyeq_(algo::LspaceStr8(a) == algo::LspaceStr8(b), eq);
    if (ch_N(a)<=9 && ch_N(b)<=9) vrfyeq_(algo::LspaceStr9(a) == algo::LspaceStr9(b), eq);

    if (ch_N(a)<=1 && ch_N(b)<=1) vrfyeq_(algo::RnullStr1(a) == algo::RnullStr1(b), eq);
    if (ch_N(a)<=2 && ch_N(b)<=2) vrfyeq_(algo::RnullStr2(a) == algo::RnullStr2(b), eq);
    if (ch_N(a)<=3 && ch_N(b)<=3) vrfyeq_(algo::RnullStr3(a) == algo::RnullStr3(b), eq);
    if (ch_N(a)<=4 && ch_N(b)<=4) vrfyeq_(algo::RnullStr4(a) == algo::RnullStr4(b), eq);
    if (ch_N(a)<=5 && ch_N(b)<=5) vrfyeq_(algo::RnullStr5(a) == algo::RnullStr5(b), eq);
    if (ch_N(a)<=6 && ch_N(b)<=6) vrfyeq_(algo::RnullStr6(a) == algo::RnullStr6(b), eq);
    if (ch_N(a)<=7 && ch_N(b)<=7) vrfyeq_(algo::RnullStr7(a) == algo::RnullStr7(b), eq);
    if (ch_N(a)<=8 && ch_N(b)<=8) vrfyeq_(algo::RnullStr8(a) == algo::RnullStr8(b), eq);
    if (ch_N(a)<=9 && ch_N(b)<=9) vrfyeq_(algo::RnullStr9(a) == algo::RnullStr9(b), eq);

    if (ch_N(a)<=100 && ch_N(b)<=100) vrfyeq_(algo::Smallstr100(a) == algo::Smallstr100(b), eq);
}

// -----------------------------------------------------------------------------

static bool strptr_Lt2(algo::strptr a, algo::strptr b) {
    int n = i32_Min(a.n_elems,b.n_elems);
    for (int i=0; i<n; i++) {
        if (a[i] != b[i]) return a[i]<b[i];
    }
    return a.n_elems < b.n_elems;
}

// -----------------------------------------------------------------------------

static tempstr RandomString(int n) {
    tempstr ret;
    frep_(i,n) {
        ch_Alloc(ret)=32+i32_WeakRandom(64);
    }
    return ret;
}

// -----------------------------------------------------------------------------

static void TestLt(algo::strptr a, algo::strptr b) {
    bool lt = strptr_Lt(a,b);
    bool lt2=strptr_Lt2(a,b);
    vrfy_(lt==lt2);
    vrfy_(lt != strptr_Lt(b,a));
    vrfy_(lt != strptr_Lt2(b,a));
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_SmallstrEq() {
    // test strptr_Lt against a straightforward implementation
    for (int i=0; i<10000; i++) {
        tempstr a(RandomString(64));
        tempstr b(RandomString(64));
        TestLt(a,b);
        vrfy_(!strptr_Lt(a,a));
        TestLt("a","aa");
        TestLt("a","b");
        TestLt("","a");
    }

    // test equality of some sample strings
    TestStringEq("a","A",false);
    TestStringEq("a","a",true);
    TestStringEq("aa","aa",true);
    TestStringEq("aa","ab",false);
    TestStringEq("aaa","aaa",true);
    TestStringEq("aaa","aab",false);
    TestStringEq("123412341234","123412341234",true);
    TestStringEq("123412341234","123412341233",false);
    TestStringEq("","123412341233",false);
    TestStringEq("","",true);

    // test performance of strptr_Eq
    {
        cstring a;
        frep_(i,128) {
            ch_Alloc(a)='a'+i32_WeakRandom(32);
        }
        char cc=a.ch_elems[0];
        cstring b(a);
        int x=0;
        DO_PERF_TEST("algo::strptr eq 128-byte equal strings",{
                x += strptr_Eq(a,b);
                a.ch_elems[0]=cc;
            });
        prlog(x);
        x=0;
        DO_PERF_TEST("strncmp 128-byte equal strings ",{
                x += strncmp(a.ch_elems,b.ch_elems,i32_Min(a.ch_n,b.ch_n))==0;
                a.ch_elems[0]=cc;
            });
        prlog(x);
    }

    // looks like RnullStr8 equality is about 2.5x faster than strptr equality
    algo::RnullStr8 a("3333300");
    algo::RnullStr8 b("3333333");;
    int i=0;
    DO_PERF_TEST("RnullStr8 eq",frep_(h,1000){i+= RnullStr8_Eq(a,b); a.ch[6]++;});
    prlog(i);
    i=0;
    DO_PERF_TEST("strptr eq",frep_(h,1000){i+= algo::strptr_Eq(ch_Getary(a),ch_Getary(b)); a.ch[6]++;});
    prlog(i);
    i=0;
    DO_PERF_TEST("strcmp",frep_(h,1000){i+= strcmp((char*)a.ch,(char*)b.ch)==0; a.ch[6]++;});
    prlog(i);
}

void atf_unit::unittest_algo_lib_ReverseBits() {
    vrfyeq_(algo::u8_ReverseBits(0x00),0x00);
    vrfyeq_(algo::u8_ReverseBits(0x01),0x80);
    vrfyeq_(algo::u8_ReverseBits(0x02),0x40);
    vrfyeq_(algo::u8_ReverseBits(0x04),0x20);
    vrfyeq_(algo::u8_ReverseBits(0x08),0x10);
    vrfyeq_(algo::u8_ReverseBits(0x10),0x08);
    vrfyeq_(algo::u8_ReverseBits(0x20),0x04);
    vrfyeq_(algo::u8_ReverseBits(0x40),0x02);
    vrfyeq_(algo::u8_ReverseBits(0x80),0x01);
    vrfyeq_(algo::u8_ReverseBits(0xff),0xff);
    vrfyeq_(algo::u8_ReverseBits(0xfe),0x7f);
    vrfyeq_(algo::u8_ReverseBits(0xfd),0xbf);
    vrfyeq_(algo::u8_ReverseBits(0xfb),0xdf);
    vrfyeq_(algo::u8_ReverseBits(0xf7),0xef);
    vrfyeq_(algo::u8_ReverseBits(0xef),0xf7);
    vrfyeq_(algo::u8_ReverseBits(0xdf),0xfb);
    vrfyeq_(algo::u8_ReverseBits(0xbf),0xfd);
    vrfyeq_(algo::u8_ReverseBits(0x7f),0xfe);
    vrfyeq_(algo::u8_ReverseBits(0x0f),0xf0);
    vrfyeq_(algo::u8_ReverseBits(0xf0),0x0f);
    vrfyeq_(algo::u8_ReverseBits(0x33),0xCC);
    vrfyeq_(algo::u8_ReverseBits(0xCC),0x33);
    vrfyeq_(algo::u8_ReverseBits(0x55),0xaa);
    vrfyeq_(algo::u8_ReverseBits(0xaa),0x55);
}

static void Zigzag32(i32 value, strptr hex) {
    {
        algo::ByteAry buf;
        algo::EncodeVLCLEI32Z(buf,value);
        tempstr out = tempstr() << ary_Getary(buf);
        vrfyeq_(out,hex);
    }
    {
        i32 decoded(0);
        algo::ByteAry buf;
        ByteAry_ReadStrptrMaybe(buf,hex);
        algo::memptr ptr = ary_Getary(buf);
        algo::DecodeVLCLEI32Z(ptr,decoded);
        vrfy_(!elems_N(ptr));
        vrfyeq_(decoded,value);
    }
}

static void Zigzag64(i64 value, strptr hex) {
    {
        algo::ByteAry buf;
        algo::EncodeVLCLEI64Z(buf,value);
        tempstr out = tempstr() << ary_Getary(buf);
        vrfyeq_(out,hex);
    }
    {
        i64 decoded(0);
        algo::ByteAry buf;
        ByteAry_ReadStrptrMaybe(buf,hex);
        algo::memptr ptr = ary_Getary(buf);
        algo::DecodeVLCLEI64Z(ptr,decoded);
        vrfy_(!elems_N(ptr));
        vrfyeq_(decoded,value);
    }
}

void atf_unit::unittest_algo_lib_Zigzag() {
    Zigzag32(0,"00");
    Zigzag32(-1,"01");
    Zigzag32(1,"02");
    Zigzag32(-2,"03");
    Zigzag32(2, "04");
    Zigzag32(1000,"d0 0f");
    Zigzag32(-1000,"cf 0f");
    Zigzag32(0x7fffffff,"fe ff ff ff 0f");
    Zigzag32(-0x80000000,"ff ff ff ff 0f");

    Zigzag64(0,"00");
    Zigzag64(-1,"01");
    Zigzag64(1,"02");
    Zigzag64(-2,"03");
    Zigzag64(2, "04");
    Zigzag64(1000,"d0 0f");
    Zigzag64(-1000,"cf 0f");
    //Zigzag64(0x7fffffffffffffff,"fe ff ff ff ff ff ff ff ff 01");
    Zigzag64(-0x8000000000000000,"ff ff ff ff ff ff ff ff ff 01");
}
// --------------------------------------------------------------------------------

// Test that a file opened in append mode always writes at the end
// regardless of file position
void atf_unit::unittest_algo_lib_FileAppend() {
    algo::strptr fname = "temp/appendfile";
    DeleteFile(fname);
    algo::Fildes fildes = algo::OpenFile(fname, algo_FileFlags_append);
    WriteFile(fildes, (u8*)"blah", 4);
    SeekFile(fildes, 2);
    WriteFile(fildes, (u8*)"bleh", 4);
    vrfy(FileToString(fname)=="blahbleh", "append mode doesn't work");
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Url() {
    vrfyeq_(algo::UrlDecode("///012abcdefACDEF%21%22%234%%%1z+",false),"///012abcdefACDEF!\"#4%%%1z+");
    algo::Tuple tuple;
    ParseUrl(tuple,"/api/v1/stream?beg=100&end=inf&par%201=Hello%20World!&flag&par2=John%26Co.");
    vrfyeq_(tempstr()<<tuple,"/api/v1/stream  beg:100  end:inf  \"par 1\":\"Hello World!\"  flag:\"\"  par2:John&Co.");
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Blkpool() {
    atf_unit::FMsg& msg = atf_unit::msg_AllocExtra(NULL, 123);
    atf_unit::msg_Delete(msg);
}

// --------------------------------------------------------------------------------

#ifndef WIN32
// Read FD to EOF and return its contents.
static algo::tempstr ReadAllFd(algo::Fildes fd) {
    algo::tempstr out;
    char buf[256];
    ssize_t nread;
    while ((nread = read(fd.value, buf, sizeof(buf))) > 0) {
        out << algo::strptr(buf, (int)nread);
    }
    return out;
}

// Block every signal, start a child through a generated _Start, and check that the
// child reports no blocked and no ignored signal.
// The child reads its mask from /proc on Linux, and through perl's POSIX module on
// macOS.  The parent's mask comes back before any check.
void atf_unit::unittest_algo_lib_ResetChildSignal() {
#ifndef WIN32
    sigset_t all;
    sigfillset(&all);
    sigset_t mask;
    (void)sigprocmask(SIG_BLOCK, &all, &mask);
    command::bash_proc bash;
    // the reader is grep, which keeps the dispositions it inherits; gawk ignores SIGPIPE
#ifdef __linux__
    bash.cmd.c = "exec grep -E '^Sig(Blk|Ign):' /proc/self/status";
    algo::strptr expect = "SigBlk:\t0000000000000000\nSigIgn:\t0000000000000000\n";
#else
    bash.cmd.c = "exec perl -MPOSIX -MConfig -e '"
        "my @n = split q( ), $Config{sig_name}; my $old = POSIX::SigSet->new;"
        " sigprocmask(SIG_BLOCK, POSIX::SigSet->new, $old); my (@blk, @ign);"
        " for my $i (1..31) { push @blk, $n[$i] if $old->ismember($i); my $act = POSIX::SigAction->new;"
        " push @ign, $n[$i] if $n[$i] ne q(FPE) && sigaction($i, undef, $act) && $act->handler eq q(IGNORE); }"
        " print q(blocked:), join(q(,), @blk), q( ignored:), join(q(,), @ign), qq(\\n);'";
    algo::strptr expect = "blocked: ignored:\n";
#endif
    bash.proc.fstdout = "|";
    bash_Start(bash);
    tempstr out(ReadAllFd(bash.proc.from_stdout));
    algo_lib::ProcWait(bash.proc);
    (void)sigprocmask(SIG_SETMASK, &mask, 0);
    vrfyeq_(out, expect);
#endif
}

#ifndef WIN32
// Exit with code 99: the trace of a parent's handler run in a forked child.
static void ForkChildHandler(int) {
    _exit(99);
}
#endif

// Fork children and signal each one at once, and check that no child runs the parent's
// handler:
// 1. Install a SIGUSR1 handler that exits with code 99.
// 2. Fork 200 children with ForkChild, each signaled as soon as the fork returns.
// 3. Restore the old action, and check that no child exited with code 99.
void atf_unit::unittest_algo_lib_ForkChild() {
#ifndef WIN32
    struct sigaction act;
    struct sigaction old;
    algo::ZeroBytes(act);
    act.sa_handler = ForkChildHandler;
    sigemptyset(&act.sa_mask);
    (void)sigaction(SIGUSR1, &act, &old);
    int nhandler = 0;
    for (int i = 0; i < 200; i++) {
        int pid = algo_lib::ForkChild();
        if (pid == 0) {
            _exit(0);
        }
        (void)kill(pid, SIGUSR1);
        int status = 0;
        (void)waitpid(pid, &status, 0);
        nhandler += WIFEXITED(status) && WEXITSTATUS(status) == 99;
    }
    (void)sigaction(SIGUSR1, &old, NULL);
    vrfyeq_(nhandler, 0);
#endif
}

// Start reaper commands and ask each one's relay for a group SIGTERM at once, and check
// that every command dies of it:
// 1. Start `sleep 2` under a reaper through bash_Start, 50 times.
// 2. Queue SIGTERM to the incarnation's group as soon as bash_Start returns.
// 3. Wait for the relay, and check that each one died of SIGTERM.
// A command dies of a SIGTERM that comes after its start returns, because it takes
// signals before it reports its pid.
void atf_unit::unittest_algo_lib_ReaperStartSignal() {
#ifdef __linux__
    int nlost = 0;
    for (int i = 0; i < 50; i++) {
        command::bash_proc bash;
        bash.cmd.c = "sleep 2";
        bash.proc.reaper = true;
        bash_Start(bash);
        (void)algo_lib::ReaperSignal(bash.proc.pid, SIGTERM, true);
        algo_lib::ProcWait(bash.proc);
        nlost += !(WIFSIGNALED(bash.proc.status) && WTERMSIG(bash.proc.status) == SIGTERM);
    }
    vrfyeq_(nlost, 0);
#endif
}

// Return the Cpus_allowed_list of process PID, as /proc/<pid>/status prints it, or "" when the
// process or the line is gone.
static tempstr CpusAllowedList(int pid) {
    tempstr ret;
    ind_beg(algo::FileLine_curs, line, tempstr() << "/proc/" << pid << "/status") {
        if (StartsWithQ(line, "Cpus_allowed_list:")) {
            ret << algo::Trimmed(Pathcomp(line, ":LR"));
        }
    }ind_end;
    return ret;
}

// Start a reaper command on one CPU through coreaffinity, and check that each process of the
// incarnation runs there:
// 1. Take the last CPU of this process's own mask, so the test runs inside any cpuset.
// 2. Start `sleep 10` under a reaper through bash_Start, with coreaffinity set to that CPU.
// 3. Check that the relay (bash.pid), the init (the relay's child) and the command (bash.cmdpid)
//    each allow that CPU alone, and that this process, with more than one CPU, allows more.
// 4. Kill the incarnation and wait for the relay.
void atf_unit::unittest_algo_lib_ReaperCoreaffinity() {
#ifdef __linux__
    cpu_set_t own;
    CPU_ZERO(&own);
    vrfy_(sched_getaffinity(0, sizeof(own), &own) == 0);
    int cpu = -1;
    for (int i = 0; i < CPU_SETSIZE; i++) {
        if (CPU_ISSET(i, &own)) {
            cpu = i;
        }
    }
    command::bash_proc bash;
    bash.cmd.c = "sleep 10";
    bash.proc.reaper = true;
    vrfy_(algo::I32RangeAry_ReadStrptrMaybe(bash.proc.coreaffinity, tempstr() << cpu));
    bash_Start(bash);
    vrfy_(bash.proc.pid > 0 && bash.proc.cmdpid > 0);
    tempstr children(algo::FileToString(tempstr() << "/proc/" << bash.proc.pid << "/task/" << bash.proc.pid << "/children"));
    int init = int(algo::ParseI64(algo::Trimmed(children), 0));
    tempstr expect;
    expect << cpu;
    tempstr relay_cpus(CpusAllowedList(bash.proc.pid));
    tempstr init_cpus(CpusAllowedList(init));
    tempstr command_cpus(CpusAllowedList(bash.proc.cmdpid));
    tempstr own_cpus(CpusAllowedList(getpid()));
    (void)algo_lib::ReaperSignal(bash.proc.pid, SIGKILL, true);
    algo_lib::ProcWait(bash.proc);
    vrfyeq_(strptr(relay_cpus), strptr(expect));
    vrfyeq_(strptr(init_cpus), strptr(expect));
    vrfyeq_(strptr(command_cpus), strptr(expect));
    vrfy_(CPU_COUNT(&own) == 1 || own_cpus != expect);
#endif
}

// Start a command through algo_lib::ProcStart on one CPU with both pipes, under a reaper when
// REAPER, talk to it, then kill a second one through ProcKill:
// 1. Take the last CPU of this process's own mask, so the test runs inside any cpuset.
// 2. Start `bash -c 'read line; echo got $line; exit 3'` with coreaffinity set to that CPU and
//    fstdin and fstdout set to "|".
// 3. Check that cmdpid names the live command, allowing that CPU alone: the child itself, or
//    with a reaper a process other than the relay.
// 4. Write a line to to_stdin and close it, read from_stdout to its end, and check the echo.
// 5. Wait, and check the exit code 3 (passed on by the relay with a reaper) and the cleared pid.
// 6. Start `sleep 10` in its own process group, ProcKill it, and check that it died of SIGKILL.
#ifdef __linux__
static void ProcPipeAffinityCheck(bool reaper) {
    cpu_set_t own;
    CPU_ZERO(&own);
    vrfy_(sched_getaffinity(0, sizeof(own), &own) == 0);
    int cpu = -1;
    for (int i = 0; i < CPU_SETSIZE; i++) {
        if (CPU_ISSET(i, &own)) {
            cpu = i;
        }
    }
    tempstr expect;
    expect << cpu;
    algo_lib::FProc proc;
    ary_Alloc(proc.args) = "bash";
    ary_Alloc(proc.args) = "-c";
    ary_Alloc(proc.args) = "read line; echo got $line; exit 3";
    proc.reaper = reaper;
    proc.fstdin = "|";
    proc.fstdout = "|";
    vrfy_(algo::I32RangeAry_ReadStrptrMaybe(proc.coreaffinity, expect));
    vrfyeq_(algo_lib::ProcStart(proc), 0);
    vrfy_(proc.pid > 0 && proc.cmdpid > 0);
    vrfy_(reaper ? proc.cmdpid != proc.pid : proc.cmdpid == algo_lib::GetChildHostPid(proc.pid));
    tempstr command_cpus(CpusAllowedList(proc.cmdpid));
    tempstr line("hi\n");
    ssize_t nwrite = write(proc.to_stdin.value, line.ch_elems, ch_N(line));
    algo_lib::Close(proc.to_stdin);
    tempstr out;
    char buf[64];
    ssize_t nread = 0;
    do {
        nread = read(proc.from_stdout.value, buf, sizeof(buf));
        if (nread > 0) {
            out << strptr(buf, int(nread));
        }
    } while (nread > 0 || (nread == -1 && errno == EINTR));
    algo_lib::ProcWait(proc);
    vrfyeq_(strptr(command_cpus), strptr(expect));
    vrfyeq_(i64(nwrite), i64(ch_N(line)));
    vrfyeq_(strptr(out), strptr("got hi\n"));
    vrfyeq_(proc.pid, 0);
    vrfyeq_(algo_lib::ProcExitCode(proc), 3);

    algo_lib::FProc sleeper;
    ary_Alloc(sleeper.args) = "sleep";
    ary_Alloc(sleeper.args) = "10";
    sleeper.reaper = reaper;
    sleeper.pgroup = true;
    vrfyeq_(algo_lib::ProcStart(sleeper), 0);
    vrfy_(sleeper.pid > 0 && sleeper.cmdpid > 0);
    algo_lib::ProcKill(sleeper);
    vrfyeq_(sleeper.pid, 0);
    vrfy_(WIFSIGNALED(sleeper.status) && WTERMSIG(sleeper.status) == SIGKILL);
}
#endif

// Run ProcPipeAffinityCheck with no reaper: the child itself is the command.
void atf_unit::unittest_algo_lib_ProcPipeAffinity() {
#ifdef __linux__
    ProcPipeAffinityCheck(false);
#endif
}

// Run ProcPipeAffinityCheck under a reaper: the relay passes on the command's exit, and its init
// kills every descendant.
void atf_unit::unittest_algo_lib_ProcReaper() {
#ifdef __linux__
    ProcPipeAffinityCheck(true);
#endif
}

// Give the advice ADVICE to every private anonymous writable mapping of this process but its
// stack.  MADV_DONTFORK hides the heap from a child made by fork, and MADV_DOFORK shows it again.
//
// A process that maps its pools on huge pages has a child that copies such a page on its first
// write, and the copy needs a free huge page at that instant.  On a host whose pool is drained,
// the child dies of SIGBUS before it execs.  A test host rarely has a huge-page pool to drain, so
// the test hides the heap instead.  A forked child that then reads or writes the heap dies of
// SIGSEGV on every host.  A child that shares the parent's memory never copies a page, and runs.
// Off Linux there is no such advice, and this does nothing.
void atf_unit::AdviseHeap(int advice) {
#ifdef __linux__
    ind_beg(algo::FileLine_curs, line, "/proc/self/maps") {
        algo::strptr range = Pathcomp(line, " LL");
        algo::strptr perm = Pathcomp(line, " LR LL");
        algo::strptr inode = Pathcomp(line, " LR LR LR LR LL");
        algo::strptr path = Trimmed(Pathcomp(line, " LR LR LR LR LR"));
        if (perm == "rw-p" && inode == "0" && (path == "" || path == "[heap]")) {
            tempstr lo(Pathcomp(range, "-LL"));
            tempstr hi(Pathcomp(range, "-LR"));
            u64 start = strtoull(Zeroterm(lo), NULL, 16);
            u64 end = strtoull(Zeroterm(hi), NULL, 16);
            (void)madvise((void*)start, end - start, advice);
        }
    }ind_end;
#else
    (void)advice;
#endif
}

// Start a child through ProcStart while the heap is hidden from forked children, and check that
// it runs:
// 1. Hide the heap (AdviseHeap).
// 2. Start `true` through ProcStart, and show the heap again.
// 3. Wait for it, and check that it exited 0.
void atf_unit::unittest_algo_lib_ProcStartHiddenHeap() {
#ifdef __linux__
    algo_lib::FProc proc;
    ary_Alloc(proc.args) = "true";
    atf_unit::AdviseHeap(MADV_DONTFORK);
    algo_lib::ProcStart(proc);
    atf_unit::AdviseHeap(MADV_DOFORK);
    algo_lib::ProcWait(proc);
    vrfyeq_(proc.status, 0);
#endif
}

// Start a child through a generated Start while the heap is hidden from forked children, and
// check that it runs:
// 1. Hide the heap (AdviseHeap).
// 2. Start `bash -c 'exit 0'` through bash_Start, and show the heap again.
// 3. Wait for it, and check that it exited 0.
void atf_unit::unittest_algo_lib_ExecStartHiddenHeap() {
#ifdef __linux__
    command::bash_proc bash;
    bash.cmd.c = "exit 0";
    atf_unit::AdviseHeap(MADV_DONTFORK);
    command::bash_Start(bash);
    atf_unit::AdviseHeap(MADV_DOFORK);
    algo_lib::ProcWait(bash.proc);
    vrfyeq_(bash.proc.status, 0);
#endif
}

// Spawn a child while this process is not dumpable, and check that the spawn leaves the flag as
// this process set it:
// 1. Read the dumpable flag, and turn dumping off.
// 2. Start `true` through SpawnStart, and wait for it.
// 3. Read the flag, put the old value back, and check that the flag read 0.
// The flag belongs to the memory map, which a spawned child shares until its exec, so a child
// that set it would set it for this process.
void atf_unit::unittest_algo_lib_SpawnDumpable() {
#ifdef __linux__
    int old = prctl(PR_GET_DUMPABLE);
    (void)prctl(PR_SET_DUMPABLE, 0);
    algo_lib::Spawn spawn;
    spawn.path = "true";
    ary_Alloc(spawn.args) = "true";
    int pid = algo_lib::SpawnStart(spawn);
    if (pid > 0) {
        (void)waitpid(pid, NULL, 0);
    }
    int after = prctl(PR_GET_DUMPABLE);
    (void)prctl(PR_SET_DUMPABLE, old);
    vrfyeq_(after, 0);
#endif
}

// Spawn a child while this process has no descriptor left, and check that the child still runs:
// 1. Lower the soft descriptor limit to 64, and fill every free descriptor with a close-at-exec
//    copy of stdin, so the next pipe fails with EMFILE.
// 2. Start `true` through SpawnStart, and wait for it.
// 3. Close the copies, put the old limit back, and check that a child was made and exited 0.
// The parent makes a report pipe for each spawn.  A launcher that runs many commands at once can
// sit at its limit, and a spawn that needed the pipe would then make no child at all.  The copies
// close at the exec, so the child has descriptors to load its program with.
void atf_unit::unittest_algo_lib_SpawnFdLimit() {
#ifndef WIN32
    struct rlimit old;
    (void)getrlimit(RLIMIT_NOFILE, &old);
    struct rlimit low = old;
    low.rlim_cur = 64;
    (void)setrlimit(RLIMIT_NOFILE, &low);
    int filler[64];
    int nfiller = 0;
    int fd = 0;
    while (nfiller < 64 && fd >= 0) {
        fd = fcntl(0, F_DUPFD_CLOEXEC, 0);
        if (fd >= 0) {
            filler[nfiller++] = fd;
        }
    }
    algo_lib::Spawn spawn;
    spawn.path = "true";
    ary_Alloc(spawn.args) = "true";
    int pid = algo_lib::SpawnStart(spawn);
    int status = -1;
    if (pid > 0) {
        (void)waitpid(pid, &status, 0);
    }
    for (int i = 0; i < nfiller; i++) {
        (void)close(filler[i]);
    }
    (void)setrlimit(RLIMIT_NOFILE, &old);
    vrfy_(pid > 0);
    vrfyeq_(status, 0);
#endif
}

// Spawn a program that does not exist, closing every inherited descriptor, and check that the
// parent learns why the exec failed:
// 1. Start /nonexistent/spawn through SpawnStart with closefd set, and wait for it.
// 2. Check that spawn.err is ENOENT, and that the child exited with code 127.
// The child reports through a pipe that it keeps open while it closes the other descriptors, so
// the errno reaches the parent whether or not the child shares its memory.
void atf_unit::unittest_algo_lib_SpawnExecFail() {
#ifndef WIN32
    algo_lib::Spawn spawn;
    spawn.path = "/nonexistent/spawn";
    ary_Alloc(spawn.args) = "spawn";
    spawn.closefd = true;
    int pid = algo_lib::SpawnStart(spawn);
    int status = -1;
    if (pid > 0) {
        (void)waitpid(pid, &status, 0);
    }
    vrfyeq_(spawn.err, ENOENT);
    vrfyeq_(WIFEXITED(status) ? WEXITSTATUS(status) : -1, 127);
#endif
}

// Start a child on one CPU through spawn.coreaffinity, and check the mask the kernel gave it:
// 1. Take the last CPU of this process's own mask, so the test runs inside any cpuset.
// 2. Start `grep Cpus_allowed_list /proc/self/status` with coreaffinity set to that CPU and
//    stdout in a file, and wait for it; check that it exited 0 and printed that one CPU.
// 3. Start `true` with coreaffinity set to CPU_SETSIZE, and wait for it; check that spawn.err is
//    EINVAL and that the child exited with code 127.
void atf_unit::unittest_algo_lib_SpawnCoreaffinity() {
#ifdef __linux__
    cpu_set_t own;
    CPU_ZERO(&own);
    vrfy_(sched_getaffinity(0, sizeof(own), &own) == 0);
    int cpu = -1;
    for (int i = 0; i < CPU_SETSIZE; i++) {
        if (CPU_ISSET(i, &own)) {
            cpu = i;
        }
    }
    tempstr fname("temp/atf_unit.SpawnCoreaffinity.txt");
    algo::Fildes out = algo::OpenWrite(fname);
    algo_lib::Spawn spawn;
    spawn.path = "grep";
    ary_Alloc(spawn.args) = "grep";
    ary_Alloc(spawn.args) = "Cpus_allowed_list";
    ary_Alloc(spawn.args) = "/proc/self/status";
    spawn.fd_stdout = out.value;
    vrfy_(algo::I32RangeAry_ReadStrptrMaybe(spawn.coreaffinity, tempstr() << cpu));
    int pid = algo_lib::SpawnStart(spawn);
    int status = -1;
    if (pid > 0) {
        (void)waitpid(pid, &status, 0);
    }
    (void)close(out.value);
    vrfyeq_(status, 0);
    tempstr text(algo::FileToString(fname));
    tempstr expect;
    expect << "Cpus_allowed_list:\t" << cpu;
    vrfyeq_(algo::Trimmed(text), strptr(expect));

    algo_lib::Spawn refused;
    refused.path = "true";
    ary_Alloc(refused.args) = "true";
    vrfy_(algo::I32RangeAry_ReadStrptrMaybe(refused.coreaffinity, tempstr() << CPU_SETSIZE));
    pid = algo_lib::SpawnStart(refused);
    status = -1;
    if (pid > 0) {
        (void)waitpid(pid, &status, 0);
    }
    vrfyeq_(refused.err, EINVAL);
    vrfyeq_(WIFEXITED(status) ? WEXITSTATUS(status) : -1, 127);
#endif
}

// Start a child whose argv fills half of ARG_MAX, and check that it runs:
// 1. Build an argv of 8-byte args, sized so that the strings and their pointers fill half of
//    ARG_MAX.  SpawnExec builds the pointer array on the child's stack.
// 2. Start `true` with that argv through SpawnStart, and wait for it.
// 3. Check that spawn.err is 0 and that the child exited 0.
void atf_unit::unittest_algo_lib_SpawnLongArgv() {
#ifndef WIN32
    i64 budget = sysconf(_SC_ARG_MAX) / 2;
    i64 narg = budget / i64(8 + sizeof(char*));
    algo_lib::Spawn spawn;
    spawn.path = "true";
    ary_Alloc(spawn.args) = "true";
    for (i64 i = 1; i < narg; i++) {
        ary_Alloc(spawn.args) = "1234567";
    }
    int pid = algo_lib::SpawnStart(spawn);
    int status = -1;
    if (pid > 0) {
        (void)waitpid(pid, &status, 0);
    }
    vrfyeq_(spawn.err, 0);
    vrfyeq_(status, 0);
#endif
}

#ifndef WIN32
// Exit with code 99 when this handler runs in any process but the leader of its process group.
// The test's worker leads its group, and a spawned child that has not exec'd shares its memory.
static void SpawnSignalHandler(int) {
    if (getpid() != getpgrp()) {
        _exit(99);
    }
}

// Run in a worker that leads its own process group: start a sender that signals the group
// without pause, spawn NCHILD children of `true` into the group, and return the exit code the
// worker reports -- 0 when no handler ran in a child, 1 when one did, and 2 when no signal reached
// any child, which says the test exercised nothing.
static int SpawnSignalWorker(int nchild) {
    (void)setpgid(0, 0);
    struct sigaction act;
    algo::ZeroBytes(act);
    act.sa_handler = SpawnSignalHandler;
    act.sa_flags = SA_RESTART;
    sigemptyset(&act.sa_mask);
    (void)sigaction(SIGUSR1, &act, NULL);
    int leader = getpid();
    int sender = fork();
    if (sender == 0) {
        (void)signal(SIGUSR1, SIG_IGN);
        while (getppid() == leader) {
            (void)kill(0, SIGUSR1);
        }
        _exit(0);
    }
    int nhandler = 0;
    int nsignaled = 0;
    for (int i = 0; i < nchild; i++) {
        algo_lib::Spawn spawn;
        spawn.path = "true";
        ary_Alloc(spawn.args) = "true";
        int pid = algo_lib::SpawnStart(spawn);
        int status = 0;
        int rc = -1;
        do {
            rc = pid > 0 ? waitpid(pid, &status, 0) : pid;
        } while (rc == -1 && errno == EINTR);
        nhandler += WIFEXITED(status) && WEXITSTATUS(status) == 99;
        nsignaled += WIFSIGNALED(status) && WTERMSIG(status) == SIGUSR1;
    }
    (void)kill(sender, SIGKILL);
    (void)waitpid(sender, NULL, 0);
    return nhandler > 0 ? 1 : (nsignaled == 0 ? 2 : 0);
}
#endif

// Spawn children while a sender signals them without pause, and check that no signal runs the
// parent's handler in a child before its exec:
// 1. Fork a worker that leads a process group of its own and handles SIGUSR1.  The handler exits
//    with code 99 in any process but the worker.
// 2. In the worker, fork a sender that sends SIGUSR1 to the group in a loop, and ignores it.
// 3. In the worker, spawn two hundred children of `true` into the group through SpawnStart, and
//    wait for each.  A child shares the worker's memory and handler until it resets its signals.
// 4. Check that no child exited with code 99, and that the sender killed at least one child,
//    so the signals reached the children.
void atf_unit::unittest_algo_lib_SpawnSignal() {
#ifndef WIN32
    int worker = fork();
    if (worker == 0) {
        _exit(SpawnSignalWorker(200));
    }
    int status = -1;
    (void)waitpid(worker, &status, 0);
    vrfyeq_(WIFEXITED(status) ? WEXITSTATUS(status) : -1, 0);
#endif
}

// Write DATA into the child's stdin pipe and close it so the child sees EOF.
static void PumpStdin(command::bash_proc &p, algo::strptr data) {
    algo::WriteFile(p.proc.to_stdin, (u8*)data.elems, data.n_elems);
    algo_lib::Close(p.proc.to_stdin);
}
#endif

// Spawn an external process (`cat`, `false`) through algo_lib::FProc, with no
// amc-generated _proc type: build argv in proc.args, set redirects, and drive
// ProcStart/Wait/Exec.
#ifndef WIN32
// Spawn a long-lived proc holding a stdout-pipe read end with the given CLOEXEC setting,
// and report whether a second child spawned later can read through that descriptor.
static bool PipeFdLeaksQ(bool cloexec) {
    algo_lib::FProc longproc;
    ary_Alloc(longproc.args) = "sh";
    ary_Alloc(longproc.args) = "-c";
    ary_Alloc(longproc.args) = "echo LEAKMARK; sleep 30";
    longproc.fstdout = "|";
    longproc.cloexec = cloexec;
    // kill the shell as a group, so a forked sleep does not hold stderr open
    longproc.pgroup = true;
    algo_lib::ProcStart(longproc);
    algo_lib::FProc readproc;
    ary_Alloc(readproc.args) = "sh";
    ary_Alloc(readproc.args) = "-c";
    // redirect stderr before the descriptor, so a shell refusing the missing descriptor
    // reports it into the void
    ary_Alloc(readproc.args) = tempstr()<<"head -c 8 2>/dev/null <&"<<longproc.from_stdout.value;
    readproc.fstdout = "|";
    algo_lib::ProcStart(readproc);
    algo::tempstr out = ReadAllFd(readproc.from_stdout);
    algo_lib::ProcWait(readproc);
    algo_lib::ProcKill(longproc);
    return algo::FindStr(out, "LEAKMARK") != -1;
}
#endif

void atf_unit::unittest_algo_lib_FProc() {
#ifndef WIN32
    algo::strptr data = "the quick brown fox\n";

    // round-trip data through `cat` with stdin + stdout pipes
    {
        algo_lib::FProc proc;
        ary_Alloc(proc.args) = "cat";
        proc.fstdin  = "|";
        proc.fstdout = "|";
        algo_lib::ProcStart(proc);
        algo::WriteFile(proc.to_stdin, (u8*)data.elems, data.n_elems);
        algo_lib::Close(proc.to_stdin); // EOF -> cat exits
        algo::tempstr out;
        char buf[256];
        ssize_t nread;
        while ((nread = read(proc.from_stdout.value, buf, sizeof(buf))) > 0) {
            out << algo::strptr(buf, (int)nread);
        }
        algo_lib::ProcWait(proc);
        vrfyeq_(out, data);
        TESTCMP(algo_lib::ProcExitCode(proc), 0);
    }

    // exit code is collected from a non-zero exit
    {
        algo_lib::FProc proc;
        ary_Alloc(proc.args) = "false";
        TESTCMP(algo_lib::ProcExec(proc) != 0, true);
        TESTCMP(algo_lib::ProcExitCode(proc), 1);
    }

    // args[0] stays the command name, so the child's errors read "bash:" not "/usr/bin/bash:"
    {
        algo_lib::FProc proc;
        ary_Alloc(proc.args) = "bash";
        ary_Alloc(proc.args) = "-c";
        ary_Alloc(proc.args) = "echo $0";
        proc.fstdout = "|";
        algo_lib::ProcStart(proc);
        algo::tempstr out;
        char buf[256];
        ssize_t nread;
        while ((nread = read(proc.from_stdout.value, buf, sizeof(buf))) > 0) {
            out << algo::strptr(buf, (int)nread);
        }
        algo_lib::ProcWait(proc);
        vrfyeq_(algo::Trimmed(out), "bash");
    }

    // cloexec (default true) keeps the parent's pipe fd out of later-spawned children;
    // cloexec=false lets it leak in.
    TESTCMP(PipeFdLeaksQ(true), false);
    TESTCMP(PipeFdLeaksQ(false), true);
#endif
}

// Pump data through cat/tee and check that it round-trips through every amc-generated
// _proc pipe redirect: stdin, stdout, stderr, merged stdout+stderr, and all three.
void atf_unit::unittest_algo_lib_ExecPipe() {
#ifndef WIN32
    algo::strptr data = "the quick brown fox\n";

    // 1. stdin pipe: feed via to_stdin; child writes stdout to a file we read back
    {
        algo::strptr fname = "temp/algo_lib_execpipe.out";
        DeleteFile(fname);
        command::bash_proc p;
        p.cmd.c   = "cat";
        p.proc.fstdin  = "|";
        p.proc.fstdout = tempstr() << ">" << fname;
        bash_Start(p);
        PumpStdin(p, data);
        algo_lib::ProcWait(p.proc);
        TESTCMP(p.proc.status, 0);
        vrfyeq_(algo::FileToString(fname), data);
        DeleteFile(fname);
    }

    // 2. stdout pipe: child cats stdin to stdout; parent reads from_stdout
    {
        command::bash_proc p;
        p.cmd.c   = "cat";
        p.proc.fstdin  = "|";
        p.proc.fstdout = "|";
        bash_Start(p);
        PumpStdin(p, data);
        vrfyeq_(ReadAllFd(p.proc.from_stdout), data);
        algo_lib::ProcWait(p.proc);
        TESTCMP(p.proc.status, 0);
    }

    // 3. stderr pipe: child cats stdin to stderr; parent reads from_stderr
    {
        command::bash_proc p;
        p.cmd.c   = "cat 1>&2";
        p.proc.fstdin  = "|";
        p.proc.fstderr = "|";
        bash_Start(p);
        PumpStdin(p, data);
        vrfyeq_(ReadAllFd(p.proc.from_stderr), data);
        algo_lib::ProcWait(p.proc);
        TESTCMP(p.proc.status, 0);
    }

    // 4. stdout+stderr merged: tee writes data to stdout and to /dev/stderr, and
    //    fstderr=">&1" folds stderr into the stdout pipe, so it arrives twice
    {
        command::bash_proc p;
        p.cmd.c   = "tee /dev/stderr";
        p.proc.fstdin  = "|";
        p.proc.fstdout = "|";
        p.proc.fstderr = ">&1";
        bash_Start(p);
        PumpStdin(p, data);
        vrfyeq_(ReadAllFd(p.proc.from_stdout), tempstr() << data << data);
        algo_lib::ProcWait(p.proc);
        TESTCMP(p.proc.status, 0);
    }

    // 5. all three pipes: tee splits stdin to the stdout pipe and (via
    //    /dev/stderr) the separate stderr pipe
    {
        command::bash_proc p;
        p.cmd.c   = "tee /dev/stderr";
        p.proc.fstdin  = "|";
        p.proc.fstdout = "|";
        p.proc.fstderr = "|";
        bash_Start(p);
        PumpStdin(p, data);
        algo::tempstr out = ReadAllFd(p.proc.from_stdout);
        algo::tempstr err = ReadAllFd(p.proc.from_stderr);
        vrfyeq_(out, data);
        vrfyeq_(err, data);
        algo_lib::ProcWait(p.proc);
        TESTCMP(p.proc.status, 0);
    }
#endif
}

// -----------------------------------------------------------------------------

// Check that algo_lib::_db.hz equals the kernel's exported TSC rate exactly, and that a
// stated rate is honored only where the kernel exports none.  Equality is exact because
// a rate derived any other way lands near the kernel's figure.
// 1. Compare _db.hz with GetCpuHzKernel's rate (tsc_freq_khz on x86, cntfrq_el0 on ARM),
//    and skip with a note where the host exports none.
// 2. State 2.5GHz through the variable.  Check that it is ignored where the export
//    exists and installed as written otherwise.  Restore the calibration afterwards.
// 3. Check ConstantTscQ's three answers against written-out cpuinfo text: a constant
//    counter, a variable counter, and no flags line, which passes on non-Linux hosts.
void atf_unit::unittest_algo_lib_RequireKernelCpuHz() {
    double kernel_hz = algo_lib::GetCpuHzKernel();
    bool exported = kernel_hz > 0;
    double orig_hz = algo_lib::_db.hz;
    prlog("atf_unit.kernel_cpu_hz"
          <<Keyval("exported",exported)
          <<Keyval("kernel_hz",u64(kernel_hz))
          <<Keyval("db_hz",u64(algo_lib::_db.hz)));
    if (exported) {
        algo_lib::RequireKernelCpuHz("/nonexistent/tscfreq_khz", algo_lib::dev_envvar_ATF_UNIT_TSCFREQKHZ);
        vrfy_(algo_lib::_db.hz == kernel_hz);
    }
    setenv(algo_lib::dev_envvar_ATF_UNIT_TSCFREQKHZ,"2500000",1);
    algo_lib::RequireKernelCpuHz("/nonexistent/tscfreq_khz", algo_lib::dev_envvar_ATF_UNIT_TSCFREQKHZ);
    if (exported) {
        vrfy_(algo_lib::_db.hz == kernel_hz);
    } else {
        vrfy_(algo_lib::_db.hz == 2500000.0*1e3);
    }
    unsetenv(algo_lib::dev_envvar_ATF_UNIT_TSCFREQKHZ);
    algo_lib::ApplyCpuHz(orig_hz);
    vrfy_(algo_lib::ConstantTscQ("flags\t\t: fpu vme de pse tsc msr constant_tsc rep_good\n"));
    vrfy_(!algo_lib::ConstantTscQ("flags\t\t: fpu vme de pse tsc msr rep_good nopl\n"));
    vrfy_(algo_lib::ConstantTscQ(""));
}

// --------------------------------------------------------------------------------

// Check that SelectCpuHz takes the first source that states a rate in range, one row per leaf.
// 1. Check that an EC2 guest's figures (no export, host file 2599998 kHz, cpu MHz 4444.140)
//    give the host file's rate, not the P-state clock.
// 2. Check that the kernel export outranks the variable and the host file.
// 3. Check that the variable outranks the host file.
// 4. Check that with no stated rate, cpufreq's ceiling outranks cpuinfo's clock.
// 5. Check that with no stated rate and no ceiling, cpuinfo's clock serves.
// 6. Check that a figure out of range is passed over and named in rejected.
// 7. Check that with no figure at all the result is 0, which ApplyCpuHz refuses.
void atf_unit::unittest_algo_lib_SelectCpuHz() {
    tempstr source;
    tempstr rejected;
    TESTCMP(algo_lib::SelectCpuHz(0, 0, 2599998e3, 0, 4444.140e6, source, rejected), 2599998e3);
    TESTCMP(source, "host");
    TESTCMP(rejected, "");
    TESTCMP(algo_lib::SelectCpuHz(2000000e3, 2500000e3, 2599998e3, 0, 0, source, rejected), 2000000e3);
    TESTCMP(source, "kernel");
    TESTCMP(algo_lib::SelectCpuHz(0, 2500000e3, 2599998e3, 0, 0, source, rejected), 2500000e3);
    TESTCMP(source, "env");
    TESTCMP(algo_lib::SelectCpuHz(0, 0, 0, 2183593e3, 3342.733e6, source, rejected), 2183593e3);
    TESTCMP(source, "sysdev");
    TESTCMP(algo_lib::SelectCpuHz(0, 0, 0, 0, 3342.733e6, source, rejected), 3342.733e6);
    TESTCMP(source, "cpuinfo");
    TESTCMP(rejected, "");
    TESTCMP(algo_lib::SelectCpuHz(5e3, 0, 2599998e3, 0, 0, source, rejected), 2599998e3);
    TESTCMP(source, "host");
    TESTCMP(rejected, "kernel:5000");
    ch_RemoveAll(rejected);
    TESTCMP(algo_lib::SelectCpuHz(0, 0, 0, 0, 0, source, rejected), 0.0);
    TESTCMP(source, "cpuinfo");
    TESTCMP(rejected, "");
}

// --------------------------------------------------------------------------------

// Read the TSC rate from fake kernel logs, one row per leaf of TscKhzFromKernelLog:
// 1. Check that an EC2 guest's /dev/kmsg records give the refined figure, which comes after
//    the detected one, read exactly: 2899.999 MHz is 2899999 kHz.
// 2. Check that dmesg's lines with only the detected figure give it.
// 3. Check that a figure with fewer than three decimals scales: 3000.5 MHz is 3000500 kHz.
// 4. Check that a log naming no TSC rate, or a line with no figure before " MHz", gives 0.
void atf_unit::unittest_algo_lib_TscKhzFromKernelLog() {
    TESTCMP(algo_lib::TscKhzFromKernelLog(
                                          "6,1,0,-;Linux version 6.8.0-1021-aws\n"
                                          "6,42,0,-;tsc: Detected 2899.998 MHz processor\n"
                                          " SUBSYSTEM=cpu\n"
                                          "6,812,1203411,-;tsc: Refined TSC clocksource calibration: 2899.999 MHz\n"
                                          "6,813,1203420,-;clocksource: tsc: mask: 0xffffffffffffffff max_cycles: 0x29cd4a3ec66\n"), u64(2899999));
    TESTCMP(algo_lib::TscKhzFromKernelLog("[    0.000000] tsc: Detected 2599.998 MHz processor\n"), u64(2599998));
    TESTCMP(algo_lib::TscKhzFromKernelLog("[    0.000000] tsc: Detected 3000.5 MHz processor\n"), u64(3000500));
    TESTCMP(algo_lib::TscKhzFromKernelLog("6,1,0,-;Linux version 6.8.0\n6,2,0,-;tsc: Detected MHz processor\n"), u64(0));
    TESTCMP(algo_lib::TscKhzFromKernelLog(""), u64(0));
}

// --------------------------------------------------------------------------------

// Read the kernel state of this process and of a sleeping child, and check each:
// 1. Read this process, and check that it reads R with no wait channel.
// 2. Fork a child that sleeps, read it until S, and check that this takes under 5 seconds.
// 3. Kill and reap the child, and check that its pid and pid 0 read as gone.
void atf_unit::unittest_algo_lib_ProcKernelState() {
#ifdef __linux__
    algo::cstring state;
    algo::cstring wchan;
    vrfy(algo_lib::ProcKernelState(getpid(), state, wchan), "own stat unreadable");
    vrfyeq_(state, algo::strptr("R"));
    vrfyeq_(wchan, algo::strptr(""));
    int pid = fork();
    if (pid == 0) {
        sleep(30);
        _exit(0);
    }
    vrfy(pid > 0, "fork failed");
    algo::UnTime limit = algo::CurrUnTime() + algo::UnDiffSecs(5.0);
    bool sleeping = false;
    while (!sleeping && algo::CurrUnTime() < limit) {
        sleeping = algo_lib::ProcKernelState(pid, state, wchan) && state == "S";
        usleep(10000);
    }
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    vrfy(sleeping, tempstr() << "child never read as sleeping" << Keyval("state", state));
    vrfy(!algo_lib::ProcKernelState(pid, state, wchan), "a reaped pid read as present");
    vrfyeq_(state, algo::strptr(""));
    vrfyeq_(wchan, algo::strptr(""));
    vrfy(!algo_lib::ProcKernelState(0, state, wchan), "pid 0 read as present");
#endif
}

// Check that CRC32Step agrees with the software CRC32StepSw, because every hash index and
// store address is a CRC32Step value and builds must read each other's data.  The CRC-32C
// of "123456789" is 0xe3069283, and every length 0 to 64 at three seeds must agree.
void atf_unit::unittest_algo_lib_Crc32cSw() {
    strptr check("123456789");
    vrfyeq_(~algo::CRC32StepSw(0xffffffff, (const u8*)check.elems, check.n_elems), u32(0xe3069283));
    vrfyeq_(~algo::CRC32Step(0xffffffff, (const u8*)check.elems, check.n_elems), u32(0xe3069283));
    u8 buf[64];
    rep_(i, 64) {
        buf[i] = u8(i * 37 + 11);
    }
    u32 seed[] = {0, 0xffffffff, 0x12345678};
    rep_(k, 3) {
        rep_(len, 65) {
            vrfyeq_(algo::CRC32StepSw(seed[k], buf, len), algo::CRC32Step(seed[k], buf, len));
        }
    }
}

// Check the key hashes a Kafka producer uses against the published vectors: XXH64 of
// xxHash (seed 0, under 32 bytes and over), Kafka's murmur2 (UtilsTest), and FNV-1a 32.
// A wrong constant changes every partition and resource key, so each length path runs.
void atf_unit::unittest_algo_lib_KeyHash() {
    u8 seq[40];
    rep_(i, 40) {
        seq[i] = u8(i);
    }
    vrfyeq_(algo::Xxh64(algo::strptr_ToMemptr(""), 0), u64(0xef46db3751d8e999ULL));
    vrfyeq_(algo::Xxh64(algo::strptr_ToMemptr("abc"), 0), u64(0x44bc2cf5ad770999ULL));
    vrfyeq_(algo::Xxh64(algo::memptr(seq, 40), 0), u64(0xf5da40f1b11741e9ULL));
    vrfyeq_(i32(algo::Murmur2(algo::strptr_ToMemptr("21"), 0x9747b28c)), i32(-973932308));
    vrfyeq_(i32(algo::Murmur2(algo::strptr_ToMemptr("foobar"), 0x9747b28c)), i32(-790332482));
    vrfyeq_(i32(algo::Murmur2(algo::strptr_ToMemptr("a-little-bit-long-string"), 0x9747b28c)), i32(-985981536));
    vrfyeq_(i32(algo::Murmur2(algo::strptr_ToMemptr("abc"), 0x9747b28c)), i32(479470107));
    vrfyeq_(algo::Fnv1a32Step(2166136261U, (const u8*)"", 0), u32(0x811c9dc5));
    vrfyeq_(algo::Fnv1a32Step(2166136261U, (const u8*)"a", 1), u32(0xe40c292c));
}

// A retry body runs with the verbose log category off, and every exit restores it:
// accept leaves verbose on, a nested loop leaves it off for the outer body, and a throw
// restores it in the cursor's destructor.
void atf_unit::unittest_algo_lib_RetryMute() {
    bool saved = algo_lib_logcat_verbose.enabled;
    algo_lib_logcat_verbose.enabled = true;
    bool in_body = true;
    bool in_nest = true;
    ind_beg(algo::retry_curs, retry, 1.0) {
        in_body = algo_lib_logcat_verbose.enabled;
        ind_beg(algo::retry_curs, nest, 1.0) {
            nest.accept = true;
        }ind_end;
        in_nest = algo_lib_logcat_verbose.enabled;
        retry.accept = true;
    }ind_end;
    vrfy(!in_body, "the body ran with verbose on");
    vrfy(!in_nest, "a nested loop turned verbose on inside the outer body");
    vrfy(algo_lib_logcat_verbose.enabled, "an accepting body left verbose off");
    bool thrown = false;
    try {
        ind_beg(algo::retry_curs, retry, 1.0) {
            retry.comment << "body throws";
            vrfy(false, retry.comment);
        }ind_end;
    } catch (algo_lib::ErrorX &) {
        thrown = true;
    }
    vrfy(thrown, "the body did not throw");
    vrfy(algo_lib_logcat_verbose.enabled, "a throwing body left verbose off");
    algo_lib_logcat_verbose.enabled = saved;
}

// Write two runs of progress dots around a logged line, and check that the log knows the
// dot line was open after the dots and closed after the line.  Then wait in a retry loop
// that logs on every attempt, which under -verbose prints each line apart from the dots.
void atf_unit::unittest_algo_lib_PrlogDot() {
    algo::PrlogDot(2);
    algo::PrlogDot(1);
    vrfy(algo_lib::_db.dotline, "dots left the line closed");
    prlog("after the dots");
    vrfy(!algo_lib::_db.dotline, "a logged line left the dot line open");
    ind_beg(algo::retry_curs, retry, 2.5, true) {
        prlog("body line" << Keyval("niter", retry.niter));
        retry.comment << "waiting";
    }ind_end;
    vrfy(!algo_lib::_db.dotline, "the verdict line left the dot line open");
}

// -----------------------------------------------------------------------------

// fallocate reserves space as Linux's call does on every platform: past the end of a 64
// MB file under FALLOC_FL_KEEP_SIZE it allocates the 1 MB named and keeps the length, and
// a mode-0 call inside the file leaves the length alone.
void atf_unit::unittest_algo_lib_Fallocate() {
    algo::strptr fname = "temp/atf_unit.fallocate";
    off_t mb = 1 << 20;
    DeleteFile(fname);
    algo::Fildes fildes = algo::OpenFile(fname, algo_FileFlags_write);
    struct stat st;
    vrfy_(fallocate(fildes.value, 0, 0, 64 * mb) == 0);
    vrfy_(fstat(fildes.value, &st) == 0);
    vrfy(st.st_size == 64 * mb, tempstr() << "fallocate mode 0 did not extend the file; size:" << i64(st.st_size));
    vrfy_(fallocate(fildes.value, FALLOC_FL_KEEP_SIZE, 64 * mb, mb) == 0);
    vrfy_(fstat(fildes.value, &st) == 0);
    vrfy(st.st_size == 64 * mb, tempstr() << "FALLOC_FL_KEEP_SIZE changed the length; size:" << i64(st.st_size));
    vrfy(off_t(st.st_blocks) * 512 >= 65 * mb && off_t(st.st_blocks) * 512 < 72 * mb
         , tempstr() << "a 1 MB reservation past 64 MB allocated the wrong amount; bytes:" << i64(off_t(st.st_blocks) * 512));
    vrfy_(fallocate(fildes.value, 0, 0, mb) == 0);
    vrfy_(fstat(fildes.value, &st) == 0);
    vrfy(st.st_size == 64 * mb, tempstr() << "fallocate mode 0 shortened the file; size:" << i64(st.st_size));
    close(fildes.value);
    DeleteFile(fname);
}

// -----------------------------------------------------------------------------

// Do nothing with signal SIG: a handler that only interrupts the system call.
static void AllocateFileSpaceAlarm(int sig) {
    (void)sig;
}

// Allocate 32 MB while a timer interrupts every millisecond, and check that
// AllocateFileSpace completes:
// 1. Install a SIGALRM handler without SA_RESTART, and arm a 1 ms interval timer.
// 2. Call posix_fallocate on 32 MB until one answers EINTR, at most ten times.
// 3. Allocate 32 MB of a new file with AllocateFileSpace.
// 4. Restore the timer and handler, check that AllocateFileSpace answered 0 and the
//    file holds 32 MB of blocks.
// Where the tmpfs takes no signals the retry is unexercised, and the log says exercised:N.
void atf_unit::unittest_algo_lib_AllocateFileSpace() {
    tempstr fname = algo::DirFileJoin(algo_lib::ShmDir(), tempstr() << "atf_unit.allocate." << getpid());
    i64 size = i64(32) << 20;
    struct sigaction act;
    struct sigaction oldact;
    memset(&act, 0, sizeof(act));
    act.sa_handler = AllocateFileSpaceAlarm;
    sigemptyset(&act.sa_mask);
    vrfy_(sigaction(SIGALRM, &act, &oldact) == 0);
    struct itimerval tick;
    struct itimerval oldtick;
    tick.it_interval.tv_sec = 0;
    tick.it_interval.tv_usec = 1000;
    tick.it_value = tick.it_interval;
    vrfy_(setitimer(ITIMER_REAL, &tick, &oldtick) == 0);
    int once_err = 0;
    int ntry = 0;
    while (ntry < 10 && once_err != EINTR) {
        algo::Fildes once = algo::OpenFile(fname, algo_FileFlags_write);
        once_err = posix_fallocate(once.value, 0, off_t(size));
        close(once.value);
        DeleteFile(fname);
        ntry++;
    }
    bool exercised = once_err == EINTR;
    algo::Fildes fildes = algo::OpenFile(fname, algo_FileFlags_write);
    int err = algo::AllocateFileSpace(fildes, 0, 0, size);
    vrfy_(setitimer(ITIMER_REAL, &oldtick, NULL) == 0);
    vrfy_(sigaction(SIGALRM, &oldact, NULL) == 0);
    struct stat st;
    vrfy_(fstat(fildes.value, &st) == 0);
    close(fildes.value);
    DeleteFile(fname);
    prlog("algo_lib.allocate" << Keyval("exercised", exercised) << Keyval("ntry", ntry)
          << Keyval("once_err", algo::FromErrno(once_err)) << Keyval("err", algo::FromErrno(err))
          << Keyval("bytes", i64(st.st_blocks) * 512)
          << Keyval("comment", exercised ? "a single allocation was interrupted; the retry absorbed it"
                    : "this kernel's tmpfs allocation takes no signal, so the retry is not exercised"));
    vrfy(err == 0, tempstr() << "an interrupted allocation was reported as a failure; err:" << algo::FromErrno(err));
    vrfy(i64(st.st_blocks) * 512 >= size, tempstr() << "the file holds less than it asked for; bytes:" << i64(st.st_blocks) * 512);
}

// -----------------------------------------------------------------------------

// Count one call of a hook.
static void IohookCountCall(i32 &ncall) {
    ncall++;
}

// A read hook on an empty regular file is called back at once, though epoll refuses
// the file and kqueue would never fire.
void atf_unit::unittest_algo_lib_IohookRegularFile() {
    algo::strptr fname = "temp/atf_unit.iohook_empty";
    algo::SafeStringToFile("", fname);
    algo_lib::FIohook iohook;
    iohook.fildes = algo::OpenRead(fname);
    i32 ncall = 0;
    callback_Set1(iohook, ncall, IohookCountCall);
    algo::IOEvtFlags flags;
    read_Set(flags, true);
    algo_lib::IohookAdd(iohook, flags);
    vrfy(ncall == 1, tempstr() << "the hook on an empty file was not called back; ncall:" << ncall);
    algo_lib::IohookRemove(iohook);
    close(iohook.fildes.value);
    DeleteFile(fname);
}

// Resolve pairs of names through the dynamic linker and check which pairs name one
// loaded object.  This process preloads nothing.
// 1. Check that epoll_wait and epoll_pwait2 name one object, so the process may wait
//    with epoll_pwait2.
// 2. Check that a name that resolves to nothing names no object with epoll_wait.
// 3. Check that epoll_wait (libc) and a libstdc++ function name different objects.
// 4. Check that a process waiting with epoll_pwait2 resolves the pair to one object.
// Off Linux, check that no pair names one object.
void atf_unit::unittest_algo_lib_SameObject() {
#if defined(__linux__)
    vrfy(algo_lib::SameObjectQ("epoll_wait", "epoll_pwait2"), "epoll_wait and epoll_pwait2 resolve to different objects with no preload");
    vrfy(!algo_lib::SameObjectQ("epoll_wait", "atf_unit_no_such_symbol"), "a missing name resolved to libc");
    vrfy(!algo_lib::SameObjectQ("epoll_wait", "_ZSt9terminatev"), "libc and libstdc++ resolved to one object");
    vrfy(!algo_lib::_db.use_epoll_pwait2 || algo_lib::SameObjectQ("epoll_wait", "epoll_pwait2"), "the process waits with epoll_pwait2 though the pair resolves to different objects");
#else
    vrfy(!algo_lib::SameObjectQ("kevent", "kqueue"), "a name resolved off Linux");
#endif
}

// -----------------------------------------------------------------------------

// Register a hook on the read end of a pipe in blocking mode, and then in non-blocking mode:
// 1. Make a pipe, whose ends start in blocking mode.
// 2. In a child, register a read hook on the read end.  Check that the child exits nonzero,
//    since IohookAdd stops a process that registers a blocking pipe.
// 3. Set the read end non-blocking and register the hook here.  Check that the hook is in
//    the poll set.
void atf_unit::unittest_algo_lib_IohookBlocking() {
    int fds[2];
    vrfy_(pipe(fds) == 0);
    algo_lib::FIohook iohook;
    iohook.fildes = algo::Fildes(fds[0]);
    i32 ncall = 0;
    callback_Set1(iohook, ncall, IohookCountCall);
    algo::IOEvtFlags flags;
    read_Set(flags, true);
    int pid = fork();
    if (pid == 0) {
        algo_lib::IohookAdd(iohook, flags);
        _exit(0);
    }
    int status = 0;
    vrfy_(waitpid(pid, &status, 0) == pid);
    vrfy(WIFEXITED(status) && WEXITSTATUS(status) != 0, tempstr() << "a blocking pipe was registered; status:" << status);
    algo::SetBlockingMode(iohook.fildes, false);
    algo_lib::IohookAdd(iohook, flags);
    vrfy_(iohook.in_epoll);
    algo_lib::IohookRemove(iohook);
    close(fds[0]);
    close(fds[1]);
}

// -----------------------------------------------------------------------------

// Poll a registered pipe with IohookPoll, which waits for nothing:
// 1. Make a non-blocking pipe and register a read hook on its read end.
// 2. Poll with nothing written.  Check that it returns 0 and runs no hook.
// 3. Write one byte and poll.  Check that it returns 1 and runs the hook once.
// 4. Write a second byte and poll.  Check that it returns 1 and runs the hook again.
void atf_unit::unittest_algo_lib_IohookPoll() {
    int fds[2];
    vrfy_(pipe(fds) == 0);
    algo_lib::FIohook iohook;
    iohook.fildes = algo::Fildes(fds[0]);
    i32 ncall = 0;
    callback_Set1(iohook, ncall, IohookCountCall);
    algo::IOEvtFlags flags;
    read_Set(flags, true);
    algo::SetBlockingMode(iohook.fildes, false);
    algo_lib::IohookAdd(iohook, flags);
    int n0 = algo_lib::IohookPoll();
    vrfy(n0 == 0 && ncall == 0, tempstr() << "an empty pipe polled as ready; n:" << n0 << Keyval("ncall", ncall));
    vrfy_(write(fds[1], "x", 1) == 1);
    int n1 = algo_lib::IohookPoll();
    vrfy(n1 == 1 && ncall == 1, tempstr() << "a written pipe did not poll once; n:" << n1 << Keyval("ncall", ncall));
    vrfy_(write(fds[1], "y", 1) == 1);
    int n2 = algo_lib::IohookPoll();
    vrfy(n2 == 1 && ncall == 2, tempstr() << "a second byte did not poll; n:" << n2 << Keyval("ncall", ncall));
    algo_lib::IohookRemove(iohook);
    close(fds[0]);
    close(fds[1]);
}

// A process's own host pid maps to its getpid, and a reaped child maps to 0, which no
// caller may pass to kill.
void atf_unit::unittest_algo_lib_GetLocalPid() {
#ifndef WIN32
    vrfyeq_(algo_lib::GetLocalPid(algo_lib::GetHostPid()), int(getpid()));
    command::bash_proc bash;
    bash.cmd.c = "exit 0";
    bash_Start(bash);
    int pid = bash.proc.pid;
    algo_lib::ProcWait(bash.proc);
    vrfyeq_(algo_lib::GetLocalPid(pid), 0);
#endif
}

// Grow a cstring-keyed Thash to 1.2M rows, and check that every row is found:
// 1. Insert 1.2M rows keyed by 22-byte strings, timing each insert.
// 2. Check that each row is found by its key, and delete it.
// 3. Print the slowest insert, the most-rehashed one, the total and the mean.
void atf_unit::unittest_algo_lib_ThashRehash() {
    algo::SchedTime worst;
    algo::SchedTime start = algo::CurrSchedTime();
    tempstr key;
    frep_(i, 1200000) {
        algo::SchedTime t0 = algo::CurrSchedTime();
        atf_unit::FKeyrow &row = atf_unit::keyrow_Alloc();
        ch_RemoveAll(key);
        key << "msgid-" << (1000000000000000ULL + u64(i));
        row.key = key;
        vrfy_(atf_unit::keyrow_XrefMaybe(row));
        algo::SchedTime dt = algo::CurrSchedTime() - t0;
        worst = dt.value > worst.value ? dt : worst;
    }
    algo::SchedTime total = algo::CurrSchedTime() - start;
    int nfound = 0;
    frep_(i, 1200000) {
        ch_RemoveAll(key);
        key << "msgid-" << (1000000000000000ULL + u64(i));
        if (atf_unit::FKeyrow *row = atf_unit::ind_keyrow_Find(key)) {
            atf_unit::keyrow_Delete(*row);
            nfound++;
        }
    }
    vrfy(nfound == 1200000, tempstr() << "rows lost in the growth" << Keyval("nfound", nfound));
    verblog("atf_unit.thash_rehash" << Keyval("nrow", 1200000)
            << Keyval("worst_ms", algo::ToSecs(worst) * 1000)
            << Keyval("total_ms", algo::ToSecs(total) * 1000)
            << Keyval("mean_ns", algo::ToSecs(total) * 1e9 / 1200000));
}

// -----------------------------------------------------------------------------

// Step A of the armed-walk test: log the call, disarm C and arm D.
static void ArmedWalkA() {
    atf_unit::_db.armedlog << "A";
    algo_lib::_db.step_armed &= ~(u64(1) << 3);
    algo_lib::_db.step_armed |= u64(1) << 4;
}

// Step B of the armed-walk test: log the call.
static void ArmedWalkB() {
    atf_unit::_db.armedlog << "B";
}

// Step C of the armed-walk test: log the call.
static void ArmedWalkC() {
    atf_unit::_db.armedlog << "C";
}

// Step D of the armed-walk test: log the call, and arm E, a step before A.
static void ArmedWalkD() {
    atf_unit::_db.armedlog << "D";
    algo_lib::_db.step_armed |= u64(1) << 0;
}

// Step E of the armed-walk test: log the call.
static void ArmedWalkE() {
    atf_unit::_db.armedlog << "E";
}

// Walk an armed mask whose steps arm and disarm others, and check which run in each pass:
// 1. Put steps E, A, B, C and D at bits 0 to 4 of the work band, and arm A, B and C.
// 2. Walk once.  A disarms C and arms D, and D arms E.
// 3. Check that A, B and D ran in bit order, and E, armed below D, waits.
// 4. Walk again, and check that E, A, B and D ran.
// 5. Restore the mask and the five table entries.
void atf_unit::unittest_algo_lib_ArmedWalk() {
    u64 saved = algo_lib::_db.step_armed;
    for (int i = 0; i < 5; i++) {
        vrfy(algo_lib::step_call_qFind(i) == NULL, tempstr() << "bit taken by the process" << Keyval("bit", i));
    }
    algo_lib::step_call_qFind(0) = ArmedWalkE;
    algo_lib::step_call_qFind(1) = ArmedWalkA;
    algo_lib::step_call_qFind(2) = ArmedWalkB;
    algo_lib::step_call_qFind(3) = ArmedWalkC;
    algo_lib::step_call_qFind(4) = ArmedWalkD;
    algo_lib::_db.step_armed = u64(0x7) << 1;
    atf_unit::_db.armedlog = "";
    algo_lib::step_armed_Step();
    vrfy(atf_unit::_db.armedlog == "ABD", tempstr() << "first walk" << Keyval("log", atf_unit::_db.armedlog));
    atf_unit::_db.armedlog = "";
    algo_lib::step_armed_Step();
    vrfy(atf_unit::_db.armedlog == "EABD", tempstr() << "second walk" << Keyval("log", atf_unit::_db.armedlog));
    for (int i = 0; i < 5; i++) {
        algo_lib::step_call_qFind(i) = NULL;
    }
    algo_lib::_db.step_armed = saved;
}

// Run a copy of atf_unit, install another file over the copy while it runs, and check that
// GetExePath in the copy names the copy's path:
// 1. Copy this binary to temp/atf_unit.exepath, and start the copy on this test with -arg naming
//    temp/atf_unit.exepath.out and -nofork, so it runs the test in its own process.  The copy is
//    the child; it writes a ready file, and waits for a
//    go file.
// 2. Wait for the ready file, so the child runs the first copy.  Install a second copy over the
//    first by rename, as a build does, and write the go file.
// 3. The child writes GetExePath to the out file and exits.  Check that the child exited 0 and
//    that the out file holds the full path of the copy, with no " (deleted)" suffix.
void atf_unit::unittest_algo_lib_ExePathReplaced() {
#ifndef WIN32
    tempstr out(atf_unit::_db.cmdline.arg);
    if (algo::EndsWithQ(out, "atf_unit.exepath.out")) {
        algo::StringToFile("", tempstr() << out << ".ready");
        for (int i = 0; i < 1000 && !algo::FileQ(tempstr() << out << ".go"); i++) {
            usleep(10000);
        }
        algo::StringToFile(algo::GetExePath(), out);
    } else {
        tempstr copy(algo::DirFileJoin(algo::GetCurDir(), "temp/atf_unit.exepath"));
        tempstr outfile(tempstr() << copy << ".out");
        unlink(Zeroterm(tempstr() << outfile << ".ready"));
        unlink(Zeroterm(tempstr() << outfile << ".go"));
        unlink(Zeroterm(outfile));
        algo::CopyFileX(algo::GetExePath(), copy, 0755);
        algo_lib::Spawn spawn;
        spawn.path = copy;
        ary_Alloc(spawn.args) = copy;
        ary_Alloc(spawn.args) = "algo_lib.ExePathReplaced";
        ary_Alloc(spawn.args) = tempstr() << "-arg:" << outfile;
        ary_Alloc(spawn.args) = "-nofork";
        ary_Alloc(spawn.args) = "-report:N";
        int pid = algo_lib::SpawnStart(spawn);
        for (int i = 0; pid > 0 && i < 1000 && !algo::FileQ(tempstr() << outfile << ".ready"); i++) {
            usleep(10000);
        }
        algo::CopyFileX(algo::GetExePath(), tempstr() << copy << ".new", 0755);
        vrfy_(rename(Zeroterm(tempstr() << copy << ".new"), Zeroterm(copy)) == 0);
        algo::StringToFile("", tempstr() << outfile << ".go");
        int status = -1;
        if (pid > 0) {
            (void)waitpid(pid, &status, 0);
        }
        vrfyeq_(WIFEXITED(status) ? WEXITSTATUS(status) : -1, 0);
        TESTCMP(tempstr(algo::FileToString(outfile, algo::FileFlags())), copy);
        unlink(Zeroterm(copy));
    }
#endif
}

// -----------------------------------------------------------------------------

// Read a quoted word that ends in a backslash, from a window into a longer
// buffer, and check that the reader stays inside the window.
// 1. Read "ab\ (the window ends at the backslash; a quote follows outside it).
// 2. Check that the read fails, keeps "ab", and stops at the window's end.
void atf_unit::unittest_algo_lib_ReadCmdargTrailingEscape() {
    const char buf[] = "\"ab\\z\"z";
    algo::StringIter iter(algo::strptr(buf, 4));
    algo::cstring out;
    bool ok = algo::cstring_ReadCmdarg(out, iter, true);
    TESTCMP(ok, false);
    TESTCMP(out, "ab");
    TESTCMP(iter.index, 4);
}

// -----------------------------------------------------------------------------

// Read quoted words whose plain runs alternate with escapes, and check the
// value, the success and where the reader stops.
// 1. Read "ab\"cd\te" and a tail: check that it holds ab"cd<tab>e and stops after the quote.
// 2. Read 'one' with a run that fills the whole window: check that it fails at the window's end.
// 3. Read "one<newline>two": check that it fails, keeps "one", and stops at the end.
void atf_unit::unittest_algo_lib_ReadCmdargRuns() {
    {
        algo::StringIter iter("\"ab\\\"cd\\te\"  tail");
        algo::cstring out;
        bool ok = algo::cstring_ReadCmdarg(out, iter, true);
        TESTCMP(ok, true);
        TESTCMP(out, "ab\"cd\te");
        TESTCMP(iter.index, 11);
    }
    {
        const char buf[] = "'onetwo'";
        algo::StringIter iter(algo::strptr(buf, 4));
        algo::cstring out;
        bool ok = algo::cstring_ReadCmdarg(out, iter, true);
        TESTCMP(ok, false);
        TESTCMP(out, "one");
        TESTCMP(iter.index, 4);
    }
    {
        algo::StringIter iter("\"one\ntwo\"");
        algo::cstring out;
        bool ok = algo::cstring_ReadCmdarg(out, iter, true);
        TESTCMP(ok, false);
        TESTCMP(out, "one");
        TESTCMP(iter.index, 9);
    }
}

// -----------------------------------------------------------------------------

// Return the number of arcs of every state of REGX.
static i64 RegxArcN(algo_lib::Regx &regx) {
    i64 ret = 0;
    ind_beg(algo_lib::regx_state_curs,state,regx) {
        ret += ary_N(state.next);
    }ind_end;
    return ret;
}

// Return the peak resident memory of this process, in KB.
static i64 MaxRssKb() {
    struct rusage usage;
    getrusage(RUSAGE_SELF, &usage);
#ifdef __APPLE__
    return usage.ru_maxrss / 1024;// macOS counts bytes
#else
    return usage.ru_maxrss;
#endif
}

// Compile one pattern of about 100 KB in each shape whose compiled form once grew with
// the square of its length, and check that each is valid, matches what it should, and
// holds fewer than four states and eight arcs per pattern byte, and that the whole run
// grows the peak resident memory by under 512 MB.  A form whose arcs, parse lists or
// matcher front grow with the square of the length holds about 10^9 entries for these
// patterns.
// 1. Compile an alternation of 4000 names in sql style; check that it is valid, holds
//    the budget, matches the first and the last name, and not t1.nosuch.
// 2. Compile 100000 a's; check that it is valid, holds the budget, matches itself, and
//    not 99999 a's.
// 3. Compile a? 50000 times; check that it is valid, holds the budget, matches the empty
//    string and aaa, and not aab.
// 4. Compile (a|b)* 16000 times then c; check that it is valid, holds the budget, and
//    matches abbac and not abba.
// 5. Compile % 50000 times then b in sql style; check that it is valid, holds the budget,
//    and matches xb and not x.
// 6. Compile a inside 2000 nested groups; check that it matches a and not b.
// 7. Compile 2000 empty groups then a; check that it matches a and not b.
// 8. Check that the peak resident memory grew by under 512 MB.
void atf_unit::unittest_algo_lib_RegxLongPattern() {
    i64 rss_beg = MaxRssKb();
    algo_lib::Regx regx;
    tempstr alt;
    algo::ListSep ls("|");
    frep_(i,4000) {
        alt << ls << "t1.node-with-a-long-name-" << i << ".n";
    }
    algo_lib::Regx_ReadSql(regx, alt, true);
    TESTCMP(valid_Get(regx.flags), true);
    TESTCMP(state_N(regx) < 4*ch_N(alt) && RegxArcN(regx) < 8*ch_N(alt), true);
    TESTCMP(algo_lib::Regx_Match(regx, "t1.node-with-a-long-name-0.n"), true);
    TESTCMP(algo_lib::Regx_Match(regx, "t1.node-with-a-long-name-3999.n"), true);
    TESTCMP(algo_lib::Regx_Match(regx, "t1.nosuch"), false);
    tempstr text;
    char_PrintNTimes('a', text, 100000);
    algo_lib::Regx_ReadStyle(regx, text, algo_lib_RegxStyle_default, true);
    TESTCMP(valid_Get(regx.flags), true);
    TESTCMP(state_N(regx) < 4*ch_N(text) && RegxArcN(regx) < 8*ch_N(text), true);
    TESTCMP(algo_lib::Regx_Match(regx, text), true);
    TESTCMP(algo_lib::Regx_Match(regx, ch_FirstN(text, 99999)), false);
    tempstr opt;
    frep_(i,50000) {
        opt << "a?";
    }
    algo_lib::Regx_ReadStyle(regx, opt, algo_lib_RegxStyle_default, true);
    TESTCMP(valid_Get(regx.flags), true);
    TESTCMP(state_N(regx) < 4*ch_N(opt) && RegxArcN(regx) < 8*ch_N(opt), true);
    TESTCMP(algo_lib::Regx_Match(regx, ""), true);
    TESTCMP(algo_lib::Regx_Match(regx, "aaa"), true);
    TESTCMP(algo_lib::Regx_Match(regx, "aab"), false);
    tempstr star;
    frep_(i,16000) {
        star << "(a|b)*";
    }
    star << "c";
    algo_lib::Regx_ReadStyle(regx, star, algo_lib_RegxStyle_default, true);
    TESTCMP(valid_Get(regx.flags), true);
    TESTCMP(state_N(regx) < 4*ch_N(star) && RegxArcN(regx) < 8*ch_N(star), true);
    TESTCMP(algo_lib::Regx_Match(regx, "abbac"), true);
    TESTCMP(algo_lib::Regx_Match(regx, "abba"), false);
    tempstr pct;
    char_PrintNTimes('%', pct, 50000);
    pct << "b";
    algo_lib::Regx_ReadSql(regx, pct, true);
    TESTCMP(valid_Get(regx.flags), true);
    TESTCMP(state_N(regx) < 4*ch_N(pct) && RegxArcN(regx) < 8*ch_N(pct), true);
    TESTCMP(algo_lib::Regx_Match(regx, "xb"), true);
    TESTCMP(algo_lib::Regx_Match(regx, "x"), false);
    tempstr nested;
    char_PrintNTimes('(', nested, 2000);
    nested << "a";
    char_PrintNTimes(')', nested, 2000);
    algo_lib::Regx_ReadStyle(regx, nested, algo_lib_RegxStyle_default, true);
    TESTCMP(algo_lib::Regx_Match(regx, "a"), true);
    TESTCMP(algo_lib::Regx_Match(regx, "b"), false);
    tempstr flat;
    frep_(i,2000) {
        flat << "()";
    }
    flat << "a";
    algo_lib::Regx_ReadStyle(regx, flat, algo_lib_RegxStyle_default, true);
    TESTCMP(algo_lib::Regx_Match(regx, "a"), true);
    TESTCMP(algo_lib::Regx_Match(regx, "b"), false);
    TESTCMP(MaxRssKb() - rss_beg < 512*1024, true);
}

// -----------------------------------------------------------------------------

// Join names into a selection with RegxAltAppend, and check that the patterns stay
// within 64 KiB, select every name and no other, and that a term that does not compose
// with the next alternative is refused.
// 1. Append 3000 names t1.node-with-a-long-name-<i>.n as SQL terms; check that each
//    append returns true, and that the selection holds two patterns, each at most
//    65536 bytes.
// 2. Append a 5000-byte term; check that it returns true and joins the last pattern.
// 3. Compile each pattern as it stands and wrapped in one group; check that each is
//    valid, that every name and the 5000-byte term match one of them, and that
//    t1.nosuch matches none.
// 4. Append a term of 70000 bytes; check that it returns false.
// 5. Append each of a)|(b, valid only wrapped in one group, and [a, a( and a\, each of
//    which leaves a class, group or escape open for the next term, to the selection and
//    to an empty one; check that each append returns false, names
//    algo_lib.regx_alt_term, and leaves its selection as it was.
void atf_unit::unittest_algo_lib_RegxAltAppend() {
    algo::StringAry alt;
    bool appended = true;
    frep_(i,3000) {
        appended = appended && algo_lib::RegxAltAppend(alt, tempstr() << "t1.node-with-a-long-name-" << i << ".n", algo_lib_RegxStyle_sql);
    }
    TESTCMP(appended, true);
    TESTCMP(ary_N(alt), 2);
    tempstr huge;
    char_PrintNTimes('x', huge, 5000);
    TESTCMP(algo_lib::RegxAltAppend(alt, huge, algo_lib_RegxStyle_sql), true);
    TESTCMP(ary_N(alt), 2);
    ind_beg(algo::StringAry_ary_curs, pattern, alt) {
        TESTCMP(ch_N(pattern) <= 65536, true);
    }ind_end;
    algo_lib::Regx regx[2];
    frep_(k,2) {
        algo_lib::Regx_ReadSql(regx[k], tempstr() << "(" << ary_qFind(alt, k) << ")", true);
        TESTCMP(valid_Get(regx[k].flags), true);
        algo_lib::Regx_ReadSql(regx[k], ary_qFind(alt, k), true);
        TESTCMP(valid_Get(regx[k].flags), true);
    }
    int nmatch = 0;
    frep_(i,3000) {
        tempstr name;
        name << "t1.node-with-a-long-name-" << i << ".n";
        nmatch += algo_lib::Regx_Match(regx[0], name) || algo_lib::Regx_Match(regx[1], name);
    }
    TESTCMP(nmatch, 3000);
    TESTCMP(algo_lib::Regx_Match(regx[1], huge), true);
    TESTCMP(algo_lib::Regx_Match(regx[0], "t1.nosuch") || algo_lib::Regx_Match(regx[1], "t1.nosuch"), false);
    tempstr toolong;
    char_PrintNTimes('x', toolong, 70000);
    TESTCMP(algo_lib::RegxAltAppend(alt, toolong, algo_lib_RegxStyle_sql), false);
    tempstr last(ary_qFind(alt, 1));
    algo::strptr bad("a)|(b\n[a\na(\na\\");
    ind_beg(algo::Line_curs, term, bad) {
        algo::StringAry empty;
        TESTCMP(algo_lib::RegxAltAppend(alt, term, algo_lib_RegxStyle_sql), false);
        TESTCMP(algo::StartsWithQ(algo_lib::_db.errtext, "algo_lib.regx_alt_term"), true);
        TESTCMP(ary_N(alt), 2);
        TESTCMP(strptr(ary_qFind(alt, 1)) == strptr(last), true);
        TESTCMP(algo_lib::RegxAltAppend(empty, term, algo_lib_RegxStyle_sql), false);
        TESTCMP(ary_N(empty), 0);
    }ind_end;
}

// -----------------------------------------------------------------------------
// Return the hex mask algo_lib::CpuMaskPrint writes for the CPU list LIST.
static tempstr CpuMaskOf(strptr list) {
    algo::I32RangeAry cpus;
    vrfy_(algo::I32RangeAry_ReadStrptrMaybe(cpus, list));
    tempstr ret;
    algo_lib::CpuMaskPrint(cpus, ret);
    return ret;
}

// -----------------------------------------------------------------------------
// Print CPU lists as the kernel's hex mask, and join two lists, and check the text:
// 1. Check that an empty list prints 0, 0-1 prints 00000003, 31 prints 80000000, 32
//    prints 00000001,00000000, and 0-1,14-15,24-63 prints ffffffff,ff00c003: one
//    group per 32 CPUs, the highest first.
// 2. Join 0-3,8 with 2-5 into a third list, then into the first, and check that each
//    reads 0-5,8.
void atf_unit::unittest_algo_lib_CpuMask() {
    TESTCMP(CpuMaskOf(""), tempstr("0"));
    TESTCMP(CpuMaskOf("0-1"), tempstr("00000003"));
    TESTCMP(CpuMaskOf("31"), tempstr("80000000"));
    TESTCMP(CpuMaskOf("32"), tempstr("00000001,00000000"));
    TESTCMP(CpuMaskOf("0-1,14-15,24-63"), tempstr("ffffffff,ff00c003"));
    algo::I32RangeAry a;
    algo::I32RangeAry b;
    algo::I32RangeAry out;
    vrfy_(algo::I32RangeAry_ReadStrptrMaybe(a, "0-3,8"));
    vrfy_(algo::I32RangeAry_ReadStrptrMaybe(b, "2-5"));
    algo_lib::CpuUnion(a, b, out);
    tempstr out_text;
    algo::I32RangeAry_Print(out, out_text);
    TESTCMP(out_text, tempstr("0-5,8"));
    algo_lib::CpuUnion(a, b, a);
    tempstr a_text;
    algo::I32RangeAry_Print(a, a_text);
    TESTCMP(a_text, tempstr("0-5,8"));
}

// Call algo::GetSharedJobs on CPU counts at and around the tier bounds 8, 24, 56,
// 120 and 248, and check the job count each gives.
void atf_unit::unittest_algo_lib_SharedJobs() {
    TESTCMP(algo::GetSharedJobs(0), 4);
    TESTCMP(algo::GetSharedJobs(1), 4);
    TESTCMP(algo::GetSharedJobs(7), 4);
    TESTCMP(algo::GetSharedJobs(8), 4);
    TESTCMP(algo::GetSharedJobs(23), 4);
    TESTCMP(algo::GetSharedJobs(24), 8);
    TESTCMP(algo::GetSharedJobs(55), 8);
    TESTCMP(algo::GetSharedJobs(56), 12);
    TESTCMP(algo::GetSharedJobs(120), 16);
    TESTCMP(algo::GetSharedJobs(247), 16);
    TESTCMP(algo::GetSharedJobs(248), 20);
    TESTCMP(algo::GetSharedJobs(1000), 24);
}

// Search the PATH for a name that the current directory, the top of the tree, holds too,
// and check that the search finds the PATH directory's file and answers empty on a miss:
// 1. Make temp/atf_unit.pathsearch holding a file named AGENTS.md.
// 2. Set the PATH to that directory alone, and check that PathSearch of AGENTS.md
//    names the directory's file.
// 3. Check that PathSearch of a name no PATH directory holds is empty.
// 4. Check that ResolveExecFname still takes the current directory's AGENTS.md first.
// 5. Restore the PATH.
void atf_unit::unittest_algo_lib_PathSearch() {
    tempstr orig_path(getenv(algo_lib::dev_envvar_PATH));
    tempstr dir("temp/atf_unit.pathsearch");
    algo::CreateDirRecurse(dir);
    StringToFile("x\n", algo::DirFileJoin(dir, "AGENTS.md"));
    setenv(algo_lib::dev_envvar_PATH, algo::Zeroterm(dir), 1);
    TESTCMP(strptr(algo_lib::PathSearch("AGENTS.md")), strptr(algo::DirFileJoin(dir, "AGENTS.md")));
    TESTCMP(strptr(algo_lib::PathSearch("atf_unit.no_such_program")), strptr(""));
    algo::cstring resolved("AGENTS.md");
    algo_lib::ResolveExecFname(resolved);
    TESTCMP(strptr(resolved), strptr("AGENTS.md"));
    setenv(algo_lib::dev_envvar_PATH, algo::Zeroterm(orig_path), 1);
}

// Read a whole-text number, and refuse a text that is no number or a number past its type.
// 1. Check that each parse reads its number whole, with leading white space, and keeps
//    RESULT on a refusal.
// 2. Check that a number one past each type's bound, a trailing word and an empty text are
//    refused.
void atf_unit::unittest_algo_lib_ParseWhole() {
    i32 v32 = 5;
    i64 v64 = 5;
    u64 vu = 5;
    double d = 5;
    TESTCMP(algo::ParseWholeI32Maybe(" -2147483648", v32) && v32 == -2147483647 - 1, true);
    TESTCMP(algo::ParseWholeI64Maybe("9223372036854775807", v64) && v64 == 9223372036854775807LL, true);
    TESTCMP(algo::ParseWholeU64Maybe("18446744073709551615", vu) && vu == 18446744073709551615ULL, true);
    TESTCMP(algo::ParseWholeDoubleMaybe("1.5", d) && d == 1.5, true);
    TESTCMP(algo::ParseWholeI32Maybe("2147483648", v32), false);
    TESTCMP(algo::ParseWholeI32Maybe("9999999999", v32), false);
    TESTCMP(algo::ParseWholeI64Maybe("9223372036854775808", v64), false);
    TESTCMP(algo::ParseWholeU64Maybe("18446744073709551616", vu), false);
    TESTCMP(algo::ParseWholeI32Maybe("12x", v32), false);
    TESTCMP(algo::ParseWholeU64Maybe("", vu), false);
    TESTCMP(v32 == -2147483647 - 1 && vu == 18446744073709551615ULL, true);
}

// Return true when process PID is gone or a zombie, so it runs no more.
static bool PidEndedQ(int pid) {
    algo::cstring state;
    algo::cstring wchan;
    return !algo_lib::ProcKernelState(pid, state, wchan) || state == "Z";
}

// Kill with SIGKILL a starter that ProcStart gave a watched group, as a CI cancel or the OOM
// killer does, and check that the group ends with it, though no code of the starter ran.  The
// sleep is the shell's child, which the death signal ProcStart gives its own child misses:
// 1. Fork a starter, which sets watch_pgroup, starts `sh -c 'sleep 1000 & echo $!; wait'` in
//    a process group of its own, passes the pid the shell prints to a pipe and waits.
// 2. Wait at most 10 seconds for the pid, then check that the sleep runs.  The limit bounds
//    the starter's read of the shell too, since step 3 kills the starter either way.
// 3. Kill the starter with SIGKILL and reap it.
// 4. Check that the sleep ends within 10 seconds.
void atf_unit::unittest_algo_lib_WatchPgroup() {
#ifdef __linux__
    int fds[2];
    vrfy(pipe(fds) == 0, "pipe failed");
    int starter = algo_lib::ForkChild();
    if (starter == 0) {
        (void)close(fds[0]);
        algo_lib::_db.watch_pgroup = true;
        algo_lib::FProc proc;
        ary_Alloc(proc.args) = "sh";
        ary_Alloc(proc.args) = "-c";
        ary_Alloc(proc.args) = "sleep 1000 & echo $!; wait";
        proc.pgroup = true;
        proc.fstdout = "|";
        char line[32] = {};
        ssize_t nline = algo_lib::ProcStart(proc) == 0 ? read(proc.from_stdout.value, line, sizeof(line) - 1) : -1;
        i32 msg = -1;
        bool parsed = nline > 0 && i32_ReadStrptrMaybe(msg, algo::Trimmed(strptr(line, i32(nline))));
        msg = parsed ? msg : -1;
        // a failed write ends the starter, and the test reads no pid
        bool sent = write(fds[1], &msg, sizeof(msg)) == ssize_t(sizeof(msg));
        while (sent) {
            (void)pause();
        }
        _exit(1);
    }
    vrfy(starter > 0, "fork failed");
    (void)close(fds[1]);
    i32 sleeper = -1;
    struct pollfd pfd = {fds[0], POLLIN, 0};
    bool ready = poll(&pfd, 1, 10000) == 1;
    ssize_t got = ready ? read(fds[0], &sleeper, sizeof(sleeper)) : -1;
    (void)close(fds[0]);
    bool runs = got == ssize_t(sizeof(sleeper)) && sleeper > 0 && !PidEndedQ(sleeper);
    (void)kill(starter, SIGKILL);
    (void)waitpid(starter, NULL, 0);
    vrfy(ready, "atf_unit.pid_timeout: the starter sent no pid within 10 s");
    vrfy(runs, tempstr() << "the watched sleep never ran" << Keyval("sleeper", sleeper));
    bool ended = false;
    ind_beg(algo::retry_curs, retry, 10.0, true) {
        ended = PidEndedQ(sleeper);
        retry.accept = ended;
        retry.comment << "the group of the killed starter has ended";
    }ind_end;
    if (!ended) {
        (void)kill(sleeper, SIGKILL);
    }
    vrfy(ended, tempstr() << "the watched group outlived its starter's SIGKILL by 10 s" << Keyval("sleeper", sleeper));
#endif
}

// Make PROC run `sleep 600` in a process group of its own.
static void SetSleep(algo_lib::FProc &proc) {
    ary_Alloc(proc.args) = "sleep";
    ary_Alloc(proc.args) = "600";
    proc.pgroup = true;
}

// Kill the group a ProcStart starts when no watcher takes it, and fork a fresh watcher after:
// 1. Set watch_pgroup and start a first sleep, which forks the watcher.
// 2. Shut down this process's sending end of the watcher socket, so the next hand-over fails.
// 3. Start a second sleep; check that ProcStart returns EPIPE and leaves no child, that the
//    sleep's group is gone, and that the exit code is 1.
// 4. Start a third sleep; check that ProcStart returns 0.
void atf_unit::unittest_algo_lib_WatcherGone() {
    algo_lib::_db.watch_pgroup = true;
    algo_lib::FProc first;
    algo_lib::FProc second;
    algo_lib::FProc third;
    SetSleep(first);
    SetSleep(second);
    SetSleep(third);
    vrfy(algo_lib::ProcStart(first) == 0, "the first sleep did not start");
    (void)shutdown(algo_lib::_db.watcher_write.value, SHUT_WR);
    TESTCMP(algo_lib::ProcStart(second), EPIPE);
    TESTCMP(second.pid, 0);
    TESTCMP(kill(-second.cmdpid, 0) == -1 && errno == ESRCH, true);
    TESTCMP(algo_lib::_db.exit_code, 1);
    algo_lib::_db.exit_code = 0;
    TESTCMP(algo_lib::ProcStart(third), 0);
}

// Spawn a child with a core ceiling, and check that its soft and hard core limits are the
// ceiling:
// 1. Compute the ceiling the spawn sets for corelimitmb 2: 2,000,000 bytes, or this process's hard
//    limit when that is lower, in the 1024-byte blocks bash's `ulimit -c` prints.
// 2. Start bash through SpawnStart with corelimitmb 2, and have it compare `ulimit -Sc` and
//    `ulimit -Hc` with the ceiling.
// 3. Wait for it, and check that it exited 0.
void atf_unit::unittest_algo_lib_SpawnCorelimit() {
#ifdef __linux__
    struct rlimit rlim;
    (void)getrlimit(RLIMIT_CORE, &rlim);
    rlim_t want = 2000000;
    if (rlim.rlim_max != RLIM_INFINITY && rlim.rlim_max < want) {
        want = rlim.rlim_max;
    }
    algo_lib::Spawn spawn;
    spawn.path = "/bin/bash";
    spawn.corelimitmb = 2;
    ary_Alloc(spawn.args) = "bash";
    ary_Alloc(spawn.args) = "-c";
    ary_Alloc(spawn.args) = tempstr() << "test \"$(ulimit -Sc)\" = " << u64(want / 1024) << " && test \"$(ulimit -Hc)\" = " << u64(want / 1024);
    int pid = algo_lib::SpawnStart(spawn);
    int status = -1;
    if (pid > 0) {
        (void)waitpid(pid, &status, 0);
    }
    vrfy(pid > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0, tempstr() << "status:" << status << " want_blocks:" << u64(want / 1024));
#endif
}

// -----------------------------------------------------------------------------

static void CoreDumpQSlowHandler(int) {
    usleep(3000000);
}

// Start a child that takes SIGQUIT by DISP (a handler that sleeps, or SIG_IGN) and waits,
// send it SIGQUIT, and return whether algo_lib::CoreDumpQ, given DUMPING, reads it on the way
// to a core within a second.  The child is killed and reaped before the return.
static bool CoreDumpQChild(void (*disp)(int), bool dumping = false) {
    int ready[2];
    vrfy(pipe(ready) == 0, "atf_unit.pipe");
    int pid = fork();
    if (pid < 0) {
        close(ready[0]);
        close(ready[1]);
    }
    // a failed fork returns -1, which kill reads as every process of the user
    vrfy(pid >= 0, "atf_unit.fork");
    if (pid == 0) {
        signal(SIGQUIT, disp);
        ssize_t nwrite = write(ready[1], "r", 1);
        (void)nwrite;
        usleep(10000000);
        _exit(0);
    }
    close(ready[1]);
    char c = 0;
    ssize_t nread = read(ready[0], &c, 1);// the child has installed its disposition
    close(ready[0]);
    bool ret = false;
    if (nread == 1) {
        kill(pid, SIGQUIT);
        for (int i = 0; i < 20 && !ret; i++) {
            usleep(50000);
            ret = algo_lib::CoreDumpQ(pid, SIGQUIT, dumping);
        }
    }
    kill(pid, SIGKILL);
    int status = 0;
    waitpid(pid, &status, 0);
    vrfy(nread == 1, "atf_unit.child_ready");
    return ret;
}

// Check that CoreDumpQ reads a child whose SIGQUIT handler runs as on its way to a core,
// and a child that ignores SIGQUIT, a gone pid, and the handler's child when asked for a dump
// in progress alone, as not.  A platform with no /proc reads every pid as not.
void atf_unit::unittest_algo_lib_CoreDumpQ() {
#ifdef __linux__
    TESTCMP(CoreDumpQChild(CoreDumpQSlowHandler), true);
#else
    TESTCMP(CoreDumpQChild(CoreDumpQSlowHandler), false);
#endif
    TESTCMP(CoreDumpQChild(SIG_IGN), false);
    TESTCMP(algo_lib::CoreDumpQ(0x3ffffff0, SIGQUIT), false);
    // asked for a dump in progress alone, a child in its handler writes no core yet
    TESTCMP(CoreDumpQChild(CoreDumpQSlowHandler, true), false);
}

// Accept the fatal pid only when it names this process.
// 1. Check that this process's pid passes
// 2. Check that the parent's pid, an empty value and a non-number fail
void atf_unit::unittest_algo_lib_FatalPidQ() {
    TESTCMP(algo_lib::FatalPidQ(tempstr() << getpid()), true);
    TESTCMP(algo_lib::FatalPidQ(tempstr() << getppid()), false);
    TESTCMP(algo_lib::FatalPidQ(""), false);
    TESTCMP(algo_lib::FatalPidQ("x"), false);
}

// Read the build id of the running binary and of a text file; a host without ELF reads none.
void atf_unit::unittest_algo_lib_GetBuildId() {
    tempstr id(algo_lib::GetBuildId("/proc/self/exe"));
#if defined(__MACH__)
    vrfyeq_(ch_N(id), 0);
#else
    vrfyeq_(ch_N(id), 40);
#endif
    for (int i = 0; i < ch_N(id); i++) {
        u8 digit = 0;
        vrfy_(algo::ParseHex1(u32(id.ch_elems[i]), digit));
    }
    vrfyeq_(algo_lib::GetBuildId("data/dmmeta/ns.ssim"), "");
    vrfyeq_(algo_lib::GetBuildId("temp/no-such-file"), "");
}

// Name the debug file of a binary in a directory and of one in the current directory.
void atf_unit::unittest_algo_lib_GetDebugfile() {
    vrfyeq_(algo_lib::GetDebugfile("build/release/acr"), "build/release/.debug/acr.debug");
    vrfyeq_(algo_lib::GetDebugfile("acr"), ".debug/acr.debug");
}
