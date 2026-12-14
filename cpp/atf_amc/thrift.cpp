// Copyright (C) 2026 AlgoX2 Corp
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
// Target: atf_amc (exe) -- Unit tests for amc (see amctest table)
// Exceptions: yes
// Source: cpp/atf_amc/thrift.cpp -- Thrift compact protocol codec
//
// Tests of the codec amc generates for a dmmeta.cthrift struct (txt/exe/amc/thrift.md).
// ThriftAll has a field of every Thrift type; GoldenHex is its encoding, byte by byte as
// the Thrift compact protocol specification writes it.

#include "include/algo.h"
#include "include/atf_amc.h"

// Return the compact encoding of the record FillAll makes, as hex, one field per line:
// the field header (id step and type), then the value.
static strptr GoldenHex() {
    return
        "11"                                    // 1 flag: bool true in the header
        "13" "fe"                               // 2 b: byte -2
        "14" "d704"                             // 3 h: i16 -300, zigzag 599
        "15" "ac02"                             // 4 i: i32 150, zigzag 300
        "16" "01"                               // 5 l: i64 -1, zigzag 1
        "17" "000000000000f83f"                 // 6 d: double 1.5, little-endian
        "18" "02" "6869"                        // 7 s: binary "hi"
        "18" "02" "00ff"                        // 8 bin: binary 00 ff
        "15" "0e"                               // 9 e: enum blue, i32 7
        "1c" "1502" "1801" "61" "00"            // 10 inner: struct {x:1 s:"a"}
        "19" "35" "02" "01" "8001"              // 11 ints: list of 3 i32: 1 -1 64
        "19" "1c" "1504" "1800" "00"            // 12 inners: list of 1 struct {x:2 s:""}
        "19" "21" "01" "02"                     // 13 flags: list of 2 bool: true false
        "1c" "26" "0a" "00"                     // 14 u: union, field 2 num:5
        "65" "06"                               // 20 opt: id step 6, i32 3
        "06" "50" "808080808040"                // 40 big: long header, id 40; i64 2^40
        "00";                                   // stop
}

// Return the fields that GoldenHex lacks and ThriftAll skips, one per line, to insert
// before the stop byte of GoldenHex.
static strptr UnknownHex() {
    return
        "0b" "3c" "01" "58" "02" "01" "78"      // 30: long header; map of 1 i32:binary, 1:"x"
        "1a" "14" "06"                          // 31: set of 1 i16: 3
        "12"                                    // 32: bool false in the header
        "1c" "19" "17" "000000000000f03f" "00"; // 33: struct {1: list of 1 double: 1.0}
}

// Append the bytes that hex string HEX spells to OUT.
static void HexToBytes(strptr hex, algo::ByteAry &out) {
    for (int i = 0; i + 1 < elems_N(hex); i += 2) {
        u64 val(0);
        algo_lib::ReadHexU64(ch_GetRegion(hex, i, 2), val);
        ary_Alloc(out) = u8(val);
    }
}

// Return ENC as hex.
static tempstr BytesToHex(algo::ByteAry &enc) {
    tempstr ret;
    algo::memptr_PrintHex(ary_Getary(enc), ret);
    return ret;
}

// Fill ALL with the record that GoldenHex encodes; WITH_OPT false leaves opt absent.
static void FillAll(atf_amc::ThriftAll &all, bool with_opt) {
    all.flag = true;
    all.b = -2;
    all.h = -300;
    all.i = 150;
    all.l = -1;
    all.d = 1.5;
    all.s = "hi";
    ary_Alloc(all.bin) = 0x00;
    ary_Alloc(all.bin) = 0xff;
    all.e.value = atf_amc_ThriftEnum_value_blue;
    all.inner.x = 1;
    all.inner.s = "a";
    ints_Alloc(all) = 1;
    ints_Alloc(all) = -1;
    ints_Alloc(all) = 64;
    atf_amc::ThriftInner &elem = inners_Alloc(all);
    elem.x = 2;
    flags_Alloc(all) = true;
    flags_Alloc(all) = false;
    num_Set(all.u, 5);
    if (with_opt) {
        opt_Set(all, 3);
    }
    all.big = i64(1) << 40;
}

// -----------------------------------------------------------------------------

void atf_amc::amctest_ThriftEncode() {
    atf_amc::ThriftAll all;
    FillAll(all, true);
    algo::ByteAry enc;
    atf_amc::ThriftAll_ThriftEncode(all, enc);
    vrfyeq_(BytesToHex(enc), GoldenHex());
}

