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
// Source: cpp/lib_pb/json.cpp -- Proto3 JSON read into protobuf in one pass, with no tree
//
// A proto3 JSON text becomes the protobuf of the same message in one pass over its text, with
// no tree (lib_json::FScan), and PbufDecode then reads it as it reads a protobuf record.  A
// caller states the messages it reads once, field by field, from its schema rows: PbkeyAdd
// makes the key of a field (its number and protobuf type), and PbkeyHex, PbkeySub,
// PbkeyOneof and PbkeyPresent add what the rows say of it; PbkeyCheck then refuses a message
// field with no message.  Each FPbmsg finds a field by its JSON key (ind_pbkey).  A key reads
// as a view into the text, so a lookup hashes the key alone.  A scalar reads through the
// reader the generated JsonDecode calls for its type, so numbers, ids, strings and their
// errors read as JsonDecode reads them; a zero of a field without presence writes nothing,
// as PbufEncode writes it.  A second key of one field refuses the text, as lib_json refuses a
// duplicate key; a key of no field is skipped, as JsonDecode skips it.

#include "include/algo.h"
#include "include/lib_pb.h"
#include "include/lib_pb.inl.h"

// The proto3 JSON name of the protobuf field NAME, by the rule of amc's JsonName: each '_'
// before a character drops and raises that character; a last '_' drops.
static tempstr JsonName(strptr name) {
    tempstr ret;
    for (int i = 0; i < elems_N(name); i++) {
        if (name[i] == '_' && i + 1 < elems_N(name)) {
            i++;
            ret << algo::ToUpper(name[i]);
        } else if (name[i] != '_') {
            ret << name[i];
        }
    }
    return ret;
}

// Return the key of FIELD, such as otlppb.Span.name, which PbkeyAdd made.
static lib_pb::FPbkey &FieldKey(strptr field) {
    return lib_pb::ind_pbkey_FindX(lib_pb::ind_pbmsg_FindX(algo::Pathcomp(field, ".RL")), JsonName(algo::Pathcomp(field, ".RR")));
}

// Make the key of FIELD, a protobuf field such as otlppb.Span.name, in its message: its JSON
// key the camelCase name, its field NUMBER, its kind the protobuf type PB_TYPE, and PACKED for
// a repeated scalar written as one field.  A field with a key keeps it, so two callers may
// state one message.  A PB_TYPE with no kind is a named error, since the read would drop it.
void lib_pb::PbkeyAdd(strptr field, u32 number, strptr pb_type, bool packed) {
    lib_pb::FPbmsg &msg = lib_pb::ind_pbmsg_GetOrCreate(algo::Pathcomp(field, ".RL"));
    tempstr name(JsonName(algo::Pathcomp(field, ".RR")));
    if (!lib_pb::ind_pbkey_Find(msg, name)) {
        lib_pb::FPbkey &key = lib_pb::pbkey_Alloc();
        key.parent = msg.pbmsg;
        key.pbkey = name;
        key.number = number;
        key.packed = packed;
        vrfy(kind_SetStrptrMaybe(key, pb_type), tempstr() << "lib_pb.pbtype" << Keyval("field", field)
             << Keyval("pb_type", pb_type) << Keyval("comment", "no JSON read for this protobuf type: add an fconst of lib_pb.FPbkey.kind"));
        vrfy(pbkey_XrefMaybe(key), tempstr() << "lib_pb.pbkey" << Keyval("field", field));
    }
}

// Mark FIELD as a bytes field whose JSON form is hex (dmmeta.fpbufjson hex).
void lib_pb::PbkeyHex(strptr field) {
    FieldKey(field).hex = true;
}

// Give FIELD the message MSG it holds, empty for a scalar, and REP when it repeats (a JSON
// array); the message is made when no field of it was stated yet.
void lib_pb::PbkeySub(strptr field, strptr msg, bool rep) {
    lib_pb::FPbkey &key = FieldKey(field);
    key.rep = rep;
    key.p_msg = elems_N(msg) > 0 ? &lib_pb::ind_pbmsg_GetOrCreate(msg) : NULL;
}

