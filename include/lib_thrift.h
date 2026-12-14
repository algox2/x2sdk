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
// Header: include/lib_thrift.h
//

#include "include/gen/lib_thrift_gen.h"
#include "include/gen/lib_thrift_gen.inl.h"

namespace lib_thrift { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_thrift/lib_thrift.cpp
    //

    // Append the header of field ID with compact type TYPE to BUF.  LAST is the id of the
    // previous field of the struct (0 before the first); a forward step of 1..15 shares one
    // byte with the type, any other id follows the type byte as a zigzag varint.  LAST
    // becomes ID.
    void EncodeFieldHead(algo::ByteAry &buf, i32 &last, i32 id, u8 type);

    // Append to BUF the header of bool field ID, which carries VALUE as its type: true or
    // false.  No byte follows.  LAST is as EncodeFieldHead takes it.
    void EncodeBoolField(algo::ByteAry &buf, i32 &last, i32 id, bool value);

    // Append to BUF the stop byte that ends a struct.
    void EncodeStop(algo::ByteAry &buf);

    // Append to BUF the header of a list of N elements of compact type ELEMTYPE: a size under
    // 15 shares one byte with the type, a larger one follows it as a varint.
    void EncodeListHead(algo::ByteAry &buf, u8 elemtype, i64 n);

    // Append VALUE to BUF as a list element: one byte, 1 for true and 2 for false.
    void EncodeBool(algo::ByteAry &buf, bool value);

    // Append VALUE to BUF as one byte.
    void EncodeByte(algo::ByteAry &buf, i8 value);

    // Append VALUE to BUF as a zigzag varint.
    void EncodeI16(algo::ByteAry &buf, i16 value);

    // Append VALUE to BUF as a zigzag varint.
    void EncodeI32(algo::ByteAry &buf, i32 value);

    // Append VALUE to BUF as a zigzag varint.
    void EncodeI64(algo::ByteAry &buf, i64 value);

    // Append VALUE to BUF as 8 little-endian bytes.
    void EncodeDouble(algo::ByteAry &buf, double value);

    // Append VALUE to BUF as a binary: its length as a varint, then its bytes.
    void EncodeString(algo::ByteAry &buf, algo::strptr value);

    // Append VALUE to BUF as a binary: its length as a varint, then its bytes.
    void EncodeBinary(algo::ByteAry &buf, algo::ByteAry &value);

    // Read a field header from BUF into ID and TYPE.  LAST is the id of the previous field
    // of the struct (0 before the first), and becomes ID.  A stop byte sets TYPE to stop and
    // leaves ID and LAST alone.  Return false for an empty BUF (a struct that ends with no
    // stop byte), an id outside 1..32767, a type above struct, or a stop byte with a nonzero
    // id step.
    bool DecodeFieldHead(algo::memptr &buf, i32 &last, i32 &id, u8 &type);

    // Read a list header from BUF into ELEMTYPE and N.  Every element takes one byte or
    // more, so a size above the bytes that remain fails the read, before a caller reserves
    // room for the elements.
    bool DecodeListHead(algo::memptr &buf, u8 &elemtype, i32 &n);

    // Read a bool list element from BUF into VALUE: a byte, 1 for true, 0 or 2 for false.
    // Return false for another byte or an empty BUF.
    bool DecodeBool(algo::memptr &buf, bool &value);

    // Read one byte from BUF into VALUE.
    bool DecodeByte(algo::memptr &buf, i8 &value);

    // Read a zigzag varint from BUF into VALUE; a value that does not fit an i16 fails the
    // read and leaves VALUE alone.
    bool DecodeI16(algo::memptr &buf, i16 &value);

    // Read a zigzag varint from BUF into VALUE.
    bool DecodeI32(algo::memptr &buf, i32 &value);

    // Read a zigzag varint from BUF into VALUE.
    bool DecodeI64(algo::memptr &buf, i64 &value);

    // Read 8 little-endian bytes from BUF into VALUE.
    bool DecodeDouble(algo::memptr &buf, double &value);

    // Read a binary from BUF into VALUE, a view into the memory of BUF.  Return false for a
    // length above the bytes that remain.
    bool DecodeBytes(algo::memptr &buf, algo::memptr &value);

    // Read a binary from BUF into VALUE, replacing what it held.
    bool DecodeString(algo::memptr &buf, algo::cstring &value);

    // Read a binary from BUF into VALUE, replacing what it held.
    bool DecodeBinary(algo::memptr &buf, algo::ByteAry &value);

    // Skip one value of compact type TYPE in BUF.  ELEM is true for a list, set or map
    // element, where a bool takes one byte; a bool field carries its value in its header and
    // takes none.  A struct, list or map enters one level of algo_lib::WireDecodeBegin, so a hostile
    // input nests no deeper than any generated wire codec allows.  Return false for a type that
    // names no value, or bytes that end inside the value.
    bool Skip(algo::memptr &buf, u8 type, bool elem);

    // Skip N list elements of compact type ELEMTYPE in BUF, inside one level of
    // algo_lib::WireDecodeBegin.  Return false as Skip does.
    bool SkipElems(algo::memptr &buf, u8 elemtype, i32 n);
}
