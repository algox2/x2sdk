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

#pragma once
#include "include/gen/lib_pb_gen.h"
#include "include/gen/lib_pb_gen.inl.h"
#include "include/lib_json.h"

namespace lib_pb {
    // Cursor over the listed fields of a message lib_pb::SplitFields read, in order: it walks
    // Fields.msg again with NextField, so a list costs no memory per field, however many fields
    // the sender packs into a body.
    struct Fields_list_curs {
        typedef lib_pb::Field ChildType;
        algo::memptr walk;
        u64 listfld;
        lib_pb::Field field;
        bool valid;
        Fields_list_curs() : listfld(0), valid(false) {}
    };
}

namespace lib_pb { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_pb/json.cpp -- Proto3 JSON read into protobuf in one pass, with no tree
    //

    // The proto3 JSON name of the protobuf field NAME, by the rule of amc's JsonName: each '_'
    // before a character drops and raises that character; a last '_' drops.
    tempstr ToJsonName(strptr name);

    // Make the key of FIELD, a protobuf field such as otlppb.Span.name, in its message: its JSON
    // key JSON, else the camelCase name, its field NUMBER, its protobuf type PB_TYPE, and PACKED for
    // a repeated scalar written as one field.  A field with a key keeps it, so two callers may
    // state one message.  A PB_TYPE that names no row of amcdb.pbtype, or a JSON key or number another field
    // of the message has, is a named error.
    void PbkeyAdd(strptr field, u32 number, strptr pb_type, bool packed, strptr json);

    // Mark FIELD as a bytes field whose JSON form is hex (dmmeta.fpbufjson hex).
    void PbkeyHex(strptr field);

    // Give FIELD the message MSG it holds, empty for a scalar, and REP when it repeats (a JSON
    // array); the message is made when no field of it was stated yet.
    void PbkeySub(strptr field, strptr msg, bool rep);

    // Make FIELD a member of the oneof ONEOF, with the bit of that oneof among the oneofs of its
    // message: the bit an earlier member of ONEOF has, else the next free bit of the message.
    void PbkeyOneof(strptr field, strptr oneof);

    // Mark FIELD as one the encoder writes at its zero: a member of a presence mask
    // (dmmeta.pmaskfld_member) or a field of dmmeta.fpbufalways.
    void PbkeyPresent(strptr field);

    // Check the stated messages: a message field whose message has no field is a named error,
    // since the read would drop the field.
    void PbkeyCheck();

    // Read the JSON object at FDb.jsonscan, a message MSG at DEPTH levels of messages (the request
    // at 0), into its protobuf on FDb.jsonpb: each key of a field (MSG.ind_pbkey) writes that
    // field; a key of no field skips its value; a second key of one field, or of one oneof, is a
    // fault, as proto3 JSON refuses it.  The depth counts messages, as JsonDecode does.
    // cpp.recursion: the depth stops at FDb.jsondepth_max messages, past which the object is a fault.
    void ReadJsonMessage(lib_pb::FPbmsg &msg, int depth);

    // Replace PB with the protobuf of the message MSGNAME, which a caller stated with PbkeyAdd,
    // that the proto3 JSON text JSON holds, in one pass with no tree.  Return false for an unknown
    // message, text longer than MAX bytes, text that is no JSON object, or a value its field's
    // reader refuses, as the generated JsonDecode refuses it; PB is then empty.
    bool JsonToPbuf(strptr json, strptr msgname, i64 max, algo::ByteAry &pb);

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

    // Begin a tree that a generated PbufTree builds: from now on TreeRoomQ allows at most
    // MAXNODE lib_json nodes, counted by lib_json's own count of node allocations.
    void TreeBegin(i64 maxnode);

    // True while the tree TreeBegin began has made at most tree_max nodes.  A protobuf field
    // of 2 bytes makes 2 nodes, so a tree is bounded by its nodes, not by its input.
    bool TreeRoomQ();

    // Append VALUE as a JSON boolean (form bool), which a node holds as its type alone.  Each
    // TreeText<Form> appends to OUT, the value of a lib_json node, the text a parse of the value's
    // JSON in form <form> (dmmeta.jsonform) makes, and returns the node's type, so the generated
    // PbufTree writes a new node and rewrites a node the wire repeats alike.
    lib_json_FNode_type_Enum TreeTextBool(algo::cstring &out, bool value);

    // Append VALUE as a JSON number (form int).
    lib_json_FNode_type_Enum TreeTextInt(algo::cstring &out, i64 value);

