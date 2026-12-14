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
// Target: lib_thrift (lib) -- Thrift compact protocol primitives for amc's thrift codec
// Exceptions: yes
// Source: cpp/lib_thrift/lib_thrift.cpp
//
// The functions that amc's ThriftEncode and ThriftDecode call (txt/exe/amc/thrift.md).  A
// compact type id (lib_thrift.Type) names the form of a value: true and false a bool, byte
// one byte, i16..i64 a zigzag varint, double 8 little-endian bytes, binary a varint length
// and bytes, list and set a list header and elements, map a size, a key-value type byte and
// pairs, struct a run of fields that ends at a stop byte.  Each integer and length goes
// through the varints of algo (bin_encode.cpp, bin_decode.cpp).  A decode that nests (a
// struct, list or map) counts its level with algo_lib::WireDecodeBegin, the bound of every
// generated wire codec.

#include "include/algo.h"
#include "include/lib_thrift.h"

// -----------------------------------------------------------------------------

// Append the header of field ID with compact type TYPE to BUF.  LAST is the id of the
// previous field of the struct (0 before the first); a forward step of 1..15 shares one
// byte with the type, any other id follows the type byte as a zigzag varint.  LAST
// becomes ID.
void lib_thrift::EncodeFieldHead(algo::ByteAry &buf, i32 &last, i32 id, u8 type) {
    i32 delta = id - last;
    if (delta > 0 && delta <= 15) {
        ary_Alloc(buf) = u8(delta << 4 | type);
    } else {
        ary_Alloc(buf) = type;
        algo::EncodeVLCLEI32Z(buf, id);
    }
    last = id;
}

// Append to BUF the header of bool field ID, which carries VALUE as its type: true or
// false.  No byte follows.  LAST is as EncodeFieldHead takes it.
void lib_thrift::EncodeBoolField(algo::ByteAry &buf, i32 &last, i32 id, bool value) {
    EncodeFieldHead(buf, last, id, value ? lib_thrift_Type_value_true : lib_thrift_Type_value_false);
}

// Append to BUF the stop byte that ends a struct.
void lib_thrift::EncodeStop(algo::ByteAry &buf) {
    ary_Alloc(buf) = lib_thrift_Type_value_stop;
}

// Append to BUF the header of a list of N elements of compact type ELEMTYPE: a size under
// 15 shares one byte with the type, a larger one follows it as a varint.
void lib_thrift::EncodeListHead(algo::ByteAry &buf, u8 elemtype, i64 n) {
    if (n < 15) {
        ary_Alloc(buf) = u8(n << 4 | elemtype);
    } else {
        ary_Alloc(buf) = u8(0xf0 | elemtype);
        algo::EncodeVLCLEU32(buf, u32(n));
    }
}

// Append VALUE to BUF as a list element: one byte, 1 for true and 2 for false.
void lib_thrift::EncodeBool(algo::ByteAry &buf, bool value) {
    ary_Alloc(buf) = value ? lib_thrift_Type_value_true : lib_thrift_Type_value_false;
}

// Append VALUE to BUF as one byte.
void lib_thrift::EncodeByte(algo::ByteAry &buf, i8 value) {
    ary_Alloc(buf) = u8(value);
}

// Append VALUE to BUF as a zigzag varint.
void lib_thrift::EncodeI16(algo::ByteAry &buf, i16 value) {
    algo::EncodeVLCLEI32Z(buf, value);
}

// Append VALUE to BUF as a zigzag varint.
void lib_thrift::EncodeI32(algo::ByteAry &buf, i32 value) {
    algo::EncodeVLCLEI32Z(buf, value);
}

// Append VALUE to BUF as a zigzag varint.
void lib_thrift::EncodeI64(algo::ByteAry &buf, i64 value) {
    algo::EncodeVLCLEI64Z(buf, value);
}

// Append VALUE to BUF as 8 little-endian bytes.
void lib_thrift::EncodeDouble(algo::ByteAry &buf, double value) {
    algo::EncodeLEF64(buf, value);
}

// Append VALUE to BUF as a binary: its length as a varint, then its bytes.
void lib_thrift::EncodeString(algo::ByteAry &buf, algo::strptr value) {
    algo::EncodeVLCLEU32(buf, u32(elems_N(value)));
    ary_Addary(buf, algo::memptr((u8*)value.elems, value.n_elems));
}