// Make FIELD a member of the oneof ONEOF, with the bit of that oneof among the oneofs of its
// message: the bit an earlier member of ONEOF has, else the next free bit of the message.
void lib_pb::PbkeyOneof(strptr field, strptr oneof) {
    lib_pb::FPbkey &key = FieldKey(field);
    u64 used = 0;
    u64 bit = 0;
    ind_beg(lib_pb::pbmsg_c_pbkey_curs, other, lib_pb::ind_pbmsg_FindX(key.parent)) if (other.oneof_bit) {
        used |= other.oneof_bit;
        bit = other.oneof == oneof ? other.oneof_bit : bit;
    }ind_end;
    key.oneof = oneof;
    key.oneof_bit = bit ? bit : (used + 1) & ~used;
}

// Mark FIELD as one the encoder writes at its zero: a member of a presence mask
// (dmmeta.pmaskfld_member) or a field of dmmeta.fpbufalways.
void lib_pb::PbkeyPresent(strptr field) {
    FieldKey(field).present = true;
}

// Check the stated messages: a message field whose message has no field is a named error,
// since the read would drop the field.
void lib_pb::PbkeyCheck() {
    ind_beg(lib_pb::_db_pbkey_curs, key, lib_pb::_db) if (key.kind == lib_pb_FPbkey_kind_message) {
        vrfy(key.p_msg && lib_pb::ind_pbkey_N(*key.p_msg) > 0, tempstr() << "lib_pb.pbkeysub" << Keyval("message", key.parent)
             << Keyval("key", key.pbkey) << Keyval("comment", "a message field needs a pbapidb.fpbufsub row naming a message whose fields are stated (pbapi -proto)"));
    }ind_end;
}

// Write the scalar in FDb.jsonscan.tok, a value of KEY, to OUT through the lib_pb reader that
// the generated JsonDecode calls for its type: with TAG, its tag first; without, as one element
// of a packed field.  A value the reader refuses is a fault.
static void PutScalar(lib_pb::FPbkey &key, algo::ByteAry &out, bool tag) {
    lib_pb::FDb &db = lib_pb::_db;
    lib_json::FNode &tok = *db.jsonscan.tok;
    bool ok = false;
    switch (key.kind) {
    case lib_pb_FPbkey_kind_string: {
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 2);
        }
        ok = tok.type == lib_json_FNode_type_string;
        lib_pb::EncodeBytes(out, algo::strptr_ToMemptr(tok.value));
    } break;
    case lib_pb_FPbkey_kind_bytes: {
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 2);
        }
        ok = key.hex ? lib_pb::JsonReadHex(tok, db.jsonbytes) : lib_pb::JsonReadBase64(tok, db.jsonbytes);
        lib_pb::EncodeBytes(out, ary_Getary(db.jsonbytes));
    } break;
    case lib_pb_FPbkey_kind_bool: {
        bool v = false;
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 0);
        }
        ok = lib_pb::JsonReadBool(tok, v);
        lib_pb::EncodeBool(out, v);
    } break;
    case lib_pb_FPbkey_kind_int32:
    case lib_pb_FPbkey_kind_enum:
    case lib_pb_FPbkey_kind_sint32: {
        i32 v = 0;
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 0);
        }
        ok = lib_pb::JsonReadInt(tok, v);
        if (key.kind == lib_pb_FPbkey_kind_sint32) {
            lib_pb::EncodeSint32(out, v);
        } else {
            lib_pb::EncodeVarintI32(out, v);
        }
    } break;
    case lib_pb_FPbkey_kind_uint32: {
        u32 v = 0;
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 0);
        }
        ok = lib_pb::JsonReadInt(tok, v);
        lib_pb::EncodeVarintU32(out, v);
    } break;
    case lib_pb_FPbkey_kind_fixed32: {
        u32 v = 0;
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 5);
        }
        ok = lib_pb::JsonReadInt(tok, v);
        lib_pb::EncodeFixed32(out, v);
    } break;
    case lib_pb_FPbkey_kind_int64: {
        i64 v = 0;
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 0);
        }
        ok = lib_pb::JsonReadQuoted(tok, v);
        lib_pb::EncodeVarintI64(out, v);
    } break;
    case lib_pb_FPbkey_kind_sfixed64: {
        i64 v = 0;
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 1);
        }
        ok = lib_pb::JsonReadQuoted(tok, v);
        lib_pb::EncodeSfixed64(out, v);
    } break;
    case lib_pb_FPbkey_kind_uint64: {
        u64 v = 0;
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 0);
        }
        ok = lib_pb::JsonReadQuoted(tok, v);
        lib_pb::EncodeVarintU64(out, v);
    } break;
    case lib_pb_FPbkey_kind_fixed64: {
        u64 v = 0;
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 1);
        }
        ok = lib_pb::JsonReadQuoted(tok, v);
        lib_pb::EncodeFixed64(out, v);
    } break;
    case lib_pb_FPbkey_kind_double: {
        double v = 0;
        if (tag) {
            lib_pb::EncodeTag(out, key.number, 1);
        }
        ok = lib_pb::JsonReadReal(tok, v);
        lib_pb::EncodeDouble(out, v);
    } break;
    default:
        break;
    }
    db.jsonscan.ok = db.jsonscan.ok && ok;
}

