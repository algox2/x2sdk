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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Source: cpp/lib_x2cli/field.cpp
//

#include "include/algo.h"
#include "include/lib_x2cli.h"

//
// Field extraction.  FieldGet reads one field out of a message by a dotted path,
// looking through the wrappers around the payload.  A wrapper exposes its own
// attributes under names that begin with @: @key for a keyed message, @<name> for
// each header of a headers message.  Every other path goes on to the carried message.
// A leaf decodes by its own format: JSON members, or Avro fields by the record's
// schema.  A field reads as absent when it is missing, null, of another type than
// asked, or in a payload that does not decode; each is counted.

#include "include/lib_avro.h"
#include "include/lib_json.h"

// Return the one message wrapper MSG carries: the payload of a keyed message, of an
// event-time message or of a headers message.  NULL when MSG is no wrapper or
// carries none.
ams::MsgHeader *lib_x2cli::UnwrapMsg(ams::MsgHeader &msg) {
    ams::MsgHeader *ret = NULL;
    if (x2::KeyedMsg *keyed = x2::KeyedMsg_Castdown(msg)) {
        ret = x2::GetKeyedPayload(*keyed);
    } else if (x2::EventTimeMsg *dated = x2::EventTimeMsg_Castdown(msg)) {
        ret = payload_Get(*dated);
    } else if (x2::HeadersMsg *headers = x2::HeadersMsg_Castdown(msg)) {
        ret = x2::GetHeadersPayload(*headers);
    }
    return ret;
}

// Set VAL to the string TEXT.
static void SetString(lib_x2cli::Fieldval &val, algo::strptr text) {
    val.kind = lib_x2cli_Fieldkind_string;
    val.str = text;
}

// Set VAL absent for reason ABSENT.
static void SetAbsent(lib_x2cli::Fieldval &val, lib_x2cli::Absent absent) {
    val.kind = lib_x2cli_Fieldkind_any;
    val.absent = absent;
}

// Read the header named NAME out of the canonical header block HDR into VAL, and
// return whether HDR holds one.  Names compare without regard to ASCII case, and a
// repeated name reads as its first occurrence.
static bool FindHeader(algo::strptr hdr, algo::strptr name, lib_x2cli::Fieldval &val) {
    algo::strptr walk = hdr;
    algo::strptr hname, hvalue;
    bool found = false;
    while (!found && lib_x2prot::HdrPairNext(walk, hname, hvalue)) {
        found = algo::StrEqual(hname, name, false);
    }
    if (found) {
        SetString(val, hvalue);
    }
    return found;
}

// Read PATH out of the JSON text TEXT into VAL.  Each component names an object
// member or, as a decimal number, an array element.  A number reads as an int when it
// is a whole number that fits in 64 bits, else as a float.
static void JsonField(algo::strptr text, algo::strptr path, lib_x2cli::Fieldval &val) {
    lib_json::FParser parser;
    bool parsed = lib_json::JsonParse(parser, text) && lib_json::JsonParse(parser, algo::strptr());
    lib_json::FNode *node = parsed ? parser.root_node : NULL;
    algo::StringIter iter(path);
    while (node && !iter.EofQ()) {
        algo::strptr comp = algo::GetTokenChar(iter, '.');
        i64 idx = -1;
        if (node->type == lib_json_FNode_type_object) {
            node = lib_json::ind_objfld_Find(lib_json::FldKey(node, comp));
        } else if (node->type == lib_json_FNode_type_array && i64_ReadStrptrMaybe(idx, comp) && idx >= 0 && idx < c_child_N(*node)) {
            node = c_child_Find(*node, u64(idx));
        } else {
            node = NULL;
        }
    }
    double d = 0;
    if (!parsed) {
        SetAbsent(val, lib_x2cli_Absent_unparsed);
    } else if (!node) {
        SetAbsent(val, lib_x2cli_Absent_missing);
    } else if (node->type == lib_json_FNode_type_null) {
        SetAbsent(val, lib_x2cli_Absent_null);
    } else if (node->type == lib_json_FNode_type_true || node->type == lib_json_FNode_type_false) {
        val.kind = lib_x2cli_Fieldkind_bool;
        val.i = node->type == lib_json_FNode_type_true;
    } else if (node->type == lib_json_FNode_type_string) {
        SetString(val, node->value);
    } else if (node->type == lib_json_FNode_type_number && i64_ReadStrptrMaybe(val.i, node->value) && (tempstr() << val.i) == node->value) {
        // the integer reader takes the leading digits of 1.5 and 1e3 and reads 007 as 7, so a
        // whole number is an int only when it prints back as the text it was read from
        val.kind = lib_x2cli_Fieldkind_int;
    } else if (node->type == lib_json_FNode_type_number && double_ReadStrptrMaybe(d, node->value)) {
        val.kind = lib_x2cli_Fieldkind_float;
        val.i = 0;
        val.d = d;
    } else {
        SetAbsent(val, lib_x2cli_Absent_mismatch);
    }
}