void atf_amc::amctest_ThriftDecode() {
    algo::ByteAry golden;
    HexToBytes(GoldenHex(), golden);
    algo::memptr buf = ary_Getary(golden);
    atf_amc::ThriftAll all;
    vrfyeq_(atf_amc::ThriftAll_ThriftDecode(all, buf), true);
    vrfyeq_(elems_N(buf), 0);
    vrfyeq_(all.flag, true);
    vrfyeq_(all.b, -2);
    vrfyeq_(all.h, -300);
    vrfyeq_(all.i, 150);
    vrfyeq_(all.l, -1);
    vrfyeq_(all.d, 1.5);
    vrfyeq_(all.s, strptr("hi"));
    vrfyeq_(ary_N(all.bin), 2);
    vrfyeq_(all.bin.ary_elems[1], 0xff);
    vrfyeq_(all.e.value, i32(atf_amc_ThriftEnum_value_blue));
    vrfyeq_(all.inner.x, 1);
    vrfyeq_(all.inner.s, strptr("a"));
    vrfyeq_(ints_N(all), 3);
    vrfyeq_(ints_qFind(all, 2), 64);
    vrfyeq_(inners_N(all), 1);
    vrfyeq_(inners_qFind(all, 0).x, 2);
    vrfyeq_(flags_N(all), 2);
    vrfyeq_(flags_qFind(all, 0), true);
    vrfyeq_(flags_qFind(all, 1), false);
    vrfyeq_(num_PresentQ(all.u), true);
    vrfyeq_(empty_PresentQ(all.u), false);
    vrfyeq_(all.u.num, 5);
    vrfyeq_(opt_PresentQ(all), true);
    vrfyeq_(all.opt, 3);
    vrfyeq_(all.big, i64(1) << 40);
}

void atf_amc::amctest_ThriftSkip() {
    // two of the fields of ThriftAll: ThriftFew skips the other twelve
    algo::ByteAry golden;
    HexToBytes(GoldenHex(), golden);
    algo::memptr buf = ary_Getary(golden);
    atf_amc::ThriftFew few;
    vrfyeq_(atf_amc::ThriftFew_ThriftDecode(few, buf), true);
    vrfyeq_(elems_N(buf), 0);
    vrfyeq_(few.i, 150);
    vrfyeq_(few.big, i64(1) << 40);
    // fields ThriftAll lacks, before its stop byte: the record reads as the golden
    strptr hex = GoldenHex();
    tempstr extended;
    extended << ch_FirstN(hex, elems_N(hex) - 2) << UnknownHex() << "00";
    algo::ByteAry bytes;
    HexToBytes(extended, bytes);
    algo::memptr ext = ary_Getary(bytes);
    atf_amc::ThriftAll all;
    vrfyeq_(atf_amc::ThriftAll_ThriftDecode(all, ext), true);
    vrfyeq_(elems_N(ext), 0);
    algo::ByteAry enc;
    atf_amc::ThriftAll_ThriftEncode(all, enc);
    vrfyeq_(BytesToHex(enc), GoldenHex());
}

void atf_amc::amctest_ThriftTruncated() {
    algo::ByteAry golden;
    HexToBytes(GoldenHex(), golden);
    for (int n = 0; n < ary_N(golden); n++) {
        algo::memptr buf(golden.ary_elems, n);
        atf_amc::ThriftAll all;
        vrfyeq_(atf_amc::ThriftAll_ThriftDecode(all, buf), false);
    }
}

void atf_amc::amctest_ThriftOptional() {
    // a union with no field set is a bare stop byte
    atf_amc::ThriftUnion u;
    algo::ByteAry uenc;
    atf_amc::ThriftUnion_ThriftEncode(u, uenc);
    vrfyeq_(BytesToHex(uenc), strptr("00"));
    // without opt the encoding drops field 20, and big takes a long header from id 14
    atf_amc::ThriftAll all;
    FillAll(all, false);
    algo::ByteAry enc;
    atf_amc::ThriftAll_ThriftEncode(all, enc);
    tempstr hex = BytesToHex(enc);
    vrfyeq_(algo::FindStr(hex, "6506") < 0, true);
    vrfyeq_(algo::FindStr(hex, "1c260a00" "0650") >= 0, true);
    algo::memptr buf = ary_Getary(enc);
    atf_amc::ThriftAll back;
    vrfyeq_(atf_amc::ThriftAll_ThriftDecode(back, buf), true);
    vrfyeq_(opt_PresentQ(back), false);
    vrfyeq_(back.big, i64(1) << 40);
}

void atf_amc::amctest_ThriftMalformed() {
    // The first three cases end in a stop byte, so only the check each names refuses it.
    // field 1 of type 13, which names no compact type
    // field id 0 in a long header (type i32, zigzag 0), then an i32 value
    // field 11 (ints), a list of i32 whose size, 2^31, exceeds the bytes that follow
    // field 1 (flag) as a map, skipped and refused, for the wire_depth check below
    strptr cases[] = {"1d00", "05000000", "b9f5808080800800", "1b051100"};
    for (int i = 0; i < int(sizeof(cases) / sizeof(cases[0])); i++) {
        algo::ByteAry bytes;
        HexToBytes(cases[i], bytes);
        algo::memptr buf = ary_Getary(bytes);
        atf_amc::ThriftAll all;
        vrfyeq_(atf_amc::ThriftAll_ThriftDecode(all, buf), false);
        // a refused decode leaves the shared nesting count where it found it
        vrfyeq_(algo_lib::_db.wire_depth, 0);
    }
}
