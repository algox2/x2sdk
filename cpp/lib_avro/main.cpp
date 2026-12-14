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
// Target: lib_avro (lib) -- Reads an Avro schema. Reads, writes and prints the binary body of a record
// Exceptions: yes
// Source: cpp/lib_avro/main.cpp
//
// SchemaLoad reads the JSON text of an Avro schema and makes rows:
// - one FSchema for the schema;
// - one FType for each type that the schema declares or uses;
// - one FType of kind field for each field of a record.  It is a child of its record,
//   in the order of the declaration.
// A named type is one row, also when the schema refers to it many times.  Thus a
// recursive schema is a cycle of pointers.
//
// The type system is data.  Each table has hooks, named <table>_<row>_<hook>:
// - serdedb.avkind gives the kinds, each with its keyword in the JSON form.
// - serdedb.avlogical gives the logical types.
// - serdedb.avwire gives the forms of a value in the body.
// - serdedb.avscalar gives the codecs that read a value whole.
// - serdedb.avjson gives the JSON forms.
// The code calls the hooks through p_kind and p_scalar of a type.  It has no switch on
// the kind.
//
// A walk (lib_avro.Walk) reads a body.
// - WalkValue calls the hook of the form of the type (avwire_<avwire>_walk).
// - That hook reads a scalar through the codec of the type (avscalar_<avscalar>_read),
//   or it walks the parts of a record, array, map or union.
// - The walk sends each event (serdedb.walkevent) to its consumer, h_event.
// - PrintJson is one consumer (walkevent_<walkevent>_print).  The shredder of
//   lib_parquet is a second consumer.  A walk with no consumer skips the value.
// - lib_parquet also sends events itself (SendEvent): it assembles a Parquet row
//   into the events of its Avro body, which PrintJson prints.
// - A recursive schema can nest a body to any depth.  Thus a walk refuses a body
//   deeper than kMaxWalkDepth values.
//
// EncodeJson walks a type and its JSON at the same time (avwire_<avwire>_encode,
// avscalar_<avscalar>_encode).
//
// An Avro body has no tags and no lengths.  To read one field, the code must step over
// each value before it.  LookupField does this along a path with dots.
//
// The source files:
// - main.cpp: the functions a caller uses: SchemaLoad, KindQ, DecimalValidQ,
//   WalkBody, LookupField, PrintJson, GetCanonText and EncodeJson.
// - schema.cpp: the parse of the schema JSON (avkind_<avkind>_parse).
// - walk.cpp: the walk of a body (avscalar_<avscalar>_read, avwire_<avwire>_walk), and
//   the search for a field.
// - print.cpp: the JSON printer (walkevent_<walkevent>_print, lib_json jsonform_<jsonform>_print).
// - encode.cpp: the encoder from JSON to a body (avjson_<avjson>_fits,
//   avscalar_<avscalar>_encode, avwire_<avwire>_encode).

#include "include/algo.h"
#include "include/lib_avro.h"
#include "include/lib_json.h"

#include <cmath>

// Parse JSON, an Avro schema, into the schema named NAME and return it.  A schema
// already loaded under NAME is returned as is, since a name identifies one text.  A
// non-schema text returns NULL, loads nothing and leaves the reason in ERR.
lib_avro::FSchema *lib_avro::SchemaLoad(algo::strptr name, algo::strptr json, algo::cstring &err) {
    lib_avro::FSchema *ret = lib_avro::ind_schema_Find(name);
    if (!ret) {
        lib_json::FParser parser;
        bool parsed = lib_json::JsonParse(parser, json) && lib_json::JsonParse(parser, algo::strptr());
        lib_avro::FSchema &schema = lib_avro::schema_Alloc();
        schema.schema = name;
        vrfy_(lib_avro::schema_XrefMaybe(schema));
        if (!parsed) {
            algo::SetIfEmpty(err, tempstr() << "not JSON: " << parser.err_info);
        } else {
            lib_json::JsonSerialize(parser.root_node, schema.text, 0);
            schema.p_root = lib_avro::ParseType(schema, parser.root_node, algo::strptr(), 0, err);
            lib_avro::SetZerosize(schema);
        }
        if (ch_N(err) == 0 && schema.p_root) {
            ret = &schema;
        } else {
            lib_avro::schema_Delete(schema);
        }
    }
    return ret;
}

