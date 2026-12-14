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
// Source: cpp/lib_pb/lib_pb.cpp
//

#include "include/algo.h"
#include "include/lib_pb.h"
#include "include/lib_pb.inl.h"
#include <cmath>

// Decode length-delimited bytes from buf into result, which points into buf's
// memory (zero-copy)
bool lib_pb::DecodeSubmsg(algo::memptr &buf, algo::memptr &result) {
    u32 len(0);
    bool ok = algo::DecodeVLCLEU32(buf, len);
    ok = ok && algo::DecodeNBytes(buf, len, result);
    return ok;
}

// Decode length-delimited string
bool lib_pb::DecodeString(algo::memptr &buf, algo::cstring &result) {
    algo::memptr bytes;
    bool ok = lib_pb::DecodeSubmsg(buf, bytes);
    if (ok) {
        result = strptr((char*)bytes.elems, bytes.n_elems);
    }
    return ok;
}

// Decode length-delimited bytes into a ByteAry.  The decoded value replaces what
// RESULT held, as DecodeString does with a cstring: the generated codec decodes
// a singular field in place, so a repeated field number must leave the later
// value alone and a reused record must not accumulate payloads.
bool lib_pb::DecodeBytes(algo::memptr &buf, algo::ByteAry &result) {
    algo::memptr bytes;
    bool ok = lib_pb::DecodeSubmsg(buf, bytes);
    if (ok) {
        ary_Setary(result, bytes);
    }
    return ok;
}

