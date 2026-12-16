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
// body under 128 bytes, most of them, moves no byte, and no length allocates beyond BUF.
void lib_pb::EndSubmsg(algo::ByteAry &buf, i64 start) {
    i64 len = ary_N(buf) - start;
    int nbyte = algo::VLCLEU64Bytes(u64(len));
    if (nbyte == 1) {
        buf.ary_elems[start - 1] = u8(len);
    } else {
        // the varint lands past the body, then moves into the gap the body leaves
        u8 prefix[10];
        algo::EncodeVLCLEU64(buf, u64(len));
        memcpy(prefix, buf.ary_elems + start + len, nbyte);
        memmove(buf.ary_elems + start - 1 + nbyte, buf.ary_elems + start, len);
        memcpy(buf.ary_elems + start - 1, prefix, nbyte);
        ary_RemoveLast(buf);
    }
}

// -----------------------------------------------------------------------------

// Read one value of TYPE with wire type WT off the front of BUF into VALUE, which names KEY, through
// the dispatch amc generates from amcdb.pbtype (PbtypeDecode).  Return false when WT is not the
// type's wire type or the bytes end early.
static bool ReadValue(algo::memptr &buf, lib_pb::FPbtype &type, lib_pb::FPbkey *key, u8 wt, lib_pb::Value &value) {
    value = lib_pb::Value();
    value.p_key = key;
    return wt == type.wire_type && lib_pb::PbtypeDecode(type.descnum, buf, value.i, value.d, value.str);
}

// Add the body of SEEK's message, which the scan just read into SEEK.value, to the merge of the earlier
// occurrence PREV (FDb.merge), as proto3 merges a singular message that occurs twice: their bytes concatenated.
static void MergeSubmsg(lib_pb::Pbseek &seek, algo::memptr prev) {
    if (!seek.p_merge) {
        seek.p_merge = &lib_pb::merge_Alloc();
        ary_Setary(seek.p_merge->buf, prev);
    }
    ary_Addary(seek.p_merge->buf, seek.value.str);
    seek.value.str = ary_Getary(seek.p_merge->buf);
}

// Scan the message SCAN for the N SEEKS, as proto3 reads it: a singular field takes its last
// occurrence, a singular message merges its occurrences (MergeSubmsg), a member of a oneof loses its
// hit to a later member, and a repeated field takes element idx, packed or not; a value that does not
// read makes its seek bad.  The scan reads SCAN to its end, unless every seek is a repeated one that
// hit or went bad, and returns false when the bytes do not decode.
static bool ScanScope(algo::memptr &scan, lib_pb::Pbseek *seeks, int n) {
    bool ok = true;
    // a singular seek reads to the end, since a later occurrence replaces its value
    int nopen = 0;
    bool tail = false;
    for (int i = 0; i < n; i++) {
        nopen += seeks[i].p_step->rep ? 1 : 0;
        tail = tail || !seeks[i].p_step->rep;
    }
    while (ok && (tail || nopen > 0) && elems_N(scan) > 0) {
        u32 tag = 0;
        u8 wt = 0;
        ok = lib_pb::DecodeTag(scan, tag, wt);
        for (int i = 0; ok && i < n; i++) {
            lib_pb::Pbseek &seek = seeks[i];
            lib_pb::Pbstep &step = *seek.p_step;
            algo::memptr at = scan;
            lib_pb::FPbkey *other = step.p_msg && step.p_key->oneof_bit && step.number != tag ? lib_pb::ind_pbnum_Find(*step.p_msg, tag) : NULL;
            if (other && other->oneof_bit == step.p_key->oneof_bit) {
                seek.hit = false;
                seek.p_merge = NULL;
                seek.value = lib_pb::Value();
            } else if (step.number != tag || seek.bad || (step.rep && seek.hit)) {
            } else if (step.rep && step.p_pbtype->wire_type != 2 && wt == 2) {
                algo::memptr run;
                bool vok = lib_pb::DecodeSubmsg(at, run);
                while (vok && !seek.hit && elems_N(run) > 0) {
                    vok = ReadValue(run, *step.p_pbtype, step.p_key, step.p_pbtype->wire_type, seek.value);
                    seek.hit = vok && seek.nseen++ == step.idx;
                }
                seek.bad = !vok;
                nopen -= seek.hit || seek.bad ? 1 : 0;
            } else if (step.rep) {
                seek.bad = !ReadValue(at, *step.p_pbtype, step.p_key, wt, seek.value);
                seek.hit = !seek.bad && seek.nseen++ == step.idx;
                nopen -= seek.hit || seek.bad ? 1 : 0;
            } else {
                algo::memptr prev = seek.value.str;
                bool merge = seek.hit && step.p_pbtype->descnum == amcdb_Pbtype_descnum_message;
                seek.bad = !ReadValue(at, *step.p_pbtype, step.p_key, wt, seek.value);
                seek.hit = !seek.bad;
                if (seek.hit && merge) {
                    MergeSubmsg(seek, prev);
                }
            }
        }
        ok = ok && lib_pb::SkipField(scan, wt);
    }
    return ok;
}

