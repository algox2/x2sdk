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
// Source: cpp/lib_avro/schema.cpp
//
// The parse of an Avro schema.  ParseType reads the JSON form of a type, and the kind of
// the type parses the rest (avkind_<avkind>_parse).  A named type is one row, also
// when the schema refers to it many times.  The parse refuses a schema deeper than
// kMaxSchemaDepth types.

#include "include/algo.h"
#include "include/lib_avro.h"
#include "include/lib_json.h"

#include <charconv>
#include <cmath>

// Deepest nesting of types a schema may declare.  Parsing the JSON form recurses once
// per level, and a person writes the schema.  A body has its own bound, kMaxWalkDepth.
static const int kMaxSchemaDepth = 64;

// -----------------------------------------------------------------------------

// Return the full name of NAME, a named type declared or used in namespace NS: a name
// with a dot is full already, and any other gets the prefix NS and a dot.
static tempstr GetFullname(algo::strptr name, algo::strptr ns) {
    tempstr ret;
    if (algo::FindChar(name, '.') == -1 && ch_N(ns) > 0) {
        ret << ns << ".";
    }
    ret << name;
    return ret;
}

// Return the row of kind KIND; serdedb.avkind names every value of lib_avro.Kind.
static lib_avro::FAvkind &KindRow(lib_avro_KindEnum kind) {
    lib_avro::Kind value;
    lib_avro::value_SetEnum(value, kind);
    return lib_avro::ind_avkind_FindX(lib_avro::value_ToCstr(value));
}

// Create a type of kind KIND in SCHEMA with full name FULLNAME (empty if anonymous), of
// the kind's size; a fixed reads its own.
static lib_avro::FType &NewType(lib_avro::FSchema &schema, lib_avro::FAvkind &kind, algo::strptr fullname) {
    lib_avro::FType &type = lib_avro::type_Alloc();
    type.p_schema = &schema;
    type.p_kind = &kind;
    type.fullname = fullname;
    type.size = kind.size;
    type.p_scalar = kind.p_scalar;
    type.p_json = kind.p_json;
    vrfy_(lib_avro::type_XrefMaybe(type));
    return type;
}

// Point TYPE at the logicalType ATTR declares (serdedb.avlogical), and copy the precision
// and scale a decimal carries.  The binary encoding does not depend on them: a reader that
// maps types (a Parquet writer) reads them, and a name Avro does not define leaves the
// type plain, as Avro says a reader does with a logical type it does not know.
// A logical type with a codec of its own (serdedb.avlogical avscalar, only decimal) takes
// it when its attributes are valid; Avro reads an invalid one as its plain kind.
static void ParseLogical(lib_avro::Attr &attr, lib_avro::FType &type) {
    // the empty row of serdedb.avlogical stands for none, which p_logical holds as NULL
    type.p_logical = ch_N(attr.logicalType) > 0 ? lib_avro::ind_avlogical_Find(attr.logicalType) : NULL;
    type.precision = attr.precision;
    type.scale = attr.scale;
    lib_avro::FAvscalar *own = type.p_logical ? type.p_logical->p_scalar : NULL;
    type.p_scalar = own && lib_avro::DecimalValidQ(type) ? own : type.p_scalar;
    type.p_json = type.p_scalar->p_json;
}