    // Append VALUE as a decimal string (form quoted).
    lib_json_FNode_type_Enum TreeTextQuoted(algo::cstring &out, i64 value);

    // Append the unsigned VALUE as a decimal string (form quoted).
    lib_json_FNode_type_Enum TreeTextQuoted(algo::cstring &out, u64 value);

    // Append VALUE as a number, or as the string "NaN", "Infinity" or "-Infinity" (form real).
    lib_json_FNode_type_Enum TreeTextReal(algo::cstring &out, double value);

    // Append the float VALUE as TreeTextReal of a double does, in the digits of the float.
    lib_json_FNode_type_Enum TreeTextReal(algo::cstring &out, float value);

    // Append the string VALUE as a parse of its JSON text holds it (form string): each byte that
    // begins no valid UTF-8 sequence becomes U+FFFD, as lib_json::JsonSerializeString writes it.
    lib_json_FNode_type_Enum TreeTextString(algo::cstring &out, algo::strptr value);

    // Append the bytes VALUE as a base64 string (form base64).
    lib_json_FNode_type_Enum TreeTextBase64(algo::cstring &out, algo::memptr value);

    // Append the bytes VALUE as a lowercase hex string (form hex).
    lib_json_FNode_type_Enum TreeTextHex(algo::cstring &out, algo::memptr value);

    // Return the value of KEY in OBJ, or NULL when OBJ lacks KEY or holds null there,
    // which proto3 JSON reads as the field's default.
    lib_json::FNode *JsonField(lib_json::FNode &obj, algo::strptr key);

    // Read VALUE from NODE, a JSON true or false (form bool); return false for another type.
    bool JsonReadBool(lib_json::FNode &node, bool &value);

    // Read VALUE from NODE, a JSON number or its decimal string (form quoted); a value past 64
    // bits is refused, since strtoll reports it where algo's parsers saturate.
    bool JsonReadQuoted(lib_json::FNode &node, i64 &value);

    // Read the unsigned VALUE that NODE holds as a JSON number or its decimal string, refusing a
    // sign and a value past 64 bits.
    bool JsonReadQuoted(lib_json::FNode &node, u64 &value);

    // Read VALUE from NODE, a JSON number or its decimal string within 32 bits (form int);
    // an enum reads as its number only.
    bool JsonReadInt(lib_json::FNode &node, i32 &value);

    // Read the unsigned 32-bit VALUE from NODE (form int).
    bool JsonReadInt(lib_json::FNode &node, u32 &value);

    // Read VALUE from NODE, a JSON number, its string, or "NaN", "Infinity" or "-Infinity"
    // (form real).  strtod rounds correctly, and a number past the double range is refused.
    bool JsonReadReal(lib_json::FNode &node, double &value);

    // Read the float VALUE from NODE as JsonReadReal reads a double, refusing a finite number
    // past the float range (form real).
    bool JsonReadReal(lib_json::FNode &node, float &value);

    // Read VALUE from NODE, a JSON string (form string); return false for another type.
    bool JsonReadString(lib_json::FNode &node, algo::cstring &value);

    // Read the bytes VALUE from NODE, a JSON string in the standard or the URL-safe base64
    // alphabet, padded or not, as proto3 JSON reads it (form base64).
    bool JsonReadBase64(lib_json::FNode &node, algo::ByteAry &value);

    // Read the bytes VALUE from NODE, a hex JSON string of either case (form hex).
    bool JsonReadHex(lib_json::FNode &node, algo::ByteAry &value);

    // Begin a length-delimited submessage, written in place after its tag: reserve one byte
    // of BUF for its length, and return the offset where its body starts (EndSubmsg).
    i64 BeginSubmsg(algo::ByteAry &buf);

    // End the submessage whose body began at START (BeginSubmsg): write its length into the
    // byte before it, and when the length needs more than one varint byte, move the body up
    // to make room.  The bytes match a body encoded apart and written with EncodeBytes; a
    // body under 128 bytes, most of them, moves no byte, and no length allocates beyond BUF.
    void EndSubmsg(algo::ByteAry &buf, i64 start);

    // Look up PATH, JSON keys and decimal element indexes joined by dots, in BODY, the protobuf of
    // message MSG, and on found put the value the path ends at into VALUE; a field the body lacks is missing.
    lib_pb::Find PbufField(lib_pb::FPbmsg &msg, algo::memptr body, algo::strptr path, lib_pb::Value &value);