// Skip an unknown field based on its wire type
// wire_type 0: varint
// wire_type 1: 64-bit fixed
// wire_type 2: length-delimited
// wire_type 5: 32-bit fixed
bool lib_pb::SkipField(algo::memptr &buf, u8 wire_type) {
    bool ok = false;
    if (wire_type == 0) {
        // Varint: read and discard
        u64 tmp(0);
        ok = algo::DecodeVLCLEU64(buf, tmp);
    } else if (wire_type == 1) {
        // 64-bit: skip 8 bytes
        ok = elems_N(buf) >= 8;
        if (ok) {
            buf = RestFrom(buf, 8);
        }
    } else if (wire_type == 2) {
        // Length-delimited: read length, skip that many bytes
        algo::memptr tmp;
        ok = lib_pb::DecodeSubmsg(buf, tmp);
    } else if (wire_type == 5) {
        // 32-bit: skip 4 bytes
        ok = elems_N(buf) >= 4;
        if (ok) {
            buf = RestFrom(buf, 4);
        }
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Begin a tree that a generated PbufTree builds: from now on TreeRoomQ allows at most
// MAXNODE lib_json nodes, counted by lib_json's own count of node allocations.
void lib_pb::TreeBegin(i64 maxnode) {
    _db.tree_alloc = lib_json::_db.trace.alloc__db_node;
    _db.tree_max = maxnode;
}

// True while the tree TreeBegin began has made at most tree_max nodes.  A protobuf field
// of 2 bytes makes 2 nodes, so a tree is bounded by its nodes, not by its input.
bool lib_pb::TreeRoomQ() {
    return lib_json::_db.trace.alloc__db_node - _db.tree_alloc <= u64(_db.tree_max);
}

// Append to OUT the text of the JSON TEXT a printer of lib_json wrote (JsonForm<Form>): a
// JSON string without its quotes, else TEXT, and return the node type that holds it.  The
// forms TreeText<Form> takes print no escape inside a string, so no escape is undone.
static lib_json_FNode_type_Enum TreeTextOf(algo::cstring &out, algo::strptr text) {
    bool quoted = algo::StartsWithQ(text, "\"");
    out << (quoted ? algo::strptr(ch_GetRegion(text, 1, elems_N(text) - 2)) : text);
    return quoted ? lib_json_FNode_type_string : lib_json_FNode_type_number;
}

// Append VALUE as a JSON boolean (form bool), which a node holds as its type alone.  Each
// TreeText<Form> appends to OUT, the value of a lib_json node, the text a parse of the value's
// JSON in form <form> (dmmeta.jsonform) makes, and returns the node's type, so the generated
// PbufTree writes a new node and rewrites a node the wire repeats alike.
lib_json_FNode_type_Enum lib_pb::TreeTextBool(algo::cstring &out, bool value) {
    (void)out;
    return value ? lib_json_FNode_type_true : lib_json_FNode_type_false;
}

// Append VALUE as a JSON number (form int).
lib_json_FNode_type_Enum lib_pb::TreeTextInt(algo::cstring &out, i64 value) {
    tempstr text;
    lib_json::JsonFormInt(text, value);
    return TreeTextOf(out, text);
}

// Append VALUE as a decimal string (form quoted).
lib_json_FNode_type_Enum lib_pb::TreeTextQuoted(algo::cstring &out, i64 value) {
    tempstr text;
    lib_json::JsonFormQuoted(text, value);
    return TreeTextOf(out, text);
}

// Append the unsigned VALUE as a decimal string (form quoted).
lib_json_FNode_type_Enum lib_pb::TreeTextQuoted(algo::cstring &out, u64 value) {
    tempstr text;
    lib_json::JsonFormQuoted(text, value);
    return TreeTextOf(out, text);
}

// Append VALUE as a number, or as the string "NaN", "Infinity" or "-Infinity" (form real).
lib_json_FNode_type_Enum lib_pb::TreeTextReal(algo::cstring &out, double value) {
    tempstr text;
    lib_json::JsonFormReal(text, value);
    return TreeTextOf(out, text);
}

// Append the float VALUE as TreeTextReal of a double does, in the digits of the float.
lib_json_FNode_type_Enum lib_pb::TreeTextReal(algo::cstring &out, float value) {
    tempstr text;
    lib_json::JsonFormReal(text, value);
    return TreeTextOf(out, text);
}

// Append the string VALUE as a parse of its JSON text holds it (form string): each byte that
// begins no valid UTF-8 sequence becomes U+FFFD, as lib_json::JsonSerializeString writes it.
lib_json_FNode_type_Enum lib_pb::TreeTextString(algo::cstring &out, algo::strptr value) {
    ch_Reserve(out, elems_N(value));
    int i = 0;
    while (i < elems_N(value)) {
        int run = i;
        while (run < elems_N(value) && u8(value[run]) < 0x80) {
            run++;
        }
        out << algo::strptr(value.elems + i, run - i);
        int seq_len = run < elems_N(value) ? algo::Utf8SeqLen(value, run) : 0;
        if (seq_len > 0) {
            out << algo::strptr(value.elems + run, seq_len);
        } else if (run < elems_N(value)) {
            out << "\xef\xbf\xbd";
        }
        i = run == elems_N(value) ? run : run + (seq_len > 0 ? seq_len : 1);
    }
    return lib_json_FNode_type_string;
}

// Append the bytes VALUE as a base64 string (form base64).
lib_json_FNode_type_Enum lib_pb::TreeTextBase64(algo::cstring &out, algo::memptr value) {
    tempstr text;
    lib_json::JsonFormBase64(text, value);
    return TreeTextOf(out, text);
}

// Append the bytes VALUE as a lowercase hex string (form hex).
lib_json_FNode_type_Enum lib_pb::TreeTextHex(algo::cstring &out, algo::memptr value) {
    tempstr text;
    lib_json::JsonFormHex(text, value);
    return TreeTextOf(out, text);
}

// Return the value of KEY in OBJ, or NULL when OBJ lacks KEY or holds null there,
// which proto3 JSON reads as the field's default.
lib_json::FNode *lib_pb::JsonField(lib_json::FNode &obj, algo::strptr key) {
    lib_json::FNode *ret = lib_json::FindMapValue(&obj, key);
    return ret && ret->type != lib_json_FNode_type_null ? ret : NULL;
}

// Read VALUE from NODE, a JSON true or false (form bool); return false for another type.
bool lib_pb::JsonReadBool(lib_json::FNode &node, bool &value) {
    value = node.type == lib_json_FNode_type_true;
    return value || node.type == lib_json_FNode_type_false;
}

// Return true when NODE is a JSON number or string of decimal characters (digits, sign, point,
// exponent) that opens with a digit, or with '-' and a digit when SIGN; the strto* parsers
// skip whitespace, take '+', hex and "inf", stop at a NUL, and strtoull negates a '-'.
static bool JsonDecimalQ(lib_json::FNode &node, bool sign) {
    strptr text(node.value);
    int at = sign && ch_N(text) > 0 && text[0] == '-' ? 1 : 0;
    bool ok = (node.type == lib_json_FNode_type_number || node.type == lib_json_FNode_type_string)
        && at < ch_N(text) && algo_lib::DigitCharQ(text[at]);
    frep_(i, ch_N(text)) {
        ok = ok && strchr("0123456789+-.eE", text[i]) && text[i] != 0;
    }
    return ok;
}

// Read VALUE from NODE, a JSON number or its decimal string (form quoted); a value past 64
// bits is refused, since strtoll reports it where algo's parsers saturate.
bool lib_pb::JsonReadQuoted(lib_json::FNode &node, i64 &value) {
    char *end = NULL;
    errno = 0;
    value = strtoll(algo::Zeroterm(node.value), &end, 10);
    return JsonDecimalQ(node, true) && errno == 0 && *end == 0;
}

// Read the unsigned VALUE that NODE holds as a JSON number or its decimal string, refusing a
// sign and a value past 64 bits.
bool lib_pb::JsonReadQuoted(lib_json::FNode &node, u64 &value) {
    char *end = NULL;
    errno = 0;
    value = strtoull(algo::Zeroterm(node.value), &end, 10);
    return JsonDecimalQ(node, false) && errno == 0 && *end == 0;
}

// Read VALUE from NODE, a JSON number or its decimal string within 32 bits (form int);
// an enum reads as its number only.
bool lib_pb::JsonReadInt(lib_json::FNode &node, i32 &value) {
    i64 wide = 0;
    bool ok = JsonReadQuoted(node, wide) && wide == i32(wide);
    value = i32(wide);
    return ok;
}

// Read the unsigned 32-bit VALUE from NODE (form int).
bool lib_pb::JsonReadInt(lib_json::FNode &node, u32 &value) {
    u64 wide = 0;
    bool ok = JsonReadQuoted(node, wide) && wide == u32(wide);
    value = u32(wide);
    return ok;
}

// Read VALUE from NODE, a JSON number, its string, or "NaN", "Infinity" or "-Infinity"
// (form real).  strtod rounds correctly, and a number past the double range is refused.
bool lib_pb::JsonReadReal(lib_json::FNode &node, double &value) {
    char *end = NULL;
    value = strtod(algo::Zeroterm(node.value), &end);
    bool ok = node.type == lib_json_FNode_type_number || node.type == lib_json_FNode_type_string;
    if (ok && node.value == "NaN") {
        value = NAN;
    } else if (ok && node.value == "Infinity") {
        value = INFINITY;
    } else if (ok && node.value == "-Infinity") {
        value = -INFINITY;
    } else {
        ok = JsonDecimalQ(node, true) && *end == 0 && !std::isinf(value);
    }
    return ok;
}

// Read the float VALUE from NODE as JsonReadReal reads a double, refusing a finite number
// past the float range (form real).
bool lib_pb::JsonReadReal(lib_json::FNode &node, float &value) {
    double wide = 0;
    bool ok = JsonReadReal(node, wide);
    value = float(wide);
    return ok && (std::isinf(wide) || !std::isinf(value));
}

// Read VALUE from NODE, a JSON string (form string); return false for another type.
bool lib_pb::JsonReadString(lib_json::FNode &node, algo::cstring &value) {
    value = node.value;
    return node.type == lib_json_FNode_type_string;
}

// Read the bytes VALUE from NODE, a JSON string in the standard or the URL-safe base64
// alphabet, padded or not, as proto3 JSON reads it (form base64).
bool lib_pb::JsonReadBase64(lib_json::FNode &node, algo::ByteAry &value) {
    cstring text(node.value);
    for (i64 i = 0; i < ch_N(text); i++) {
        char &c = text.ch_elems[i];
        c = c == '-' ? '+' : c == '_' ? '/' : c;
    }
    cstring bytes;
    bool ok = node.type == lib_json_FNode_type_string && algo::strptr_ReadBase64(text, bytes);
    ary_Setary(value, algo::strptr_ToMemptr(bytes));
    return ok;
}

// Read the bytes VALUE from NODE, a hex JSON string of either case (form hex).
bool lib_pb::JsonReadHex(lib_json::FNode &node, algo::ByteAry &value) {
    bool ok = node.type == lib_json_FNode_type_string && ch_N(node.value) % 2 == 0;
    ary_RemoveAll(value);
    for (int i = 0; ok && i < ch_N(node.value); i += 2) {
        u8 hi = 0;
        u8 lo = 0;
        ok = algo::ParseHex1(node.value.ch_elems[i], hi) && algo::ParseHex1(node.value.ch_elems[i + 1], lo);
        ary_Alloc(value) = u8(hi << 4 | lo);
    }
    return ok;
}

// Begin a length-delimited submessage, written in place after its tag: reserve one byte
// of BUF for its length, and return the offset where its body starts (EndSubmsg).
i64 lib_pb::BeginSubmsg(algo::ByteAry &buf) {
    ary_Alloc(buf) = 0;
    return ary_N(buf);
}

// End the submessage whose body began at START (BeginSubmsg): write its length into the
// byte before it, and when the length needs more than one varint byte, move the body up
// to make room.  The bytes match a body encoded apart and written with EncodeBytes; a
// body under 128 bytes, most of them, moves no byte.
void lib_pb::EndSubmsg(algo::ByteAry &buf, i64 start) {
    u64 len = u64(ary_N(buf) - start);
    if (len < 128) {
        buf.ary_elems[start - 1] = u8(len);
    } else {
        algo::ByteAry prefix;
        algo::EncodeVLCLEU64(prefix, len);
        i64 extra = ary_N(prefix) - 1;
        algo::aryptr<u8> room = ary_AllocN(buf, extra);
        (void)room;
        memmove(buf.ary_elems + start + extra, buf.ary_elems + start, len);
        memcpy(buf.ary_elems + start - 1, prefix.ary_elems, ary_N(prefix));
    }
}
