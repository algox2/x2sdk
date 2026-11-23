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
// Target: lib_pb (lib) -- Protocol buffer wire format: decode submessages, strings and bytes
// Exceptions: yes
// Header: include/lib_pb.h
//

#include "include/gen/lib_pb_gen.h"
#include "include/gen/lib_pb_gen.inl.h"

namespace lib_pb { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_pb/lib_pb.cpp
    //

    // Decode length-delimited bytes from buf into result, which points into buf's
    // memory (zero-copy)
    bool DecodeSubmsg(algo::memptr &buf, algo::memptr &result);

    // Decode length-delimited string
    bool DecodeString(algo::memptr &buf, algo::cstring &result);

    // Decode length-delimited bytes into a ByteAry.  The decoded value replaces what
    // RESULT held, as DecodeString does with a cstring: the generated codec decodes
    // a singular field in place, so a repeated field number must leave the later
    // value alone and a reused record must not accumulate payloads.
    bool DecodeBytes(algo::memptr &buf, algo::ByteAry &result);

    // Skip an unknown field based on its wire type
    // wire_type 0: varint
    // wire_type 1: 64-bit fixed
    // wire_type 2: length-delimited
    // wire_type 5: 32-bit fixed
    bool SkipField(algo::memptr &buf, u8 wire_type);

    // -------------------------------------------------------------------
    // include/lib_pb.inl.h
    //
    inline void EncodeTag(algo::ByteAry &buf, u32 field_number, u8 wire_type);

    // Decode protobuf tag into field_number and wire_type.
    // A tag is not a field value: it is written from the sender's own field number,
    // which the format caps below 2^29, so five groups hold it and a wider encoding
    // leaves the buffer alone.
    // The format assigns field numbers from 1 up, so a tag naming field number 0 names
    // no field. Accepting one costs the caller the difference between an empty message
    // and a corrupt one: the two bytes 00 00 present field number 0, no case of the
    // generated switch matches it, the default arm skips it as an unknown field and
    // consumes the zero varint that follows, and the decode of the emptied buffer
    // reports success with an all-default record. Such a tag is refused, and the tag is
    // taken out of the buffer only once it is accepted, so a refusal leaves BUF,
    // FIELD_NUMBER and WIRE_TYPE as the caller had them.
    // Pinned by atf_unit lib_pb.TagRange and lib_pb.WideVarint.
    inline bool DecodeTag(algo::memptr &buf, u32 &field_number, u8 &wire_type);

    // Protobuf uint32: standard varint encoding
    inline void EncodeVarintU32(algo::ByteAry &buf, u32 value);

    // Protobuf uint32: read a varint at the format's own width and narrow it to u32.
    // The sender's .proto may declare the field int32, int64, uint64 or bool, which
    // protobuf documents as wire-compatible with uint32 with the effect of a C++ cast,
    // and those widths reach ten groups; reading through the u32 accumulator would
    // refuse such a field instead of truncating it, and a field that fails to decode
    // ends the decode of its whole message.
    // Pinned by atf_unit lib_pb.WideVarint.
    inline bool DecodeVarintU32(algo::memptr &buf, u32 &result);

    // Protobuf uint64: standard varint encoding
    inline void EncodeVarintU64(algo::ByteAry &buf, u64 value);
    inline bool DecodeVarintU64(algo::memptr &buf, u64 &result);

    // Protobuf int32: sign-extend to u64 then varint encode
    // Negative values produce 10-byte encoding per protobuf spec
    inline void EncodeVarintI32(algo::ByteAry &buf, i32 value);
    inline bool DecodeVarintI32(algo::memptr &buf, i32 &result);

    // Protobuf int64: cast to u64 then varint encode
    inline void EncodeVarintI64(algo::ByteAry &buf, i64 value);
    inline bool DecodeVarintI64(algo::memptr &buf, i64 &result);

    // Protobuf sint32: zigzag encoding for efficient negative values
    inline void EncodeSint32(algo::ByteAry &buf, i32 value);

    // Protobuf sint32: read a varint at the format's own width, narrow the zigzag to
    // u32, and read the sign from the narrowed value. sint32 and sint64 are
    // wire-compatible with each other, so a sender declaring sint64 reaches ten groups.
    // Narrowing the zigzag before reading the sign is what protobuf's own sint32 reader
    // does, and it answers differently from reading the sign at sixty-four bits and
    // narrowing after.
    // Pinned by atf_unit lib_pb.WideVarint.
    inline bool DecodeSint32(algo::memptr &buf, i32 &result);

    // Protobuf sint64: zigzag encoding for efficient negative values
    inline void EncodeSint64(algo::ByteAry &buf, i64 value);
    inline bool DecodeSint64(algo::memptr &buf, i64 &result);

    // Protobuf bool: varint with value 0 or 1
    inline void EncodeBool(algo::ByteAry &buf, bool value);

    // Protobuf bool: a varint read at the format's own width, true when it is not zero.
    // bool is wire-compatible with int32, int64, uint32 and uint64, so the value can
    // reach ten groups and can carry its only nonzero bits above the low thirty-two, and
    // the test is on the full sixty-four-bit accumulator.
    // Pinned by atf_unit lib_pb.WideVarint.
    inline bool DecodeBool(algo::memptr &buf, bool &result);

    // Protobuf fixed32: 4-byte little-endian unsigned
    inline void EncodeFixed32(algo::ByteAry &buf, u32 value);
    inline bool DecodeFixed32(algo::memptr &buf, u32 &result);

    // Protobuf sfixed32: 4-byte little-endian signed
    inline void EncodeSfixed32(algo::ByteAry &buf, i32 value);
    inline bool DecodeSfixed32(algo::memptr &buf, i32 &result);

    // Protobuf float: 4-byte little-endian IEEE 754
    inline void EncodeFloat(algo::ByteAry &buf, float value);
    inline bool DecodeFloat(algo::memptr &buf, float &result);

    // Protobuf fixed64: 8-byte little-endian unsigned
    inline void EncodeFixed64(algo::ByteAry &buf, u64 value);
    inline bool DecodeFixed64(algo::memptr &buf, u64 &result);

    // Protobuf sfixed64: 8-byte little-endian signed
    inline void EncodeSfixed64(algo::ByteAry &buf, i64 value);
    inline bool DecodeSfixed64(algo::memptr &buf, i64 &result);

    // Protobuf double: 8-byte little-endian IEEE 754
    inline void EncodeDouble(algo::ByteAry &buf, double value);
    inline bool DecodeDouble(algo::memptr &buf, double &result);

    // Encode length-delimited bytes: varint length prefix + raw bytes
    inline void EncodeBytes(algo::ByteAry &buf, algo::memptr value);

    // Encode length-delimited string
    inline void EncodeString(algo::ByteAry &buf, algo::strptr value);
}