// Look up PATH, JSON keys and decimal element indexes joined by dots, in BODY, the protobuf of
// message MSG, and on found put the value the path ends at into VALUE; a field the body lacks is missing.
lib_pb::Find lib_pb::PbufField(lib_pb::FPbmsg &msg, algo::memptr body, algo::strptr path, lib_pb::Value &value) {
    lib_pb::Pbread read;
    lib_pb::PbreadInit(msg, path, read);
    lib_pb::PbufFieldN(body, &read, 1);
    value = read.value;
    return read.find;
}

// Compile PATH, JSON keys and decimal element indexes joined by dots, of message MSG into READ: one step
// per field, the index folded into its repeated field's step.  A path whose outcome needs no body (empty,
// a list of MSG, an unknown name or a bad index) is settled now.
void lib_pb::PbreadInit(lib_pb::FPbmsg &msg, algo::strptr path, lib_pb::Pbread &read) {
    read = lib_pb::Pbread();
    read.path = path;
    read.find = lib_pb_Find_found;
    lib_pb::FPbmsg *cur = &msg;
    algo::StringIter iter(path);
    while (read.find == lib_pb_Find_found && !iter.EofQ()) {
        algo::strptr comp = algo::GetTokenChar(iter, '.');
        lib_pb::Pbstep *last = step_N(read) > 0 ? &step_qLast(read) : NULL;
        lib_pb::FPbkey *key = cur ? lib_pb::ind_pbkey_Find(*cur, comp) : NULL;
        i64 idx = -1;
        if (last && last->rep && last->idx < 0) {
            bool ok = i64_ReadStrptrMaybe(idx, comp) && idx >= 0;
            last->idx = ok ? idx : -1;
            read.find = ok ? lib_pb::Find(lib_pb_Find_found) : lib_pb::Find(lib_pb_Find_missing);
        } else if (key) {
            lib_pb::Pbstep &step = step_Alloc(read);
            step.number = key->number;
            step.p_pbtype = key->p_pbtype;
            step.rep = key->rep;
            step.p_key = key;
            step.p_msg = cur;
            cur = key->p_msg;
        } else {
            read.find = lib_pb_Find_missing;
        }
    }
    lib_pb::Pbstep *last = step_N(read) > 0 ? &step_qLast(read) : NULL;
    read.list = read.find == lib_pb_Find_found && last && last->rep && last->idx < 0;
    read.pre = read.find != lib_pb_Find_found || step_N(read) == 0 || (read.list && step_N(read) == 1);
    if (read.pre && read.list) {
        read.value.p_key = last->p_key;
        read.value.list = true;
    }
}

// Compile WIRE, field numbers joined by dots, each repeated one with ':' and its element index, into
// READ: every step reads a message, and the last a string, bytes or a message.  A step that does not
// read as a number is missing, settled now.
void lib_pb::PbreadWireInit(algo::strptr wire, lib_pb::Pbread &read) {
    read = lib_pb::Pbread();
    read.path = wire;
    read.find = lib_pb_Find_found;
    algo::StringIter iter(wire);
    while (read.find == lib_pb_Find_found && !iter.EofQ()) {
        algo::strptr comp = algo::GetTokenChar(iter, '.');
        i64 idx = -1;
        u32 number = 0;
        int colon = algo::FindChar(comp, ':');
        bool ok = u32_ReadStrptrMaybe(number, colon >= 0 ? algo::FirstN(comp, colon) : comp);
        if (colon >= 0) {
            ok = ok && i64_ReadStrptrMaybe(idx, algo::RestFrom(comp, colon + 1));
        }
        ok = ok && number > 0 && (colon < 0 || idx >= 0);
        if (ok) {
            lib_pb::Pbstep &step = step_Alloc(read);
            step.number = number;
            step.p_pbtype = &lib_pb::ind_pbtype_FindX("message");
            step.rep = colon >= 0;
            step.idx = idx;
        }
        read.find = ok ? lib_pb::Find(lib_pb_Find_found) : lib_pb::Find(lib_pb_Find_missing);
    }
    if (read.find == lib_pb_Find_found && step_N(read) > 0) {
        step_qLast(read).p_pbtype = &lib_pb::ind_pbtype_FindX("bytes");
    }
    read.pre = read.find != lib_pb_Find_found || step_N(read) == 0;
}