// Return whether TYPE is of kind KIND.
bool lib_avro::KindQ(lib_avro::FType &type, lib_avro_KindEnum kind) {
    return type.p_kind->id == u8(kind);
}

// Return whether the decimal attributes of TYPE are valid, as the Avro specification
// states them: a bytes or a fixed, a precision of 1 or more, a scale from 0 to the
// precision, and a fixed size that holds the precision's digits.  A precision is at most
// algo::MAX_SCALED_DIGIT (38), the widest decimal Parquet, Iceberg and Spark take, so the
// scale bounds the text a value prints.
bool lib_avro::DecimalValidQ(lib_avro::FType &type) {
    bool fixed = KindQ(type, lib_avro_Kind_fixed);
    bool ret = (fixed || KindQ(type, lib_avro_Kind_bytes)) && type.precision >= 1 && type.precision <= algo::MAX_SCALED_DIGIT
        && type.scale >= 0 && type.scale <= type.precision;
    if (ret && fixed) {
        // a signed integer of 8n bytes holds floor((8n-1) * log10(2)) whole digits
        ret = type.precision <= i64(std::floor((8.0 * double(type.size) - 1) * std::log10(2.0)));
    }
    return ret;
}

// Return whether VALUE, a value of leaf TYPE, is one TYPE allows: an int (a date, a
// time-millis) within 32 bits, a fixed of TYPE's size, an enum's symbol.  A walk of a body
// reads only such values; a caller that sends its own events (SendEvent) checks with it.
bool lib_avro::ValueFitsQ(lib_avro::FType &type, lib_avro::Value &value) {
    bool ret = true;
    if (KindQ(type, lib_avro_Kind_int)) {
        ret = value.i >= INT32_MIN && value.i <= INT32_MAX;
    } else if (KindQ(type, lib_avro_Kind_fixed) && !(type.p_scalar && algo::strptr(type.p_scalar->avscalar) == serdedb_Avscalar_avscalar_decimal)) {
        ret = value.str.n_elems == type.size;
    } else if (KindQ(type, lib_avro_Kind_enum)) {
        ret = lib_avro::ind_symbol_Find(type, value.str) != NULL;
    }
    return ret;
}

// Walk BODY, a value of SCHEMA's root type, sending each event to W's consumer.  Return
// whether the body held the value; W's buf is the body past it.
bool lib_avro::WalkBody(lib_avro::Walk &w, lib_avro::FSchema &schema, algo::memptr body) {
    w.buf = body;
    w.ok = schema.p_root != NULL;
    if (w.ok) {
        lib_avro::WalkValue(w, *schema.p_root);
    }
    return w.ok;
}

// Look up PATH, field names and item keys joined by dots, in BODY, the Avro binary of
// a value of SCHEMA's root type, and return what the walk found.  On found, VALUE holds
// the value the path ends at: a null, a scalar, or only the kind of a compound.  A
// union is read through to the branch the body took, so a path into another branch is
// missing.  An empty PATH names the whole body.  The walk returns unparsed when the
// body ends early or breaks the schema: a branch index out of range, an int outside
// 32 bits, an enum index past the symbols.  It skips each value in front of the path
// with a walk that has no consumer; its cost is linear in the body, whatever item count
// a block claims.
lib_avro::Find lib_avro::LookupField(lib_avro::FSchema &schema, algo::memptr body, algo::strptr path, lib_avro::Value &value) {
    lib_avro::Walk w;
    w.buf = body;
    w.ok = schema.p_root != NULL;
    lib_avro::FType *type = schema.p_root;
    algo::StringIter iter(path);
    bool missing = false;
    bool done = false;
    while (w.ok && !missing && !done) {
        type = KindQ(*type, lib_avro_Kind_union) ? lib_avro::TakeBranch(w, *type) : type;
        algo::strptr comp = w.ok && !iter.EofQ() ? algo::GetTokenChar(iter, '.') : algo::strptr();
        done = !w.ok || comp.n_elems == 0;
        lib_avro::FType *field = !done && KindQ(*type, lib_avro_Kind_record) ? lib_avro::SeekField(w, *type, comp) : NULL;
        bool items = !done && (KindQ(*type, lib_avro_Kind_array) || KindQ(*type, lib_avro_Kind_map));
        if (done) {
            // the path ends at TYPE
        } else if (field) {
            type = field->p_items;
        } else if (items && lib_avro::SeekItem(w, *type, comp)) {
            type = type->p_items;
        } else {
            missing = w.ok;
        }
    }
    if (w.ok && !missing && type) {
        lib_avro::WalkShape(w, *type);
        // a compound's walk ends with its end event, and its value holds only its kind
        value = w.event == lib_avro_Walk_event_value ? w.value : lib_avro::Value();
        value.kind.value = type->p_kind->id;
    }
    lib_avro::Find ret;
    if (!w.ok) {
        ret = lib_avro_Find_unparsed;
    } else if (missing) {
        ret = lib_avro_Find_missing;
    } else {
        ret = lib_avro_Find_found;
    }
    return ret;
}

