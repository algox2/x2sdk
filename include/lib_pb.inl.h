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
// Header: include/lib_pb.inl.h
//
// //////////////////////////////////////////////////////////////////////////////
// TAG                                     //
// //////////////////////////////////////////////////////////////////////////////
// Encode protobuf tag: (field_number << 3) | wire_type

inline void lib_pb::EncodeTag(algo::ByteAry &buf, u32 field_number, u8 wire_type) {
    algo::EncodeVLCLEU32(buf, (field_number << 3) | wire_type);
}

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
inline bool lib_pb::DecodeTag(algo::memptr &buf, u32 &field_number, u8 &wire_type) {
    algo::memptr tagbuf = buf;
    u32 tag(0);
    bool ok = algo::DecodeVLCLEU32(tagbuf, tag);
    u32 number = tag >> 3;
    ok = ok && number != 0;
    if (ok) {
        buf = tagbuf;
        wire_type = tag & 0x7;
        field_number = number;
    }
    return ok;
}

////////////////////////////////////////////////////////////////////////////////
//                           VARINT (WIRE TYPE 0)                             //
////////////////////////////////////////////////////////////////////////////////

// Protobuf uint32: standard varint encoding
inline void lib_pb::EncodeVarintU32(algo::ByteAry &buf, u32 value) {
    algo::EncodeVLCLEU32(buf, value);
}

// Protobuf uint32: read a varint at the format's own width and narrow it to u32.
// The sender's .proto may declare the field int32, int64, uint64 or bool, which
// protobuf documents as wire-compatible with uint32 with the effect of a C++ cast,
// and those widths reach ten groups; reading through the u32 accumulator would
// refuse such a field instead of truncating it, and a field that fails to decode
// ends the decode of its whole message.
// Pinned by atf_unit lib_pb.WideVarint.
inline bool lib_pb::DecodeVarintU32(algo::memptr &buf, u32 &result) {
    u64 tmp(0);
    bool ok = algo::DecodeVLCLEU64(buf, tmp);
    if (ok) {
        result = (u32)tmp;
    }
    return ok;
}

// Protobuf uint64: standard varint encoding
inline void lib_pb::EncodeVarintU64(algo::ByteAry &buf, u64 value) {
    algo::EncodeVLCLEU64(buf, value);
}

inline bool lib_pb::DecodeVarintU64(algo::memptr &buf, u64 &result) {
    return algo::DecodeVLCLEU64(buf, result);
}

// Protobuf int32: sign-extend to u64 then varint encode
// Negative values produce 10-byte encoding per protobuf spec
inline void lib_pb::EncodeVarintI32(algo::ByteAry &buf, i32 value) {
    algo::EncodeVLCLEU64(buf, (u64)(i64)value);
}

inline bool lib_pb::DecodeVarintI32(algo::memptr &buf, i32 &result) {
    u64 tmp(0);
    bool ok = algo::DecodeVLCLEU64(buf, tmp);
    if (ok) {
        result = (i32)tmp;
    }
    return ok;
}

// Protobuf int64: cast to u64 then varint encode
inline void lib_pb::EncodeVarintI64(algo::ByteAry &buf, i64 value) {
    algo::EncodeVLCLEU64(buf, (u64)value);
}

inline bool lib_pb::DecodeVarintI64(algo::memptr &buf, i64 &result) {
    u64 tmp(0);
    bool ok = algo::DecodeVLCLEU64(buf, tmp);
    if (ok) {
        result = (i64)tmp;
    }
    return ok;
}

// Protobuf sint32: zigzag encoding for efficient negative values
inline void lib_pb::EncodeSint32(algo::ByteAry &buf, i32 value) {
    algo::EncodeVLCLEI32Z(buf, value);
}

// Protobuf sint32: read a varint at the format's own width, narrow the zigzag to
// u32, and read the sign from the narrowed value. sint32 and sint64 are
// wire-compatible with each other, so a sender declaring sint64 reaches ten groups.
// Narrowing the zigzag before reading the sign is what protobuf's own sint32 reader
// does, and it answers differently from reading the sign at sixty-four bits and
// narrowing after.
// Pinned by atf_unit lib_pb.WideVarint.
inline bool lib_pb::DecodeSint32(algo::memptr &buf, i32 &result) {
    u64 tmp(0);
    bool ok = algo::DecodeVLCLEU64(buf, tmp);
    if (ok) {
        u32 zigzag = (u32)tmp;
        result = (zigzag >> 1) ^ (-(zigzag & 1));
    }
    return ok;
}

