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
// Target: lib_x2prot (lib) -- Library containing all X2 protocols
// Exceptions: yes
// Source: cpp/lib_x2prot/schema.cpp -- Payload schemas: the schema id, and the fields of an openacr layout
//

#include "include/algo.h"
#include "include/lib_x2prot.h"

//
// A payload schema is stored on /sys/schema under its schema id, the hash of its
// format, its name and its text, so every process that meets a schema can check it
// against its key.  The office checks the layout a client sends with an index
// declaration, and lib_x2cli checks every schema it loads, so the hash lives in
// this library, which both link.
//
// An openacr layout is the payload schema of an app's own openacr message.  Its
// name is the message's ctype.  Its text is the type's gendb.msg row, then one
// gendb.msgfield row per field in ascending order of the field's key, each row as
// its generated printer writes it and ended by a newline.  The rows say where each
// field of the message sits.  The office gives each layout a type number of the
// cluster's own, from x2db_Appmsg_type_first up, and a record carries the message
// with that number in place of the one the app's build gives it.

#include "include/lib_crypto.h"

// Return the id of the schema of kind KIND, message name NAME and text TEXT: the
// first 128 bits of SHA-256 over the kind's byte, the name, one zero byte and the
// text.  The zero byte keeps the name apart from the text, since neither a
// protobuf full name nor a ctype holds one.
x2::SchemaId lib_x2prot::GetSchemaId(x2::Schemakind kind, algo::strptr name, algo::strptr text) {
    algo::ByteAry buf;
    ary_Alloc(buf) = kind.value;
    ary_Addary(buf, algo::strptr_ToMemptr(name));
    ary_Alloc(buf) = 0;
    ary_Addary(buf, algo::strptr_ToMemptr(text));
    algo::cstring digest;
    vrfy(lib_crypto::Digest("sha256", algo::memptr_ToStrptr(ary_Getary(buf)), digest), "lib_x2prot.sha256  comment:'libcrypto failed'");
    x2::SchemaId ret;
    memcpy(ret.value.value_elems, digest.ch_elems, sizeof(ret.value.value_elems));
    return ret;
}

// Return the id of the schema MSG holds.
x2::SchemaId lib_x2prot::GetSchemaId(x2::SchemaMsg &msg) {
    return GetSchemaId(msg.kind, name_Getary(msg), algo::memptr_ToStrptr(text_Getary(msg)));
}

// Return the first row of the openacr layout TEXT, its gendb.msg row: the text up
// to its first newline, or all of it when it holds none.
algo::strptr lib_x2prot::GetOpenacrFirstRow(algo::strptr text) {
    i32 eol = algo::FindChar(text, '\n');
    return eol >= 0 ? algo::FirstN(text, eol) : text;
}

// Read the first row of the openacr layout TEXT into MSG, and return why it
// cannot lay out an app's message, or an empty string when it can.  The first row
// is the gendb.msg row of the ctype NAME, and ams.MsgHeader frames the message,
// since a reader learns a message's type from its first four bytes.
tempstr lib_x2prot::OpenacrMsgMaybe(algo::strptr name, algo::strptr text, gendb::Msg &msg) {
    algo::strptr line = lib_x2prot::GetOpenacrFirstRow(text);
    tempstr ret;
    if (!gendb::Msg_ReadStrptrMaybe(msg, line)) {
        ret << "the layout's first row is no gendb.msg row";
    } else if (algo::strptr(msg.ctype) != name) {
        ret << "the layout's first row lays out " << msg.ctype << ", not " << name;
    } else if (algo::strptr(msg.payloadhdr) != "ams.MsgHeader") {
        ret << msg.ctype << " is framed by " << msg.payloadhdr << ", and a body is framed by ams.MsgHeader";
    } else if (msg.len < ssizeof(ams::MsgHeader)) {
        ret << msg.ctype << " is " << msg.len << " bytes, shorter than its own header";
    } else if (msg.type == 0 || msg.type >= u32(x2db_Appmsg_type_first)) {
        ret << msg.ctype << " has type " << msg.type << ", and an app's own type lies between 1 and "
            << (u32(x2db_Appmsg_type_first) - 1) << ", below the cluster's range";
    }
    return ret;
}