// Read the JSON object OBJ whose "type" attribute is the string KEYWORD, in SCHEMA under
// namespace NS, and return the type: amc's reader reads the scalar attributes
// (lib_avro.Attr), and the keyword's kind reads the rest (avkind_<avkind>_parse).  A named
// type is checked for a name and a second declaration first; a name on another type has
// no meaning in Avro, and the type takes none.  The namespace is read here,
// since a field cannot take the name of a C++ keyword.
static lib_avro::FType *ParseComplex(lib_avro::FSchema &schema, lib_json::FNode &obj, algo::strptr keyword, algo::strptr ns, int depth, algo::cstring &err) {
    lib_avro::Parsectx ctx;
    lib_avro::FAvkind *kind = lib_avro::ind_avkind_Find(keyword);
    bool attrok = lib_avro::Attr_ReadJsonMaybe(ctx.attr, obj);
    lib_json::FNode *nsattr = lib_json::FindMapValue(&obj, "namespace");
    algo::strptr declns = nsattr && nsattr->type == lib_json_FNode_type_string ? algo::strptr(nsattr->value) : ns;
    bool named = kind && kind->named;
    ctx.fullname = named && ch_N(ctx.attr.name) > 0 ? GetFullname(ctx.attr.name, declns) : tempstr();
    if (!kind) {
        algo::SetIfEmpty(err, tempstr() << "unknown type " << keyword);
    } else if (!attrok) {
        algo::SetIfEmpty(err, tempstr() << "a " << keyword << " declaration has a bad attribute: " << algo_lib::DetachBadTags());
    } else if (named && ch_N(ctx.fullname) == 0) {
        algo::SetIfEmpty(err, tempstr() << "a " << keyword << " has no name");
    } else if (named && lib_avro::ind_named_Find(schema, ctx.fullname)) {
        algo::SetIfEmpty(err, tempstr() << "type " << ctx.fullname << " is declared twice");
    } else {
        ctx.p_schema = &schema;
        ctx.p_obj = &obj;
        ctx.p_kind = kind;
        ctx.ns = ns;
        ctx.depth = depth;
        ctx.err = &err;
        lib_avro::parse_Call(*kind, ctx);
    }
    return ctx.p_ret;
}

// Read JSON NODE as a type of SCHEMA under namespace NS, DEPTH levels deep, and return
// it, or NULL with the reason in ERR.  A string is a bare kind (serdedb.avkind bare) or
// an earlier type's name, an array is a union, an object declares a type.
lib_avro::FType *lib_avro::ParseType(lib_avro::FSchema &schema, lib_json::FNode *node, algo::strptr ns, int depth, algo::cstring &err) {
    lib_avro::FType *ret = NULL;
    lib_avro::FAvkind *bare = node && node->type == lib_json_FNode_type_string ? lib_avro::ind_avkind_Find(node->value) : NULL;
    if (!node) {
        algo::SetIfEmpty(err, "a type is missing");
    } else if (depth > kMaxSchemaDepth) {
        algo::SetIfEmpty(err, tempstr() << "the schema nests deeper than " << kMaxSchemaDepth << " types");
    } else if (bare && bare->bare) {
        ret = &NewType(schema, *bare, algo::strptr());
    } else if (node->type == lib_json_FNode_type_string) {
        ret = lib_avro::ind_named_Find(schema, GetFullname(node->value, ns));
        if (!ret) {
            ret = lib_avro::ind_named_Find(schema, node->value);
        }
        if (!ret) {
            algo::SetIfEmpty(err, tempstr() << "type " << node->value << " is not declared before its use");
        }
    } else if (node->type == lib_json_FNode_type_array) {
        ret = &NewType(schema, KindRow(lib_avro_Kind_union), algo::strptr());
        ind_beg(lib_json::node_c_child_curs, elem, *node) {
            lib_avro::FType *branch = lib_avro::ParseType(schema, &elem, ns, depth + 1, err);
            if (branch) {
                c_branch_Insert(*ret, *branch);
            }
        }ind_end;
    } else if (node->type == lib_json_FNode_type_object) {
        lib_json::FNode *type = lib_json::FindMapValue(node, "type");
        if (type && type->type == lib_json_FNode_type_string) {
            ret = ParseComplex(schema, *node, type->value, ns, depth, err);
        } else {
            ret = lib_avro::ParseType(schema, type, ns, depth + 1, err);
        }
    } else {
        algo::SetIfEmpty(err, "a type is neither a name, a union nor a declaration");
    }
    return ret;
}