// Read PATH out of the Avro body BODY into VAL, decoding it by the schema with id ID.
// A body whose schema is unknown, or did not parse, is unparsed.
static void AvroField(x2::SchemaId id, algo::strptr body, algo::strptr path, lib_x2cli::Fieldval &val) {
    lib_x2cli::FSchema *schema = lib_x2cli::ind_schema_Find(id);
    lib_avro::Value value;
    lib_avro::Find find = schema && schema->c_avro ? lib_avro::LookupField(*schema->c_avro, algo::strptr_ToMemptr(body), path, value) : lib_avro::Find(lib_avro_Find_unparsed);
    if (find == lib_avro_Find_unparsed) {
        SetAbsent(val, lib_x2cli_Absent_unparsed);
    } else if (find == lib_avro_Find_missing) {
        SetAbsent(val, lib_x2cli_Absent_missing);
    } else {
        switch (value.kind.value) {
        case lib_avro_Kind_null:
            SetAbsent(val, lib_x2cli_Absent_null);
            break;
        case lib_avro_Kind_boolean:
            val.kind = lib_x2cli_Fieldkind_bool;
            val.i = value.i;
            break;
        case lib_avro_Kind_int:
        case lib_avro_Kind_long:
            val.kind = lib_x2cli_Fieldkind_int;
            val.i = value.i;
            break;
        case lib_avro_Kind_float:
        case lib_avro_Kind_double:
            val.kind = lib_x2cli_Fieldkind_float;
            val.d = value.d;
            break;
        case lib_avro_Kind_string:
        case lib_avro_Kind_bytes:
        case lib_avro_Kind_fixed:
        case lib_avro_Kind_enum:
            SetString(val, value.str);
            break;
        default:
            SetAbsent(val, lib_x2cli_Absent_mismatch);
            break;
        }
    }
}

// Read the field at PATH of BODY, an app's openacr message, into VAL, by the layout
// SCHEMA that /sys/schema keeps for it; NULL when the loader holds no such layout.  An
// unsigned integer and a byte string read as a store cuts a key (lib_x2prot); a signed
// integer, a bool and a float decode here once the field lies inside the body.
static void OpenacrField(ams::MsgHeader &body, lib_x2cli::FSchema *schema, algo::strptr path, lib_x2cli::Fieldval &val) {
    bool layout = schema && ch_N(schema->layout.ctype) > 0;
    lib_x2cli::FLayoutfld *found = NULL;
    if (layout) {
        ind_beg(lib_x2cli::schema_zd_layoutfld_curs, fld, *schema) {
            found = !found && lib_x2cli::name_Get(fld) == path ? &fld : found;
        }ind_end;
    }
    x2::Indexfld fld;
    if (found) {
        gendb::Msgfield row;
        lib_x2cli::layoutfld_CopyOut(*found, row);
        lib_x2prot::OpenacrFieldFill(row, body.type, fld);
    }
    ams::MsgHeader *inbody = found ? &body : NULL;
    algo::strptr arg(fld.arg);
    bool fixed = fld.fldtype == algo_Fldtype_fixed;
    bool inside = inbody && fld.offset >= 0 && fld.width >= 0 && u64(fld.offset) + u64(fld.width) <= u64(inbody->length);
    u8 *at = inside ? (u8*)inbody + fld.offset : NULL;
    u64 id = 0;
    cstring bytes;
    if (!layout) {
        SetAbsent(val, lib_x2cli_Absent_unparsed);
    } else if (!found) {
        SetAbsent(val, lib_x2cli_Absent_missing);
    } else if (lib_x2prot::IndexfldIntQ(fld)) {
        if (lib_x2prot::IndexfldIdMaybe(fld, body, id)) {
            val.kind = lib_x2cli_Fieldkind_int;
            val.i = i64(id);
        } else {
            SetAbsent(val, lib_x2cli_Absent_unparsed);
        }
    } else if (fixed && (arg == "i8" || arg == "i16" || arg == "i32" || arg == "i64") && fld.width >= 1 && fld.width <= 8) {
        if (at) {
            u64 raw = 0;
            memcpy(&raw, at, fld.width);
            int shift = 64 - fld.width * 8;
            val.kind = lib_x2cli_Fieldkind_int;
            val.i = i64(raw << shift) >> shift;
        } else {
            SetAbsent(val, lib_x2cli_Absent_unparsed);
        }
    } else if (fixed && arg == "bool" && fld.width == 1) {
        if (at) {
            val.kind = lib_x2cli_Fieldkind_bool;
            val.i = at[0] != 0;
        } else {
            SetAbsent(val, lib_x2cli_Absent_unparsed);
        }
    } else if (fixed && (arg == "f32" || arg == "float" || arg == "f64" || arg == "double") && (fld.width == 4 || fld.width == 8)) {
        if (at) {
            float fval = 0;
            double dval = 0;
            if (fld.width == 4) {
                memcpy(&fval, at, 4);
                dval = fval;
            } else {
                memcpy(&dval, at, 8);
            }
            val.kind = lib_x2cli_Fieldkind_float;
            val.d = dval;
        } else {
            SetAbsent(val, lib_x2cli_Absent_unparsed);
        }
    } else if (lib_x2prot::IndexfldBytesQ(fld)) {
        if (lib_x2prot::IndexfldKeyMaybe(fld, body, bytes)) {
            SetString(val, bytes);
        } else {
            SetAbsent(val, lib_x2cli_Absent_unparsed);
        }
    } else {
        SetAbsent(val, lib_x2cli_Absent_mismatch);
    }
}