// Return why the field ROW of the openacr layout of MSG lies outside the message,
// or an empty string when it lies inside.  An inline field lies between the
// header and the message's fixed length.  A varlen field begins at the fixed
// length, and the fields that end it lie inside the fixed part.  A computed field
// (cppfunc) occupies no bytes and passes.  A layout comes from a client, so a
// store and a writer check its fields before they trust an offset.
tempstr lib_x2prot::OpenacrFieldMaybe(const gendb::Msg &msg, const gendb::Msgfield &row) {
    i64 hdr = ssizeof(ams::MsgHeader);
    i64 len = msg.len;
    bool varlen = row.fldtype == algo_Fldtype_varlen || row.fldtype == algo_Fldtype_varlen2;
    bool computed = row.fldtype == algo_Fldtype_cppfunc;
    bool endfld_ok = (row.width == 0 || (row.width >= hdr && i64(row.width) + 4 <= len))
        && (row.fldtype != algo_Fldtype_varlen2 || (row.aux >= hdr && i64(row.aux) + 4 <= len));
    tempstr ret;
    if (computed) {
        // no bytes to place
    } else if (varlen && (i64(row.offset) != len || !endfld_ok)) {
        ret << row.msgfield << " is a varlen at offset " << row.offset << " ended by fields at "
            << row.width << " and " << row.aux << ", outside the " << len << " fixed bytes of " << msg.ctype;
    } else if (!varlen && (i64(row.offset) < hdr || row.width < 0 || i64(row.offset) + row.width > len)) {
        ret << row.msgfield << " spans bytes " << row.offset << " to " << (i64(row.offset) + row.width)
            << ", outside bytes " << hdr << " to " << len << " of " << msg.ctype;
    }
    return ret;
}

// Read the first row of the openacr layout TEXT into MSG, and return why the
// layout cannot lay out an app's message of ctype NAME, or an empty string when it
// can: its gendb.msg row frames the message by ams.MsgHeader (OpenacrMsgMaybe),
// every later row is a gendb.msgfield row of that ctype, and every field lies
// inside the message (OpenacrFieldMaybe).  A reader loads a layout by the same
// rules, so a layout the office numbers is one every reader can load.
tempstr lib_x2prot::OpenacrLayoutMaybe(algo::strptr name, algo::strptr text, gendb::Msg &msg) {
    tempstr ret(lib_x2prot::OpenacrMsgMaybe(name, text, msg));
    bool first = true;
    ind_beg(algo::Line_curs, line, text) if (ch_N(ret) == 0 && ch_N(line) > 0) {
        gendb::Msgfield row;
        if (first) {
            // the gendb.msg row OpenacrMsgMaybe read
            first = false;
        } else if (!gendb::Msgfield_ReadStrptrMaybe(row, line)) {
            ret << "a row after the first is no gendb.msgfield row";
        } else if (gendb::msg_Get(row) != algo::strptr(msg.ctype)) {
            ret << "the row of " << row.msgfield << " lays out another ctype than " << msg.ctype;
        } else {
            ret << lib_x2prot::OpenacrFieldMaybe(msg, row);
        }
    }ind_end;
    return ret;
}

// Fill the layout members of FLD with the field ROW of an app's message whose type
// number on the cluster is MSGTYPE: its key <ctype>/<field>, MSGTYPE, and the
// field's fldtype, arg, offset, width and aux, as gendb.msgfield gives them.  The
// layout's own gendb.msg row holds the app's number, which no record on the
// cluster carries.  FLD's index and stream stay as they are.
void lib_x2prot::OpenacrFieldFill(const gendb::Msgfield &row, u32 msgtype, x2::Indexfld &fld) {
    fld.msgfield = row.msgfield;
    fld.msgtype = msgtype;
    fld.fldtype = row.fldtype;
    fld.arg = row.arg;
    fld.offset = row.offset;
    fld.width = row.width;
    fld.aux = row.aux;
}