// Print BODY, an Avro binary value of SCHEMA's root type, as JSON onto the end of OUT,
// and return whether the body holds exactly one such value and the printer kept its JSON
// within MAX_BYTES; on failure ERR holds the reason and OUT is unchanged.  The printer
// stops before a value whose most bytes would pass MAX_BYTES, so a JSON that fits can
// fail.  The JSON is the form
// EncodeJson reads: a record is an object of its fields, a union is its branch's value,
// an enum its symbol, bytes and fixed strings of one character per byte, a decimal a
// number with scale digits after the point, and another logical type its underlying
// value (lib_avro.logical).  A block of items that take no bytes counts any number of
// them, and each item prints at least one byte, so MAX_BYTES also bounds the time.
bool lib_avro::PrintJson(lib_avro::FSchema &schema, algo::memptr body, i64 max_bytes, algo::cstring &out, algo::cstring &err) {
    i64 start = ch_N(out);
    lib_avro::Walk w;
    w.err = &err;
    lib_avro::PrintStart(w, out, max_bytes);
    i64 nerr = ch_N(err);
    lib_avro::WalkBody(w, schema, body);
    if (!w.ok && ch_N(err) == nerr) {
        err << "the body holds no value of the schema";
    } else if (w.stop) {
        err << "the JSON may pass " << max_bytes << " bytes";
    } else if (w.ok && elems_N(w.buf) > 0) {
        err << "the body holds extra bytes past its value: " << elems_N(w.buf);
    }
    bool ret = w.ok && !w.stop && elems_N(w.buf) == 0;
    while (!ret && i64(ch_N(out)) > start) {
        ch_RemoveLast(out);
    }
    return ret;
}

// Write to OUT the text a schema is stored and hashed as: JSON with no whitespace
// between tokens, members in written order, so a pretty and a one-line schema share
// one text and one id.  Return whether JSON parses.
bool lib_avro::GetCanonText(algo::strptr json, algo::cstring &out) {
    lib_json::FParser parser;
    bool ret = lib_json::JsonParse(parser, json) && lib_json::JsonParse(parser, algo::strptr());
    ch_RemoveAll(out);
    if (ret) {
        lib_json::JsonSerialize(parser.root_node, out, 0);
    }
    return ret;
}

// Encode JSON NODE as a value of SCHEMA's root type, in Avro binary, onto the end of
// OUT, and return whether it encodes; on failure ERR holds the reason and OUT is
// unchanged.  The JSON is read as a person writes it: a record is an object of its
// fields, a union takes the first branch the JSON type fits, an enum is its symbol,
// bytes and fixed are strings, a decimal is a number, and an omitted record field is a
// null.  JSON nested past kMaxWalkDepth values is refused.
bool lib_avro::EncodeJson(lib_avro::FSchema &schema, lib_json::FNode *node, algo::ByteAry &out, algo::cstring &err) {
    i64 start = out.ary_n;
    lib_avro::Walk w;
    w.p_node = node;
    w.out = &out;
    w.err = &err;
    if (schema.p_root) {
        lib_avro::EncodeValue(w, *schema.p_root);
    } else {
        lib_avro::EncRefuse(w, "the schema has no root type");
    }
    while (!w.ok && i64(out.ary_n) > start) {
        ary_RemoveLast(out);
    }
    return w.ok;
}