    // Compile PATH, JSON keys and decimal element indexes joined by dots, of message MSG into READ: one step
    // per field, the index folded into its repeated field's step.  A path whose outcome needs no body (empty,
    // a list of MSG, an unknown name or a bad index) is settled now.
    void PbreadInit(lib_pb::FPbmsg &msg, algo::strptr path, lib_pb::Pbread &read);

    // Compile WIRE, field numbers joined by dots, each repeated one with ':' and its element index, into
    // READ: every step reads a message, and the last a string, bytes or a message.  A step that does not
    // read as a number is missing, settled now.
    void PbreadWireInit(algo::strptr wire, lib_pb::Pbread &read);

    // Read each of the N READS (PbreadInit, PbreadWireInit) out of BODY, a protobuf of the message they were
    // compiled for, into its find and value.  One scan of a message looks for the next step of every read
    // that stands in that message, so reads that share a prefix share its scans (ScanScope).  A value
    // of a message that occurs more than once points into its merge (FDb.merge), until the next call.
    void PbufFieldN(algo::memptr body, lib_pb::Pbread *reads, int n);

    // Read into VALUE the next element of the repeated message field KEY in SCOPE, and move SCOPE past
    // it; missing at SCOPE's end.  Element I is the one PbufField reads at index I.
    lib_pb::Find PbufNext(algo::memptr &scope, lib_pb::FPbkey &key, lib_pb::Value &value);

    // Write to WIRE the number path of READ, which PbreadWireInit compiles back: each field's number, with
    // ':' and the element index for a repeated one, joined by dots, and return the field the path ends at.
    // Return NULL, writing nothing, for a path settled at compile (empty, missing) or one that ends at a
    // list; a number path names no field, so it writes its numbers and returns NULL.
    lib_pb::FPbkey *PathWire(lib_pb::Pbread &read, algo::cstring &wire);

    // Append to OUT the proto3 JSON text of VALUE, which PbufField read, as a parse of that JSON holds it,
    // and return its JSON type: a message, the whole body or a list is an object or array with no text.
    lib_json_FNode_type_Enum ValueText(lib_pb::Value &value, algo::cstring &out);

    // Return the bytes a length-delimited field numbered FLD takes on the wire with a body of N
    // bytes: its tag, the varint of N and the body, as EncodeTag and EncodeBytes write it.
    i64 LenFieldBytes(u32 fld, i64 n);

    // Read the first field of MSG, a protobuf message on the wire, into FIELD and move MSG past
    // it.  Return false, leaving MSG as it was, when MSG holds no whole field there: a field
    // walk takes the offset of the failure from MSG.  Every walk of a message's fields that
    // keeps or copies a field as sent reads it here.
    bool NextField(algo::memptr &msg, lib_pb::Field &field);

    // Walk MSG, a protobuf message on the wire, once: count each field whose number is in LIST
    // and keep the last in FIELDS.last, and copy every other field, as sent, to FIELDS.hdr, in
    // order.  Fields_list_curs walks the listed fields again from FIELDS.msg, the part of MSG
    // that decoded, so the walk keeps no record per field and its memory stays within MSG's size.
    // LIST and LENFLD are sets of field numbers below 64, bit N for field N (FieldBit).  Return
    // false, with FIELDS.bad the offset in MSG of the field that fails, when a field does not
    // decode or a field numbered in LENFLD is not length-delimited.  A split that copies a
    // message's header and deals out its list reads each field of the message here, once.
    bool SplitFields(algo::memptr msg, u64 list, u64 lenfld, lib_pb::Fields &fields);

    // Move CURS to the next listed field of its message, or past the end.
    void Fields_list_curs_Next(lib_pb::Fields_list_curs &curs);

    // Start CURS at the first listed field of FIELDS, as SplitFields read them.
    void Fields_list_curs_Reset(lib_pb::Fields_list_curs &curs, lib_pb::Fields &fields);

    // Whether CURS stands on a listed field.
    bool Fields_list_curs_ValidQ(lib_pb::Fields_list_curs &curs);

    // The listed field CURS stands on.
    lib_pb::Field &Fields_list_curs_Access(lib_pb::Fields_list_curs &curs);

    // -------------------------------------------------------------------
    // include/lib_pb.inl.h
    //

    // Encode protobuf tag: (field_number << 3) | wire_type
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

    // Return the bit of field number FLD in a set of field numbers (SplitFields): bit FLD, or 0
    // for a number of 64 or more, which no such set holds.
    inline u64 FieldBit(u32 fld);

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