// Protobuf sint64: zigzag encoding for efficient negative values
inline void lib_pb::EncodeSint64(algo::ByteAry &buf, i64 value) {
    algo::EncodeVLCLEI64Z(buf, value);
}

inline bool lib_pb::DecodeSint64(algo::memptr &buf, i64 &result) {
    return algo::DecodeVLCLEI64Z(buf, result);
}

// Protobuf bool: varint with value 0 or 1
inline void lib_pb::EncodeBool(algo::ByteAry &buf, bool value) {
    algo::EncodeVLCLEU32(buf, value ? 1 : 0);
}

// Protobuf bool: a varint read at the format's own width, true when it is not zero.
// bool is wire-compatible with int32, int64, uint32 and uint64, so the value can
// reach ten groups and can carry its only nonzero bits above the low thirty-two, and
// the test is on the full sixty-four-bit accumulator.
// Pinned by atf_unit lib_pb.WideVarint.
inline bool lib_pb::DecodeBool(algo::memptr &buf, bool &result) {
    u64 tmp(0);
    bool ok = algo::DecodeVLCLEU64(buf, tmp);
    if (ok) {
        result = tmp != 0;
    }
    return ok;
}

////////////////////////////////////////////////////////////////////////////////
//                      FIXED 32-BIT (WIRE TYPE 5)                            //
////////////////////////////////////////////////////////////////////////////////

// Protobuf fixed32: 4-byte little-endian unsigned
inline void lib_pb::EncodeFixed32(algo::ByteAry &buf, u32 value) {
    algo::EncodeLEU32(buf, value);
}

inline bool lib_pb::DecodeFixed32(algo::memptr &buf, u32 &result) {
    return algo::DecodeLEU32(buf, result);
}

// Protobuf sfixed32: 4-byte little-endian signed
inline void lib_pb::EncodeSfixed32(algo::ByteAry &buf, i32 value) {
    algo::EncodeLEI32(buf, value);
}

inline bool lib_pb::DecodeSfixed32(algo::memptr &buf, i32 &result) {
    return algo::DecodeLEI32(buf, result);
}

// Protobuf float: 4-byte little-endian IEEE 754
inline void lib_pb::EncodeFloat(algo::ByteAry &buf, float value) {
    algo::EncodeLEF32(buf, value);
}

inline bool lib_pb::DecodeFloat(algo::memptr &buf, float &result) {
    return algo::DecodeLEF32(buf, result);
}

////////////////////////////////////////////////////////////////////////////////
//                      FIXED 64-BIT (WIRE TYPE 1)                            //
////////////////////////////////////////////////////////////////////////////////

// Protobuf fixed64: 8-byte little-endian unsigned
inline void lib_pb::EncodeFixed64(algo::ByteAry &buf, u64 value) {
    algo::EncodeLEU64(buf, value);
}

inline bool lib_pb::DecodeFixed64(algo::memptr &buf, u64 &result) {
    return algo::DecodeLEU64(buf, result);
}

// Protobuf sfixed64: 8-byte little-endian signed
inline void lib_pb::EncodeSfixed64(algo::ByteAry &buf, i64 value) {
    algo::EncodeLEI64(buf, value);
}

inline bool lib_pb::DecodeSfixed64(algo::memptr &buf, i64 &result) {
    return algo::DecodeLEI64(buf, result);
}

// Protobuf double: 8-byte little-endian IEEE 754
inline void lib_pb::EncodeDouble(algo::ByteAry &buf, double value) {
    algo::EncodeLEF64(buf, value);
}

inline bool lib_pb::DecodeDouble(algo::memptr &buf, double &result) {
    return algo::DecodeLEF64(buf, result);
}

////////////////////////////////////////////////////////////////////////////////
//                   LENGTH-DELIMITED (WIRE TYPE 2)                           //
////////////////////////////////////////////////////////////////////////////////

// Encode length-delimited bytes: varint length prefix + raw bytes
inline void lib_pb::EncodeBytes(algo::ByteAry &buf, algo::memptr value) {
    algo::EncodeVLCLEU32(buf, elems_N(value));
    ary_Addary(buf, value);
}

// Encode length-delimited string
inline void lib_pb::EncodeString(algo::ByteAry &buf, algo::strptr value) {
    algo::EncodeVLCLEU32(buf, ch_N(value));
    algo::memptr bytes((u8*)value.elems, value.n_elems);
    ary_Addary(buf, bytes);
}