// Append VALUE to BUF as a binary: its length as a varint, then its bytes.
void lib_thrift::EncodeBinary(algo::ByteAry &buf, algo::ByteAry &value) {
    algo::EncodeVLCLEU32(buf, u32(ary_N(value)));
    ary_Addary(buf, ary_Getary(value));
}

// -----------------------------------------------------------------------------

// Read a field header from BUF into ID and TYPE.  LAST is the id of the previous field
// of the struct (0 before the first), and becomes ID.  A stop byte sets TYPE to stop and
// leaves ID and LAST alone.  Return false for an empty BUF (a struct that ends with no
// stop byte), an id outside 1..32767, a type above struct, or a stop byte with a nonzero
// id step.
bool lib_thrift::DecodeFieldHead(algo::memptr &buf, i32 &last, i32 &id, u8 &type) {
    u8 head(0);
    bool ok = algo::DecodeU8(buf, head);
    type = head & 0x0f;
    i32 delta = head >> 4;
    if (ok && type != lib_thrift_Type_value_stop) {
        if (delta != 0) {
            id = last + delta;
        } else {
            ok = algo::DecodeVLCLEI32Z(buf, id);
        }
        ok = ok && id >= 1 && id <= 32767 && type <= lib_thrift_Type_value_struct;
        last = ok ? id : last;
    } else if (ok) {
        ok = delta == 0;
    }
    return ok;
}

// Read a list header from BUF into ELEMTYPE and N.  Every element takes one byte or
// more, so a size above the bytes that remain fails the read, before a caller reserves
// room for the elements.
bool lib_thrift::DecodeListHead(algo::memptr &buf, u8 &elemtype, i32 &n) {
    u8 head(0);
    bool ok = algo::DecodeU8(buf, head);
    elemtype = head & 0x0f;
    n = head >> 4;
    if (ok && n == 15) {
        u32 size(0);
        ok = algo::DecodeVLCLEU32(buf, size);
        ok = ok && size <= u32(elems_N(buf));
        n = ok ? i32(size) : 0;
    }
    return ok && n <= elems_N(buf);
}

// Read a bool list element from BUF into VALUE: a byte, 1 for true, 0 or 2 for false.
// Return false for another byte or an empty BUF.
bool lib_thrift::DecodeBool(algo::memptr &buf, bool &value) {
    u8 elem(0);
    bool ok = algo::DecodeU8(buf, elem);
    ok = ok && elem <= lib_thrift_Type_value_false;
    value = elem == lib_thrift_Type_value_true;
    return ok;
}

// Read one byte from BUF into VALUE.
bool lib_thrift::DecodeByte(algo::memptr &buf, i8 &value) {
    return algo::DecodeI8(buf, value);
}

// Read a zigzag varint from BUF into VALUE; a value that does not fit an i16 fails the
// read and leaves VALUE alone.
bool lib_thrift::DecodeI16(algo::memptr &buf, i16 &value) {
    i32 wide(0);
    bool ok = algo::DecodeVLCLEI32Z(buf, wide);
    ok = ok && wide >= -32768 && wide <= 32767;
    value = ok ? i16(wide) : value;
    return ok;
}

// Read a zigzag varint from BUF into VALUE.
bool lib_thrift::DecodeI32(algo::memptr &buf, i32 &value) {
    return algo::DecodeVLCLEI32Z(buf, value);
}

// Read a zigzag varint from BUF into VALUE.
bool lib_thrift::DecodeI64(algo::memptr &buf, i64 &value) {
    return algo::DecodeVLCLEI64Z(buf, value);
}

// Read 8 little-endian bytes from BUF into VALUE.
bool lib_thrift::DecodeDouble(algo::memptr &buf, double &value) {
    return algo::DecodeLEF64(buf, value);
}

// Read a binary from BUF into VALUE, a view into the memory of BUF.  Return false for a
// length above the bytes that remain.
bool lib_thrift::DecodeBytes(algo::memptr &buf, algo::memptr &value) {
    u32 len(0);
    bool ok = algo::DecodeVLCLEU32(buf, len);
    ok = ok && algo::DecodeNBytes(buf, len, value);
    return ok;
}

// Read a binary from BUF into VALUE, replacing what it held.
bool lib_thrift::DecodeString(algo::memptr &buf, algo::cstring &value) {
    algo::memptr bytes;
    bool ok = DecodeBytes(buf, bytes);
    if (ok) {
        value = algo::strptr((char*)bytes.elems, bytes.n_elems);
    }
    return ok;
}