// Read each of the N READS (PbreadInit, PbreadWireInit) out of BODY, a protobuf of the message they were
// compiled for, into its find and value.  One scan of a message looks for the next step of every read
// that stands in that message, so reads that share a prefix share its scans (ScanScope).  A value
// of a message that occurs more than once points into its merge (FDb.merge), until the next call.
void lib_pb::PbufFieldN(algo::memptr body, lib_pb::Pbread *reads, int n) {
    lib_pb::merge_RemoveAll();
    for (int i = 0; i < n; i++) {
        lib_pb::Pbread &read = reads[i];
        read.open = !read.pre;
        if (read.pre && read.find == lib_pb_Find_found && step_N(read) == 0) {
            read.value = lib_pb::Value();
            read.value.str = body;
        } else if (!read.pre) {
            read.find = lib_pb_Find_missing;
            read.value = lib_pb::Value();
            read.istep = 0;
            read.scope = body;
        }
    }
    for (int i = 0; i < n; i++) {
        while (reads[i].open) {
            algo::memptr scope = reads[i].scope;
            lib_pb::seek_RemoveAll();
            for (int j = i; j < n; j++) {
                lib_pb::Pbread &read = reads[j];
                if (read.open && read.scope.elems == scope.elems && elems_N(read.scope) == elems_N(scope)) {
                    lib_pb::Pbseek &seek = lib_pb::seek_Alloc();
                    seek.p_step = &step_qFind(read, read.istep);
                    seek.i_read = j;
                }
            }
            algo::aryptr<lib_pb::Pbseek> seeks = lib_pb::seek_Getary();
            bool ok = ScanScope(scope, seeks.elems, int(seeks.n_elems));
            for (int k = 0; k < seeks.n_elems; k++) {
                lib_pb::Pbseek &seek = seeks[k];
                lib_pb::Pbread &read = reads[seek.i_read];
                int nscan = int(step_N(read)) - (read.list ? 1 : 0);
                // an element of a repeated field is settled when the scan passes it; a singular value only at the end
                if (seek.bad || !seek.hit || (!ok && !seek.p_step->rep)) {
                    read.find = ok && !seek.bad ? lib_pb::Find(lib_pb_Find_missing) : lib_pb::Find(lib_pb_Find_unparsed);
                    read.open = false;
                } else if (read.istep + 1 < nscan) {
                    read.istep++;
                    read.scope = seek.value.str;
                } else if (read.list) {
                    read.find = lib_pb_Find_found;
                    read.value.p_key = step_qLast(read).p_key;
                    read.value.list = true;
                    read.open = false;
                } else {
                    read.find = lib_pb_Find_found;
                    read.value = seek.value;
                    read.open = false;
                }
            }
        }
    }
    // the seeks point into the reads' steps, which the caller owns
    lib_pb::seek_RemoveAll();
}

// Read into VALUE the next element of the repeated message field KEY in SCOPE, and move SCOPE past
// it; missing at SCOPE's end.  Element I is the one PbufField reads at index I.
lib_pb::Find lib_pb::PbufNext(algo::memptr &scope, lib_pb::FPbkey &key, lib_pb::Value &value) {
    lib_pb::Pbstep step;
    step.number = key.number;
    step.p_pbtype = key.p_pbtype;
    step.rep = true;
    step.idx = 0;
    step.p_key = &key;
    lib_pb::Pbseek seek;
    seek.p_step = &step;
    bool ok = ScanScope(scope, &seek, 1);
    value = seek.value;
    return !ok || seek.bad ? lib_pb::Find(lib_pb_Find_unparsed) : seek.hit ? lib_pb::Find(lib_pb_Find_found) : lib_pb::Find(lib_pb_Find_missing);
}

// Write to WIRE the number path of READ, which PbreadWireInit compiles back: each field's number, with
// ':' and the element index for a repeated one, joined by dots, and return the field the path ends at.
// Return NULL, writing nothing, for a path settled at compile (empty, missing) or one that ends at a
// list; a number path names no field, so it writes its numbers and returns NULL.
lib_pb::FPbkey *lib_pb::PathWire(lib_pb::Pbread &read, algo::cstring &wire) {
    ch_RemoveAll(wire);
    lib_pb::FPbkey *ret = NULL;
    if (!read.pre && !read.list) {
        ind_beg(lib_pb::Pbread_step_curs, step, read) {
            wire << (ch_N(wire) > 0 ? "." : "") << step.number;
            if (step.rep) {
                wire << ":" << step.idx;
            }
            ret = step.p_key;
        }ind_end;
    }
    return ret;
}