// Return the key on /sys/schema of the record that names the layout the office
// gave the type number TYPE: appmsg/<type> in decimal.  A layout's own key is its
// id as a UUID, so the two never meet.
tempstr lib_x2prot::GetAppmsgKey(u32 type) {
    return tempstr() << "appmsg/" << type;
}

// Set TYPE to the type number that KEY, a key on /sys/schema, names as
// appmsg/<type>, and return whether it names one.
bool lib_x2prot::AppmsgKeyMaybe(algo::strptr key, u32 &type) {
    u64 id = 0;
    bool ret = algo::StartsWithQ(key, "appmsg/") && lib_x2prot::DecimalIdMaybe(algo::RestFrom(key, 7), id) && id <= u64(0xffffffff);
    if (ret) {
        type = u32(id);
    }
    return ret;
}

// Return the id a reader files the /sys/schema record of the type number TYPE
// under: the hash of the record's key under kind 0, which no stored schema has
// (SchemaRecordOkQ), so it is no layout's id.  The record names the layout the
// office gave TYPE (GetAppmsgKey).
x2::SchemaId lib_x2prot::GetAppmsgSchemaId(u32 type) {
    return lib_x2prot::GetSchemaId(x2::Schemakind(), "appmsg", lib_x2prot::GetAppmsgKey(type));
}

// Return whether every message of RECORDS, the bytes of a publish to /sys/schema,
// is a record the stream keeps.  One is a payload schema stored under its own id:
// an x2.KeyedMsg that is no tombstone, wrapping an x2.SchemaMsg, whose key is that
// schema's id as x2.SchemaId prints it.  Every reader checks a schema against its
// key, so a passing write changes nothing a reader holds, and a tombstone, which
// would delete a schema that records name, never reaches the stream.  So a
// principal granted w on /sys/schema may register a schema and change nothing a
// reader holds.  The other record, which only a gateway writes and OWN admits, is
// the type number the office gave a layout: an x2.SsimMsg insert of its
// x2db.appmsg row, keyed by GetAppmsgKey of the row's number.  The messages fill
// RECORDS to its end.  A publish with no message, such as a sync barrier, passes.
bool lib_x2prot::SchemaRecordOkQ(algo::memptr records, bool own) {
    bool ret = true;
    i64 n_byte = 0;
    ind_beg(ams::MsgHeader_curs, msg, records) {
        n_byte += i64(msg->length);
        x2::KeyedMsg *keyed = x2::KeyedMsg_Castdown(*msg);
        ams::MsgHeader *inner = keyed && !x2::del_Get(keyed->flags) ? x2::GetKeyedPayload(*keyed) : NULL;
        x2::SchemaMsg *schema = inner ? x2::SchemaMsg_Castdown(*inner) : NULL;
        // a schema is of a kind readers decode, so no stored schema takes the id a reader
        // files a type number's record under (GetAppmsgSchemaId)
        schema = schema && (schema->kind == x2_Schemakind_avsc || schema->kind == x2_Schemakind_protoset || schema->kind == x2_Schemakind_openacr) ? schema : NULL;
        x2::SsimMsg *ssim = own && inner ? x2::SsimMsg_Castdown(*inner) : NULL;
        x2db::Appmsg row;
        bool appmsg = ssim && ssim->verb == x2_SsimVerb_insert && x2db::Appmsg_ReadStrptrMaybe(row, data_Getary(*ssim));
        tempstr key;
        if (schema) {
            key << lib_x2prot::GetSchemaId(*schema);
        } else if (appmsg) {
            key << lib_x2prot::GetAppmsgKey(row.type);
        }
        ret = ret && (schema || appmsg) && strptr(key_Getary(*keyed)) == strptr(key);
    }ind_end;
    ret = ret && n_byte == i64(elems_N(records));
    return ret;
}