// Return true when the bytes of OUT from AT, one field's tag and value, hold a zero value: a
// tag's bytes are never zero, and a zero varint, empty string or zero fixed value is all zero bytes.
static bool ZeroFieldQ(algo::ByteAry &out, i64 at) {
    algo::aryptr<u8> bytes(ary_Getary(out));
    i64 i = at;
    while (i < elems_N(bytes) && (bytes[i] & 0x80)) {
        i++;
    }
    i++;
    bool ret = true;
    for (; i < elems_N(bytes); i++) {
        ret = ret && bytes[i] == 0;
    }
    return ret;
}

// Write one value of KEY at FDb.jsonscan as one field: a message (an object), which nests one
// level below DEPTH, or a scalar, which writes nothing for a zero outside an array unless the
// encoder writes the field at zero (FPbkey.present), as PbufEncode writes it.
static void PutValue(lib_pb::FPbkey &key, int depth) {
    lib_pb::FDb &db = lib_pb::_db;
    if (key.kind == lib_pb_FPbkey_kind_message) {
        lib_pb::EncodeTag(*db.jsonpb, key.number, 2);
        i64 start = lib_pb::BeginSubmsg(*db.jsonpb);
        lib_pb::ReadJsonMessage(*key.p_msg, depth + 1);
        lib_pb::EndSubmsg(*db.jsonpb, start);
    } else {
        i64 at = ary_N(*db.jsonpb);
        lib_json::ScanScalar(db.jsonscan);
        if (db.jsonscan.ok) {
            PutScalar(key, *db.jsonpb, true);
        }
        bool zero = db.jsonscan.ok && !key.present && !key.rep && ZeroFieldQ(*db.jsonpb, at);
        while (zero && ary_N(*db.jsonpb) > at) {
            ary_RemoveLast(*db.jsonpb);
        }
    }
}

// Write the elements of the JSON array at FDb.jsonscan, the value of the repeated field KEY:
// each one field, or for a packed field one length-delimited field of all.
static void PutArray(lib_pb::FPbkey &key, int depth) {
    lib_pb::FDb &db = lib_pb::_db;
    i64 start = -1;
    lib_json::ScanTake(db.jsonscan, '[');
    if (key.packed) {
        lib_pb::EncodeTag(*db.jsonpb, key.number, 2);
        start = lib_pb::BeginSubmsg(*db.jsonpb);
    }
    bool done = !db.jsonscan.ok || lib_json::ScanPeek(db.jsonscan) == ']';
    db.jsonscan.at += db.jsonscan.ok && done;
    while (!done) {
        if (key.packed) {
            lib_json::ScanScalar(db.jsonscan);
            if (db.jsonscan.ok) {
                PutScalar(key, *db.jsonpb, false);
            }
        } else {
            PutValue(key, depth);
        }
        done = !lib_json::ScanSepMaybe(db.jsonscan, ']');
    }
    if (key.packed) {
        lib_pb::EndSubmsg(*db.jsonpb, start);
    }
}