// Read a binary from BUF into VALUE, replacing what it held.
bool lib_thrift::DecodeBinary(algo::memptr &buf, algo::ByteAry &value) {
    algo::memptr bytes;
    bool ok = DecodeBytes(buf, bytes);
    if (ok) {
        ary_Setary(value, bytes);
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Skip the pairs of a map in BUF: its size as a varint, then, for a size above 0, a byte
// of key and value types, then the pairs, inside one level of algo_lib::WireDecodeBegin.
static bool SkipMap(algo::memptr &buf) {
    bool ok = algo_lib::WireDecodeBegin();
    u32 n(0);
    u8 kv(0);
    ok = ok && algo::DecodeVLCLEU32(buf, n);
    if (ok && n > 0) {
        ok = algo::DecodeU8(buf, kv);
    }
    ok = ok && n <= u32(elems_N(buf));
    for (u32 i = 0; ok && i < n; i++) {
        ok = lib_thrift::Skip(buf, kv >> 4, true);
        ok = ok && lib_thrift::Skip(buf, kv & 0x0f, true);
    }
    algo_lib::WireDecodeEnd();
    return ok;
}

// Skip the fields of a struct in BUF up to and including its stop byte, inside one level
// of algo_lib::WireDecodeBegin.
static bool SkipStruct(algo::memptr &buf) {
    bool ok = algo_lib::WireDecodeBegin();
    i32 last(0);
    i32 id(0);
    u8 type(lib_thrift_Type_value_stop);
    do {
        ok = ok && lib_thrift::DecodeFieldHead(buf, last, id, type);
        if (ok && type != lib_thrift_Type_value_stop) {
            ok = lib_thrift::Skip(buf, type, false);
        }
    } while (ok && type != lib_thrift_Type_value_stop);
    algo_lib::WireDecodeEnd();
    return ok;
}

// Skip one value of compact type TYPE in BUF.  ELEM is true for a list, set or map
// element, where a bool takes one byte; a bool field carries its value in its header and
// takes none.  A struct, list or map enters one level of algo_lib::WireDecodeBegin, so a hostile
// input nests no deeper than any generated wire codec allows.  Return false for a type that
// names no value, or bytes that end inside the value.
bool lib_thrift::Skip(algo::memptr &buf, u8 type, bool elem) {
    bool ok = false;
    switch (type) {
    case lib_thrift_Type_value_true:
    case lib_thrift_Type_value_false: {
        bool value(false);
        ok = true;
        if (elem) {
            ok = DecodeBool(buf, value);
        }
    } break;
    case lib_thrift_Type_value_byte: {
        i8 value(0);
        ok = DecodeByte(buf, value);
    } break;
    case lib_thrift_Type_value_i16:
    case lib_thrift_Type_value_i32:
    case lib_thrift_Type_value_i64: {
        u64 value(0);
        ok = algo::DecodeVLCLEU64(buf, value);
    } break;
    case lib_thrift_Type_value_double: {
        algo::memptr value;
        ok = algo::DecodeNBytes(buf, 8, value);
    } break;
    case lib_thrift_Type_value_binary: {
        algo::memptr value;
        ok = DecodeBytes(buf, value);
    } break;
    case lib_thrift_Type_value_list:
    case lib_thrift_Type_value_set: {
        u8 elemtype(0);
        i32 n(0);
        ok = DecodeListHead(buf, elemtype, n);
        ok = ok && SkipElems(buf, elemtype, n);
    } break;
    case lib_thrift_Type_value_map: {
        ok = SkipMap(buf);
    } break;
    case lib_thrift_Type_value_struct: {
        ok = SkipStruct(buf);
    } break;
    default:
        break;
    }
    return ok;
}

// Skip N list elements of compact type ELEMTYPE in BUF, inside one level of
// algo_lib::WireDecodeBegin.  Return false as Skip does.
bool lib_thrift::SkipElems(algo::memptr &buf, u8 elemtype, i32 n) {
    bool ok = algo_lib::WireDecodeBegin();
    for (i32 i = 0; ok && i < n; i++) {
        ok = Skip(buf, elemtype, true);
    }
    algo_lib::WireDecodeEnd();
    return ok;
}