// Read PATH out of MSG into VAL, looking through every wrapper on the way.  The walk
// follows one message at a time, so a chain of wrappers costs a loop.
static void FindField(ams::MsgHeader &msg, algo::strptr path, lib_x2cli::Fieldval &val) {
    ams::MsgHeader *cur = &msg;
    bool done = false;
    bool attr = algo::StartsWithQ(path, "@");
    algo::strptr attrname = algo::RestFrom(path, 1);
    while (!done) {
        x2::KeyedMsg *keyed = cur ? x2::KeyedMsg_Castdown(*cur) : NULL;
        x2::HeadersMsg *headers = cur ? x2::HeadersMsg_Castdown(*cur) : NULL;
        x2::EventTimeMsg *dated = cur ? x2::EventTimeMsg_Castdown(*cur) : NULL;
        if (!cur) {
            SetAbsent(val, lib_x2cli_Absent_missing);
            done = true;
        } else if (keyed && attr && attrname == "key") {
            SetString(val, key_Getary(*keyed));
            done = true;
        } else if (headers && attr && FindHeader(hdr_Getary(*headers), attrname, val)) {
            done = true;
        } else if (keyed || headers || dated) {
            cur = lib_x2cli::UnwrapMsg(*cur);
        } else if (attr) {
            SetAbsent(val, lib_x2cli_Absent_missing);
            done = true;
        } else if (x2::RawMsg *raw = x2::RawMsg_Castdown(*cur)) {
            if (path == "") {
                SetString(val, algo::memptr_ToStrptr(data_Getary(*raw)));
            } else {
                SetAbsent(val, lib_x2cli_Absent_missing);
            }
            done = true;
        } else if (x2::TextMsg *textmsg = x2::TextMsg_Castdown(*cur)) {
            if (path == "") {
                SetString(val, data_Getary(*textmsg));
            } else {
                SetAbsent(val, lib_x2cli_Absent_missing);
            }
            done = true;
        } else if (x2::JsonMsg *json = x2::JsonMsg_Castdown(*cur)) {
            JsonField(data_Getary(*json), path, val);
            done = true;
        } else if (x2::AvroMsg *avro = x2::AvroMsg_Castdown(*cur)) {
            AvroField(avro->schema, algo::memptr_ToStrptr(data_Getary(*avro)), path, val);
            done = true;
        } else if (u32 apptype = lib_x2cli::AppmsgClusterType(*cur)) {
            // an app's message: its type number names a record on /sys/schema, and the record
            // names the layout
            lib_x2cli::FSchema *record = lib_x2cli::ind_schema_Find(lib_x2prot::GetAppmsgSchemaId(apptype));
            bool known = record && record->state == lib_x2cli_Schemastate_known;
            OpenacrField(*cur, known ? lib_x2cli::ind_schema_Find(record->layout_id) : NULL, path, val);
            done = true;
        } else {
            // a protobuf body is not decoded yet, and no other message has a payload format that
            // field extraction reads
            SetAbsent(val, lib_x2cli_Absent_unparsed);
            done = true;
        }
    }
}

// Return the field at PATH of message MSG, a payload or a wrapper around one, as WANT
// asks: of that type, or of any type for any.  A field reads as absent when no field
// is at the path, it holds a null, its value is of another type or no scalar, or the
// payload does not decode; each reason counts in the library's trace (n_field_missing,
// n_field_null, n_field_mismatch, n_field_unparsed).  An avro payload and an app's
// openacr message decode by a payload schema the loader holds (SchemaInit), and the
// loader holds a record back until its schemas settle.
lib_x2cli::Fieldval lib_x2cli::FieldGet(ams::MsgHeader &msg, algo::strptr path, lib_x2cli::Fieldkind want DFLTVAL(lib_x2cli_Fieldkind_any)) {
    lib_x2cli::Fieldval ret;
    FindField(msg, path, ret);
    if (ret.absent == lib_x2cli_Absent_none && want != lib_x2cli_Fieldkind_any && ret.kind != want) {
        SetAbsent(ret, lib_x2cli_Absent_mismatch);
    }
    switch (ret.absent.value) {
    case lib_x2cli_Absent_missing:
        _db.trace.n_field_missing++;
        break;
    case lib_x2cli_Absent_null:
        _db.trace.n_field_null++;
        break;
    case lib_x2cli_Absent_mismatch:
        _db.trace.n_field_mismatch++;
        break;
    case lib_x2cli_Absent_unparsed:
        _db.trace.n_field_unparsed++;
        break;
    default:
        break;
    }
    return ret;
}