// Read the fields array FIELDS of RECORD in SCHEMA; each element becomes a field row,
// a child of the record, in declaration order.  A second field of one name is refused,
// as the Avro spec does, since a JSON object holds one member of a name.
static void ParseFields(lib_avro::FSchema &schema, lib_avro::FType &record, lib_json::FNode *fields, int depth, algo::cstring &err) {
    algo::strptr ns = algo::Pathcomp(record.fullname, ".RL");
    if (!fields || fields->type != lib_json_FNode_type_array) {
        algo::SetIfEmpty(err, tempstr() << "record " << record.fullname << " has no fields array");
    } else {
        ind_beg(lib_json::node_c_child_curs, elem, *fields) {
            lib_json::FNode *name = lib_json::FindMapValue(&elem, "name");
            if (!name || name->type != lib_json_FNode_type_string) {
                algo::SetIfEmpty(err, tempstr() << "a field of record " << record.fullname << " has no name");
            } else {
                lib_avro::FType *type = lib_avro::ParseType(schema, lib_json::FindMapValue(&elem, "type"), ns, depth + 1, err);
                lib_avro::FType &field = NewType(schema, KindRow(lib_avro_Kind_field), name->value);
                field.p_parent = &record;
                field.p_items = type;
                lib_avro::zd_child_Insert(record, field);
                if (!lib_avro::ind_child_InsertMaybe(record, field)) {
                    algo::SetIfEmpty(err, tempstr() << "record " << record.fullname << " has two fields named " << name->value);
                }
            }
        }ind_end;
    }
}

// Make the type of CTX's declaration, of the keyword's kind, with its full name.
static lib_avro::FType &NewDeclared(lib_avro::Parsectx &ctx) {
    ctx.p_ret = &NewType(*ctx.p_schema, *ctx.p_kind, ctx.fullname);
    return *ctx.p_ret;
}

// Read a primitive written as an object, which may carry a logicalType.
static void ParsePrimitive(lib_avro::Parsectx &ctx) {
    ParseLogical(ctx.attr, NewDeclared(ctx));
}

// Read an array or a map, whose item type is attribute ATTR.
static void ParseContainer(lib_avro::Parsectx &ctx, algo::strptr attr) {
    lib_avro::FType &type = NewType(*ctx.p_schema, *ctx.p_kind, algo::strptr());
    ctx.p_ret = &type;
    type.p_items = lib_avro::ParseType(*ctx.p_schema, lib_json::FindMapValue(ctx.p_obj, attr), ctx.ns, ctx.depth + 1, *ctx.err);
}

// Refuse a declaration of a kind no keyword makes.
static void ParseNone(lib_avro::Parsectx &ctx) {
    algo::SetIfEmpty(*ctx.err, tempstr() << "unknown type " << ctx.p_kind->avkind);
}

// A declaration of kind none: no keyword makes one.
void lib_avro::avkind_none_parse(lib_avro::Parsectx &ctx) {
    ParseNone(ctx);
}

// {"type":"null"}.
void lib_avro::avkind_null_parse(lib_avro::Parsectx &ctx) {
    ParsePrimitive(ctx);
}

// {"type":"boolean"}.
void lib_avro::avkind_boolean_parse(lib_avro::Parsectx &ctx) {
    ParsePrimitive(ctx);
}

// {"type":"int"}, which may carry a logicalType (date, time-millis).
void lib_avro::avkind_int__parse(lib_avro::Parsectx &ctx) {
    ParsePrimitive(ctx);
}

// {"type":"long"}, which may carry a logicalType (a time or a timestamp).
void lib_avro::avkind_long__parse(lib_avro::Parsectx &ctx) {
    ParsePrimitive(ctx);
}

// {"type":"float"}.
void lib_avro::avkind_float__parse(lib_avro::Parsectx &ctx) {
    ParsePrimitive(ctx);
}

// {"type":"double"}.
void lib_avro::avkind_double__parse(lib_avro::Parsectx &ctx) {
    ParsePrimitive(ctx);
}

// {"type":"bytes"}, which may carry a decimal.
void lib_avro::avkind_bytes_parse(lib_avro::Parsectx &ctx) {
    ParsePrimitive(ctx);
}

// {"type":"string"}, which may carry a uuid.
void lib_avro::avkind_string_parse(lib_avro::Parsectx &ctx) {
    ParsePrimitive(ctx);
}