// Write the value of KEY at FDb.jsonscan, the field's JSON value: null leaves the field out, as
// JsonDecode reads it; a repeated field takes an array (PutArray); another field one value.
static void PutField(lib_pb::FPbkey &key, int depth) {
    lib_pb::FDb &db = lib_pb::_db;
    if (lib_json::ScanPeek(db.jsonscan) == 'n') {
        lib_json::ScanScalar(db.jsonscan);
        db.jsonscan.ok = db.jsonscan.ok && db.jsonscan.tok->type == lib_json_FNode_type_null;
    } else if (key.rep) {
        PutArray(key, depth);
    } else {
        PutValue(key, depth);
    }
}

// Read the JSON object at FDb.jsonscan, a message MSG at DEPTH levels of messages (the request
// at 0), into its protobuf on FDb.jsonpb: each key of a field (MSG.ind_pbkey) writes that
// field; a key of no field skips its value; a second key of one field, or of one oneof, is a
// fault, as proto3 JSON refuses it.  The depth counts messages, as JsonDecode does.
// cpp.recursion: the depth stops at FDb.jsondepth_max messages, past which the object is a fault.
void lib_pb::ReadJsonMessage(lib_pb::FPbmsg &msg, int depth) {
    lib_pb::FDb &db = lib_pb::_db;
    db.jsonscan.ok = db.jsonscan.ok && depth < db.jsondepth_max;
    lib_json::ScanTake(db.jsonscan, '{');
    bool done = !db.jsonscan.ok || lib_json::ScanPeek(db.jsonscan) == '}';
    db.jsonscan.at += db.jsonscan.ok && done;
    u64 seen = 0;
    u64 seen_oneof = 0;
    while (!done) {
        strptr name(lib_json::ScanKey(db.jsonscan));
        lib_json::ScanTake(db.jsonscan, ':');
        lib_pb::FPbkey *key = db.jsonscan.ok ? lib_pb::ind_pbkey_Find(msg, name) : NULL;
        if (key) {
            u64 bit = u64(1) << (key->number & 63);
            db.jsonscan.ok = db.jsonscan.ok && !(seen & bit) && !(seen_oneof & key->oneof_bit);
            seen |= bit;
            seen_oneof |= key->oneof_bit;
            PutField(*key, depth);
        } else {
            lib_json::ScanSkip(db.jsonscan, 1);
        }
        done = !lib_json::ScanSepMaybe(db.jsonscan, '}');
    }
}

// Replace PB with the protobuf of the message MSGNAME, which a caller stated with PbkeyAdd,
// that the proto3 JSON text JSON holds, in one pass with no tree.  Return false for an unknown
// message, text longer than MAX bytes, text that is no JSON object, or a value its field's
// reader refuses, as the generated JsonDecode refuses it; PB is then empty.
bool lib_pb::JsonToPbuf(strptr json, strptr msgname, i64 max, algo::ByteAry &pb) {
    lib_pb::FPbmsg *msg = ind_pbmsg_Find(msgname);
    ary_RemoveAll(pb);
    _db.jsonpb = &pb;
    lib_json::ScanStart(_db.jsonscan, json);
    _db.jsonscan.ok = msg != NULL && elems_N(json) <= max;
    if (_db.jsonscan.ok) {
        lib_pb::ReadJsonMessage(*msg, 0);
    }
    bool ok = lib_json::ScanDoneMaybe(_db.jsonscan);
    _db.jsonpb = NULL;
    _db.jsonscan.text = strptr();
    if (!ok) {
        ary_RemoveAll(pb);
    }
    return ok;
}