// Append to OUT the proto3 JSON text of VALUE, which PbufField read, as a parse of that JSON holds it,
// and return its JSON type: a message, the whole body or a list is an object or array with no text.
lib_json_FNode_type_Enum lib_pb::ValueText(lib_pb::Value &value, algo::cstring &out) {
    u8 descnum = value.p_key ? value.p_key->p_pbtype->descnum : u8(amcdb_Pbtype_descnum_message);
    lib_json_FNode_type_Enum ret = lib_json_FNode_type_object;
    if (value.list) {
        ret = lib_json_FNode_type_array;
    } else if (descnum == amcdb_Pbtype_descnum_string) {
        ret = lib_pb::TreeTextString(out, algo::memptr_ToStrptr(value.str));
    } else if (descnum == amcdb_Pbtype_descnum_bytes) {
        ret = value.p_key->hex ? lib_pb::TreeTextHex(out, value.str) : lib_pb::TreeTextBase64(out, value.str);
    } else if (descnum != amcdb_Pbtype_descnum_message) {
        ret = lib_pb::PbtypeText(descnum, out, value.i, value.d);
    }
    return ret;
}

// Return the bytes a length-delimited field numbered FLD takes on the wire with a body of N
// bytes: its tag, the varint of N and the body, as EncodeTag and EncodeBytes write it.
i64 lib_pb::LenFieldBytes(u32 fld, i64 n) {
    return algo::VLCLEU64Bytes((u64(fld) << 3) | 2) + algo::VLCLEU64Bytes(u64(n)) + n;
}

// Read the first field of MSG, a protobuf message on the wire, into FIELD and move MSG past
// it.  Return false, leaving MSG as it was, when MSG holds no whole field there: a field
// walk takes the offset of the failure from MSG.  Every walk of a message's fields that
// keeps or copies a field as sent reads it here.
bool lib_pb::NextField(algo::memptr &msg, lib_pb::Field &field) {
    algo::memptr walk = msg;
    bool ok = lib_pb::DecodeTag(walk, field.fld, field.wt);
    u8 *value = walk.elems;
    if (ok && field.wt == 2) {
        ok = lib_pb::DecodeSubmsg(walk, field.body);
    } else if (ok) {
        ok = lib_pb::SkipField(walk, field.wt);
        field.body = algo::memptr(value, walk.elems - value);
    }
    if (ok) {
        field.field = algo::memptr(msg.elems, walk.elems - msg.elems);
        msg = walk;
    }
    return ok;
}

// Walk MSG, a protobuf message on the wire, once: count each field whose number is in LIST
// and keep the last in FIELDS.last, and copy every other field, as sent, to FIELDS.hdr, in
// order.  Fields_list_curs walks the listed fields again from FIELDS.msg, the part of MSG
// that decoded, so the walk keeps no record per field and its memory stays within MSG's size.
// LIST and LENFLD are sets of field numbers below 64, bit N for field N (FieldBit).  Return
// false, with FIELDS.bad the offset in MSG of the field that fails, when a field does not
// decode or a field numbered in LENFLD is not length-delimited.  A split that copies a
// message's header and deals out its list reads each field of the message here, once.
bool lib_pb::SplitFields(algo::memptr msg, u64 list, u64 lenfld, lib_pb::Fields &fields) {
    bool ok = true;
    u8 *base = msg.elems;
    lib_pb::Field field;
    ary_RemoveAll(fields.hdr);
    fields.listfld = list;
    fields.nlist = 0;
    fields.last = lib_pb::Field();
    fields.bad = 0;
    while (ok && elems_N(msg) > 0) {
        u8 *start = msg.elems;
        ok = lib_pb::NextField(msg, field);
        ok = ok && (field.wt == 2 || !(lib_pb::FieldBit(field.fld) & lenfld));
        if (!ok) {
            fields.bad = start - base;
        } else if (lib_pb::FieldBit(field.fld) & list) {
            fields.nlist++;
            fields.last = field;
        } else {
            ary_Addary(fields.hdr, field.field);
        }
    }
    fields.msg = algo::memptr(base, ok ? msg.elems - base : fields.bad);
    return ok;
}

// Move CURS to the next listed field of its message, or past the end.
void lib_pb::Fields_list_curs_Next(lib_pb::Fields_list_curs &curs) {
    bool ok = true;
    curs.valid = false;
    while (ok && !curs.valid && elems_N(curs.walk) > 0) {
        ok = lib_pb::NextField(curs.walk, curs.field);
        curs.valid = ok && (lib_pb::FieldBit(curs.field.fld) & curs.listfld) != 0;
    }
}

// Start CURS at the first listed field of FIELDS, as SplitFields read them.
void lib_pb::Fields_list_curs_Reset(lib_pb::Fields_list_curs &curs, lib_pb::Fields &fields) {
    curs.walk = fields.msg;
    curs.listfld = fields.listfld;
    lib_pb::Fields_list_curs_Next(curs);
}

// Whether CURS stands on a listed field.
bool lib_pb::Fields_list_curs_ValidQ(lib_pb::Fields_list_curs &curs) {
    return curs.valid;
}

// The listed field CURS stands on.
lib_pb::Field &lib_pb::Fields_list_curs_Access(lib_pb::Fields_list_curs &curs) {
    return curs.field;
}