// A record (keyword record or error): its fields, read after the record is registered,
// so a field may name the record.
void lib_avro::avkind_record_parse(lib_avro::Parsectx &ctx) {
    lib_avro::FType &record = NewDeclared(ctx);
    ParseFields(*ctx.p_schema, record, lib_json::FindMapValue(ctx.p_obj, "fields"), ctx.depth, *ctx.err);
}

// An enum: its symbols, in index order (c_symbol) and by name (ind_symbol).  Avro
// requires each symbol once, so a second symbol of a name is refused.
void lib_avro::avkind_enum__parse(lib_avro::Parsectx &ctx) {
    lib_avro::FType &type = NewDeclared(ctx);
    if (lib_avro::symbols_N(ctx.attr) == 0) {
        algo::SetIfEmpty(*ctx.err, tempstr() << "enum " << type.fullname << " has no symbols");
    }
    ind_beg(lib_avro::Attr_symbols_curs, name, ctx.attr) {
        lib_avro::FSymbol &symbol = lib_avro::symbol_Alloc();
        symbol.p_type = &type;
        symbol.name = name;
        symbol.idx = i32(c_symbol_N(type));
        (void)lib_avro::symbol_XrefMaybe(symbol);
        if (!lib_avro::ind_symbol_InsertMaybe(type, symbol)) {
            algo::SetIfEmpty(*ctx.err, tempstr() << "enum " << type.fullname << " has two symbols named " << name);
        }
    }ind_end;
}

// An array: its item type.
void lib_avro::avkind_array_parse(lib_avro::Parsectx &ctx) {
    ParseContainer(ctx, "items");
}

// A map: its value type.
void lib_avro::avkind_map_parse(lib_avro::Parsectx &ctx) {
    ParseContainer(ctx, "values");
}

// A union is a JSON array, never a declaration (lib_avro::ParseType).
void lib_avro::avkind_union__parse(lib_avro::Parsectx &ctx) {
    ParseNone(ctx);
}

// A fixed: its size, and a logicalType it may carry (decimal, duration).
void lib_avro::avkind_fixed_parse(lib_avro::Parsectx &ctx) {
    lib_avro::FType &type = NewDeclared(ctx);
    type.size = ctx.attr.size;
    if (type.size < 0) {
        algo::SetIfEmpty(*ctx.err, tempstr() << "fixed " << type.fullname << " has no size");
    }
    ParseLogical(ctx.attr, type);
}

// A field is an element of a record's fields array, never a declaration (ParseFields).
void lib_avro::avkind_field_parse(lib_avro::Parsectx &ctx) {
    ParseNone(ctx);
}

// Return whether a value of TYPE takes zero bytes: a null, a fixed of size 0, a field
// whose type takes none, or a record whose fields all take none.  Every other kind
// writes at least a varint.
static bool ZerosizeQ(lib_avro::FType &type) {
    bool ret = KindQ(type, lib_avro_Kind_null) || (KindQ(type, lib_avro_Kind_fixed) && type.size == 0);
    if (KindQ(type, lib_avro_Kind_field)) {
        ret = type.p_items && type.p_items->zerosize;
    } else if (KindQ(type, lib_avro_Kind_record)) {
        ret = true;
        ind_beg(lib_avro::type_zd_child_curs, field, type) {
            ret = ret && field.zerosize;
        }ind_end;
    }
    return ret;
}

// Mark every type of SCHEMA that encodes in zero bytes.  A record names its fields'
// types, which may be declared later or be the record itself, so passes run until one
// marks nothing.  A record reaching itself through no union stays unmarked: it holds
// no finite value, and a walk refuses each body of it at kMaxWalkDepth.
void lib_avro::SetZerosize(lib_avro::FSchema &schema) {
    bool changed = true;
    while (changed) {
        changed = false;
        ind_beg(lib_avro::schema_zd_type_curs, type, schema) {
            if (!type.zerosize && ZerosizeQ(type)) {
                type.zerosize = true;
                changed = true;
            }
        }ind_end;
    }
}
