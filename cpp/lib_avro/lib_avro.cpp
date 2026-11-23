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
// Target: lib_avro (lib) -- Avro: parse a JSON schema into types and fields; read a field from, and encode JSON into, a binary body
// Exceptions: yes
// Source: cpp/lib_avro/lib_avro.cpp
//
// An Avro schema arrives as JSON text and becomes rows: one FSchema, one FType per type
// it declares or uses, and one FType of kind field per record field, a child of its
// record in declaration order.  A named type is one row however often it is referred
// to, so a recursive schema is a cycle of pointers.
// An Avro binary body has no tags or lengths, so reading one field means walking every
// value before it.  LookupField walks the body along a dotted path, skipping what it
// passes, and returns the value the path ends at.  The skip keeps its stack on FDb
// (frame), so nesting depth costs no C++ stack.

#include "include/algo.h"
#include "include/lib_avro.h"
#include "include/lib_json.h"

// Deepest nesting of types a schema may declare.  Parsing the JSON form recurses once
// per level, and a person writes the schema.  A body is walked iteratively and has no
// bound.
static const int kMaxSchemaDepth = 64;

// -----------------------------------------------------------------------------
// Parsing the schema
// -----------------------------------------------------------------------------

// Return the full name of named type NAME declared in enclosing namespace NS.  A name
// with a dot is already full; any other lives in NS.
static tempstr GetFullname(algo::strptr name, algo::strptr ns) {
    tempstr ret;
    if (algo::FindChar(name, '.') == -1 && ch_N(ns) > 0) {
        ret << ns << "." << name;
    } else {
        ret << name;
    }
    return ret;
}

// Return the namespace that the named type FULLNAME declares for its nested types:
// everything before the last dot.
static algo::strptr GetNamespace(algo::strptr fullname) {
    return algo::FirstN(fullname, algo::ch_FindLast(fullname, '.').beg);
}

// Return the value node of attribute ATTR of JSON object OBJ, or NULL.
static lib_json::FNode *GetAttr(lib_json::FNode &obj, algo::strptr attr) {
    return lib_json::ind_objfld_Find(lib_json::FldKey(&obj, attr));
}

// Return the kind of primitive type NAME, or none.
static lib_avro::Kind GetPrimitiveKind(algo::strptr name) {
    lib_avro::Kind ret;
    if (name == "null") {
        ret = lib_avro_Kind_null;
    } else if (name == "boolean") {
        ret = lib_avro_Kind_boolean;
    } else if (name == "int") {
        ret = lib_avro_Kind_int;
    } else if (name == "long") {
        ret = lib_avro_Kind_long;
    } else if (name == "float") {
        ret = lib_avro_Kind_float;
    } else if (name == "double") {
        ret = lib_avro_Kind_double;
    } else if (name == "bytes") {
        ret = lib_avro_Kind_bytes;
    } else if (name == "string") {
        ret = lib_avro_Kind_string;
    }
    return ret;
}

// Create a type of kind KIND in SCHEMA with full name FULLNAME (empty if anonymous).
static lib_avro::FType &NewType(lib_avro::FSchema &schema, lib_avro::Kind kind, algo::strptr fullname) {
    lib_avro::FType &type = lib_avro::type_Alloc();
    type.p_schema = &schema;
    type.kind = kind;
    type.fullname = fullname;
    vrfy_(lib_avro::type_XrefMaybe(type));
    return type;
}

// Return the named type of SCHEMA with full name FULLNAME, or NULL.  The walk covers
// one schema's types while it is parsed; a field carries its name in the same column
// and is skipped.
static lib_avro::FType *FindNamedType(lib_avro::FSchema &schema, algo::strptr fullname) {
    lib_avro::FType *ret = NULL;
    ind_beg(lib_avro::schema_zd_type_curs, type, schema) {
        if (!ret && type.kind != lib_avro_Kind_field && ch_N(type.fullname) > 0 && type.fullname == fullname) {
            ret = &type;
        }
    }ind_end;
    return ret;
}

// Append to ERR the reason the schema could not be read, unless one is already there:
// the first error explains the rest.
static void SchemaError(algo::cstring &err, algo::strptr text) {
    if (ch_N(err) == 0) {
        err << text;
    }
}

// ParseType, ParseFields and ParseComplex read each other's contents, so one of the
// three is declared ahead of its definition.
static lib_avro::FType *ParseType(lib_avro::FSchema &schema, lib_json::FNode *node, algo::strptr ns, int depth, algo::cstring &err); // ignore:static_fwd_decl

// Read the fields array FIELDS of RECORD in SCHEMA; each element becomes a field row,
// a child of the record, in declaration order.
static void ParseFields(lib_avro::FSchema &schema, lib_avro::FType &record, lib_json::FNode *fields, int depth, algo::cstring &err) {
    algo::strptr ns = GetNamespace(record.fullname);
    if (!fields || fields->type != lib_json_FNode_type_array) {
        SchemaError(err, tempstr() << "record " << record.fullname << " has no fields array");
    } else {
        ind_beg(lib_json::node_c_child_curs, elem, *fields) {
            lib_json::FNode *name = elem.type == lib_json_FNode_type_object ? GetAttr(elem, "name") : NULL;
            if (!name || name->type != lib_json_FNode_type_string) {
                SchemaError(err, tempstr() << "a field of record " << record.fullname << " has no name");
            } else {
                lib_avro::FType *type = ParseType(schema, GetAttr(elem, "type"), ns, depth + 1, err);
                lib_avro::FType &field = NewType(schema, lib_avro::Kind(lib_avro_Kind_field), name->value);
                field.p_parent = &record;
                field.p_items = type;
                lib_avro::zd_child_Insert(record, field);
            }
        }ind_end;
    }
}

// Read the JSON object OBJ whose "type" attribute is the string TYPENAME, in SCHEMA
// under namespace NS, and return the type.  Records, enums and fixed types are named
// and registered before their contents are read, so a record may name itself in its
// fields.
static lib_avro::FType *ParseComplex(lib_avro::FSchema &schema, lib_json::FNode &obj, algo::strptr typename_, algo::strptr ns, int depth, algo::cstring &err) {
    lib_avro::FType *ret = NULL;
    lib_json::FNode *name = GetAttr(obj, "name");
    lib_json::FNode *nsattr = GetAttr(obj, "namespace");
    algo::strptr declns = nsattr && nsattr->type == lib_json_FNode_type_string ? algo::strptr(nsattr->value) : ns;
    tempstr fullname = name && name->type == lib_json_FNode_type_string ? GetFullname(name->value, declns) : tempstr();
    bool named = typename_ == "record" || typename_ == "error" || typename_ == "enum" || typename_ == "fixed";
    if (named && ch_N(fullname) == 0) {
        SchemaError(err, tempstr() << "a " << typename_ << " has no name");
    } else if (named && FindNamedType(schema, fullname)) {
        SchemaError(err, tempstr() << "type " << fullname << " is declared twice");
    } else if (typename_ == "record" || typename_ == "error") {
        ret = &NewType(schema, lib_avro_Kind_record, fullname);
        ParseFields(schema, *ret, GetAttr(obj, "fields"), depth, err);
    } else if (typename_ == "enum") {
        ret = &NewType(schema, lib_avro_Kind_enum, fullname);
        lib_json::FNode *symbols = GetAttr(obj, "symbols");
        if (!symbols || symbols->type != lib_json_FNode_type_array) {
            SchemaError(err, tempstr() << "enum " << fullname << " has no symbols array");
        } else {
            ind_beg(lib_json::node_c_child_curs, symbol, *symbols) {
                symbol_Alloc(*ret) = symbol.value;
            }ind_end;
        }
    } else if (typename_ == "fixed") {
        ret = &NewType(schema, lib_avro_Kind_fixed, fullname);
        lib_json::FNode *size = GetAttr(obj, "size");
        bool ok = size && size->type == lib_json_FNode_type_number && i64_ReadStrptrMaybe(ret->size, size->value) && ret->size >= 0;
        if (!ok) {
            SchemaError(err, tempstr() << "fixed " << fullname << " has no size");
        }
    } else if (typename_ == "array" || typename_ == "map") {
        lib_avro::Kind kind(typename_ == "array" ? lib_avro_Kind_array : lib_avro_Kind_map);
        ret = &NewType(schema, kind, algo::strptr());
        ret->p_items = ParseType(schema, GetAttr(obj, typename_ == "array" ? "items" : "values"), ns, depth + 1, err);
    } else {
        // a primitive written as an object, which may carry a logicalType the binary encoding
        // does not depend on
        lib_avro::Kind kind = GetPrimitiveKind(typename_);
        if (kind == lib_avro_Kind_none) {
            SchemaError(err, tempstr() << "unknown type " << typename_);
        } else {
            ret = &NewType(schema, kind, algo::strptr());
        }
    }
    return ret;
}

// Read JSON NODE as a type of SCHEMA under namespace NS, DEPTH levels deep, and return
// it, or NULL with the reason in ERR.  A string is a primitive or an earlier type's
// name, an array is a union, an object declares a type.
static lib_avro::FType *ParseType(lib_avro::FSchema &schema, lib_json::FNode *node, algo::strptr ns, int depth, algo::cstring &err) {
    lib_avro::FType *ret = NULL;
    if (!node) {
        SchemaError(err, "a type is missing");
    } else if (depth > kMaxSchemaDepth) {
        SchemaError(err, tempstr() << "the schema nests deeper than " << kMaxSchemaDepth << " types");
    } else if (node->type == lib_json_FNode_type_string) {
        lib_avro::Kind kind = GetPrimitiveKind(node->value);
        if (kind != lib_avro_Kind_none) {
            ret = &NewType(schema, kind, algo::strptr());
        } else {
            ret = FindNamedType(schema, GetFullname(node->value, ns));
            if (!ret) {
                ret = FindNamedType(schema, node->value);
            }
            if (!ret) {
                SchemaError(err, tempstr() << "type " << node->value << " is not declared before its use");
            }
        }
    } else if (node->type == lib_json_FNode_type_array) {
        ret = &NewType(schema, lib_avro_Kind_union, algo::strptr());
        ind_beg(lib_json::node_c_child_curs, elem, *node) {
            lib_avro::FType *branch = ParseType(schema, &elem, ns, depth + 1, err);
            if (branch) {
                c_branch_Insert(*ret, *branch);
            }
        }ind_end;
    } else if (node->type == lib_json_FNode_type_object) {
        lib_json::FNode *type = GetAttr(*node, "type");
        if (type && type->type == lib_json_FNode_type_string) {
            ret = ParseComplex(schema, *node, type->value, ns, depth, err);
        } else {
            ret = ParseType(schema, type, ns, depth + 1, err);
        }
    } else {
        SchemaError(err, "a type is neither a name, a union nor a declaration");
    }
    return ret;
}

// Return whether a value of TYPE takes zero bytes: a null, a fixed of size 0, a field
// whose type takes none, or a record whose fields all take none.  Every other kind
// writes at least a varint.
static bool ZerosizeQ(lib_avro::FType &type) {
    bool ret = type.kind == lib_avro_Kind_null || (type.kind == lib_avro_Kind_fixed && type.size == 0);
    if (type.kind == lib_avro_Kind_field) {
        ret = type.p_items && type.p_items->zerosize;
    } else if (type.kind == lib_avro_Kind_record) {
        ret = true;
        ind_beg(lib_avro::type_zd_child_curs, field, type) {
            ret = ret && field.zerosize;
        }ind_end;
    }
    return ret;
}

// Mark every type of SCHEMA that encodes in zero bytes.  A record names its fields'
// types, which may be declared later or be the record itself, so passes run until one
// marks nothing.  A record reaching itself through no union stays unmarked, since no
// finite body holds one.
static void SetZerosize(lib_avro::FSchema &schema) {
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

// Return whether TYPE has a value of finite size, given the marks of the types it names: a
// record when every field has one, a field when its type has one, a union when a branch has
// one.  Every other kind has one, an array or a map in its empty value.
static bool FiniteQ(lib_avro::FType &type) {
    bool ret = true;
    if (type.kind == lib_avro_Kind_field) {
        ret = type.p_items && type.p_items->finite;
    } else if (type.kind == lib_avro_Kind_record) {
        ind_beg(lib_avro::type_zd_child_curs, field, type) {
            ret = ret && field.finite;
        }ind_end;
    } else if (type.kind == lib_avro_Kind_union) {
        ret = false;
        ind_beg(lib_avro::type_c_branch_curs, branch, type) {
            ret = ret || branch.finite;
        }ind_end;
    }
    return ret;
}

// Mark every type of SCHEMA that has a finite value, and leave in ERR the first record that
// has none: a record that reaches itself through fields alone, which the Avro specification
// forbids.  No body holds such a record, and a reader that skips one would push the record
// again for each field it ends, consuming no byte.
static void CheckFinite(lib_avro::FSchema &schema, algo::cstring &err) {
    bool changed = true;
    while (changed) {
        changed = false;
        ind_beg(lib_avro::schema_zd_type_curs, type, schema) {
            if (!type.finite && FiniteQ(type)) {
                type.finite = true;
                changed = true;
            }
        }ind_end;
    }
    ind_beg(lib_avro::schema_zd_type_curs, type, schema) {
        if (!type.finite && type.kind == lib_avro_Kind_record && ch_N(err) == 0) {
            SchemaError(err, tempstr() << "record " << type.fullname << " holds itself with no union to end it");
        }
    }ind_end;
}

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
            SchemaError(err, tempstr() << "not JSON: " << parser.err_info);
        } else {
            schema.p_root = ParseType(schema, parser.root_node, algo::strptr(), 0, err);
            SetZerosize(schema);
            CheckFinite(schema, err);
        }
        if (ch_N(err) == 0 && schema.p_root) {
            ret = &schema;
        } else {
            lib_avro::schema_Delete(schema);
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------
// Reading the body
// -----------------------------------------------------------------------------

// Take N bytes off the front of BUF into OUT and return whether BUF held them.  A
// negative or oversized count fails.
static bool TakeBytes(algo::memptr &buf, i64 n, algo::memptr &out) {
    bool ret = n >= 0 && i64(buf.n_elems) >= n;
    if (ret) {
        out = algo::memptr(buf.elems, n);
        buf = algo::RestFrom(buf, n);
    }
    return ret;
}

// Read one zigzag varint off the front of BUF into OUT; return whether BUF held one.
static bool TakeLong(algo::memptr &buf, i64 &out) {
    return algo::DecodeVLCLEI64Z(buf, out);
}

// Read a length-prefixed byte string off BUF into OUT; return whether BUF held one.
static bool TakeString(algo::memptr &buf, algo::memptr &out) {
    i64 n = 0;
    bool ret = TakeLong(buf, n);
    ret = ret && TakeBytes(buf, n, out);
    return ret;
}

// Return whether the items of CONTAINER, an array or map, take zero bytes, so a block
// is passed over without a step per item.  A map item holds a key, which takes bytes.
static bool ZeroItemQ(lib_avro::FType &container) {
    return container.kind == lib_avro_Kind_array && container.p_items && container.p_items->zerosize;
}

// Read the head of a block of CONTAINER off BUF into COUNT and return whether BUF held
// one the body can hold.  A negative count is followed by the block's byte size, which
// is read and skipped, and COUNT is then the item count.  An item of at least one byte
// bounds the count by the bytes left.
static bool TakeBlockCount(algo::memptr &buf, lib_avro::FType &container, i64 &count) {
    bool ret = TakeLong(buf, count);
    if (ret && count < 0) {
        i64 size = 0;
        ret = TakeLong(buf, size) && count != INT64_MIN;
        count = -count;
    }
    ret = ret && (ZeroItemQ(container) || count <= i64(buf.n_elems));
    return ret;
}

// Read a union's branch index off BUF and return the branch of UNION_ it names, or NULL
// when there is no index or it names no branch.
static lib_avro::FType *TakeBranch(algo::memptr &buf, lib_avro::FType &union_) {
    i64 idx = -1;
    bool ok = TakeLong(buf, idx);
    return ok && idx >= 0 && idx < c_branch_N(union_) ? c_branch_Find(union_, u64(idx)) : NULL;
}

// Push onto the skip stack a frame for one value of TYPE.
static void PushFrame(lib_avro::FType *type) {
    lib_avro::Frame &frame = lib_avro::frame_Alloc();
    frame.p_type = type;
    frame.p_field = type && type->kind == lib_avro_Kind_record ? lib_avro::zd_child_First(*type) : NULL;
    frame.next = 0;
    frame.key = false;
}

// Pass over one value of TYPE at the front of BUF and return whether the body held a
// whole one.  Compound values push a frame per level on FDb.frame and loop, so nesting
// costs heap, never stack.
static bool SkipValue(lib_avro::FType &type, algo::memptr &buf) {
    bool ok = true;
    algo::memptr bytes;
    i64 n = 0;
    lib_avro::frame_RemoveAll();
    PushFrame(&type);
    while (ok && lib_avro::frame_N() > 0) {
        i64 top = lib_avro::frame_N() - 1;
        lib_avro::FType *cur = lib_avro::frame_qFind(top).p_type;
        switch (cur ? cur->kind.value : u8(lib_avro_Kind_none)) {
        case lib_avro_Kind_null:
            lib_avro::frame_RemoveLast();
            break;
        case lib_avro_Kind_boolean:
            ok = TakeBytes(buf, 1, bytes);
            lib_avro::frame_RemoveLast();
            break;
        case lib_avro_Kind_int:
        case lib_avro_Kind_long:
        case lib_avro_Kind_enum:
            ok = TakeLong(buf, n);
            lib_avro::frame_RemoveLast();
            break;
        case lib_avro_Kind_float:
            ok = TakeBytes(buf, 4, bytes);
            lib_avro::frame_RemoveLast();
            break;
        case lib_avro_Kind_double:
            ok = TakeBytes(buf, 8, bytes);
            lib_avro::frame_RemoveLast();
            break;
        case lib_avro_Kind_bytes:
        case lib_avro_Kind_string:
            ok = TakeString(buf, bytes);
            lib_avro::frame_RemoveLast();
            break;
        case lib_avro_Kind_fixed:
            ok = TakeBytes(buf, cur->size, bytes);
            lib_avro::frame_RemoveLast();
            break;
        case lib_avro_Kind_union: {
            lib_avro::FType *branch = TakeBranch(buf, *cur);
            ok = branch != NULL;
            lib_avro::frame_RemoveLast();
            if (ok) {
                PushFrame(branch);
            }
        } break;
        case lib_avro_Kind_record: {
            lib_avro::FType *field = lib_avro::frame_qFind(top).p_field;
            if (field) {
                // a record's last field takes the record's frame, so a list linked through its last
                // field skips at constant depth
                lib_avro::frame_qFind(top).p_field = lib_avro::type_zd_child_Next(*field);
                if (!lib_avro::frame_qFind(top).p_field) {
                    lib_avro::frame_RemoveLast();
                }
                PushFrame(field->p_items);
            } else {
                lib_avro::frame_RemoveLast();
            }
        } break;
        case lib_avro_Kind_array:
        case lib_avro_Kind_map: {
            lib_avro::Frame &frame = lib_avro::frame_qFind(top);
            if (frame.next == 0) {
                ok = TakeBlockCount(buf, *cur, frame.next);
                if (ok && frame.next == 0) {
                    lib_avro::frame_RemoveLast();
                } else if (ZeroItemQ(*cur)) {
                    // the block's items take no bytes, so the next block's head follows this one
                    frame.next = 0;
                }
            } else {
                frame.next--;
                if (cur->kind == lib_avro_Kind_map) {
                    ok = TakeString(buf, bytes);
                }
                PushFrame(cur->p_items);
            }
        } break;
        default:
            ok = false;
            break;
        }
    }
    return ok;
}

// Read the value of TYPE at the front of BUF into VALUE, after any union in front, and
// return whether the body held one.  A compound value sets only VALUE's kind and leaves
// BUF where the value begins.
static bool ReadValue(lib_avro::FType *type, algo::memptr &buf, lib_avro::Value &value) {
    bool ok = type != NULL;
    while (ok && type->kind == lib_avro_Kind_union) {
        type = TakeBranch(buf, *type);
        ok = type != NULL;
    }
    algo::memptr bytes;
    if (ok) {
        value.kind = type->kind;
        switch (type->kind.value) {
        case lib_avro_Kind_boolean:
            ok = TakeBytes(buf, 1, bytes);
            value.i = ok ? (bytes.elems[0] != 0) : 0;
            break;
        case lib_avro_Kind_int:
        case lib_avro_Kind_long:
            ok = TakeLong(buf, value.i);
            ok = ok && (type->kind == lib_avro_Kind_long || (value.i >= INT32_MIN && value.i <= INT32_MAX));
            break;
        case lib_avro_Kind_float: {
            float f = 0;
            ok = TakeBytes(buf, 4, bytes);
            if (ok) {
                memcpy(&f, bytes.elems, 4);
            }
            value.d = f;
        } break;
        case lib_avro_Kind_double:
            ok = TakeBytes(buf, 8, bytes);
            if (ok) {
                memcpy(&value.d, bytes.elems, 8);
            }
            break;
        case lib_avro_Kind_bytes:
        case lib_avro_Kind_string:
            ok = TakeString(buf, bytes);
            value.str = algo::strptr((char*)bytes.elems, bytes.n_elems);
            break;
        case lib_avro_Kind_fixed:
            ok = TakeBytes(buf, type->size, bytes);
            value.str = algo::strptr((char*)bytes.elems, bytes.n_elems);
            break;
        case lib_avro_Kind_enum:
            ok = TakeLong(buf, value.i);
            ok = ok && value.i >= 0 && value.i < symbol_N(*type);
            value.str = ok ? algo::strptr(symbol_qFind(*type, value.i)) : algo::strptr();
            break;
        default:
            break;
        }
    }
    return ok;
}

// Move BUF from the start of a record of type RECORD to its field NAME and return the
// field, or NULL.  UNPARSED is set when the body ended inside an earlier field.
static lib_avro::FType *SeekField(lib_avro::FType &record, algo::strptr name, algo::memptr &buf, bool &unparsed) {
    lib_avro::FType *ret = NULL;
    ind_beg(lib_avro::type_zd_child_curs, field, record) {
        if (!ret && !unparsed) {
            if (field.fullname == name) {
                ret = &field;
            } else {
                unparsed = !field.p_items || !SkipValue(*field.p_items, buf);
            }
        }
    }ind_end;
    return unparsed ? NULL : ret;
}

// Move BUF from the start of an array or map of type CONTAINER to its item KEY (a map
// key, or a decimal array index) and return whether the item is there.  UNPARSED is
// set when the body ended before it.
static bool SeekItem(lib_avro::FType &container, algo::strptr key, algo::memptr &buf, bool &unparsed) {
    bool map = container.kind == lib_avro_Kind_map;
    i64 want = -1;
    bool wanted = map || (i64_ReadStrptrMaybe(want, key) && want >= 0);
    bool found = false;
    bool done = !wanted || !container.p_items;
    i64 idx = 0;
    while (!done && !found && !unparsed) {
        i64 count = 0;
        unparsed = !TakeBlockCount(buf, container, count);
        done = unparsed || count == 0;
        if (!done && ZeroItemQ(container)) {
            // an item that takes no bytes is reached by counting: the wanted one is in this block,
            // where BUF stands, or past it
            found = want - idx < count;
            idx += found ? 0 : count;
            count = 0;
        }
        for (i64 i = 0; i < count && !found && !unparsed; i++) {
            algo::memptr itemkey;
            if (map) {
                unparsed = !TakeString(buf, itemkey);
            }
            found = !unparsed && (map ? algo::strptr((char*)itemkey.elems, itemkey.n_elems) == key : idx == want);
            if (!found && !unparsed) {
                unparsed = !SkipValue(*container.p_items, buf);
            }
            idx++;
        }
    }
    return found;
}

// Look up PATH, field names and item keys joined by dots, in BODY, the Avro binary of
// a value of SCHEMA's root type, and return what the walk found.  On found, VALUE holds
// the value the path ends at: a null, a scalar, or only the kind of a compound.  A
// union is read through to the branch the body took, so a path into another branch is
// missing.  An empty PATH names the whole body.  The walk returns unparsed when the
// body ends early or breaks the schema: a branch index out of range, an int outside
// 32 bits, an enum index past the symbols.  Its cost is linear in the body, whatever
// item count a block claims.
lib_avro::Find lib_avro::LookupField(lib_avro::FSchema &schema, algo::memptr body, algo::strptr path, lib_avro::Value &value) {
    algo::memptr buf = body;
    lib_avro::FType *type = schema.p_root;
    bool unparsed = false;
    bool missing = false;
    algo::StringIter iter(path);
    while (!iter.EofQ() && !unparsed && !missing) {
        algo::strptr comp = algo::GetTokenChar(iter, '.');
        while (type && type->kind == lib_avro_Kind_union && !unparsed) {
            type = TakeBranch(buf, *type);
            unparsed = type == NULL;
        }
        if (unparsed) {
            // the body named no branch
        } else if (type && type->kind == lib_avro_Kind_record) {
            lib_avro::FType *field = SeekField(*type, comp, buf, unparsed);
            missing = !unparsed && !field;
            type = field ? field->p_items : NULL;
        } else if (type && (type->kind == lib_avro_Kind_map || type->kind == lib_avro_Kind_array)) {
            missing = !SeekItem(*type, comp, buf, unparsed) && !unparsed;
            type = type->p_items;
        } else {
            missing = true;
        }
    }
    if (!unparsed && !missing) {
        unparsed = !ReadValue(type, buf, value);
    }
    lib_avro::Find ret;
    if (unparsed) {
        ret = lib_avro_Find_unparsed;
    } else if (missing) {
        ret = lib_avro_Find_missing;
    } else {
        ret = lib_avro_Find_found;
    }
    return ret;
}

// -----------------------------------------------------------------------------
// Encoding a JSON value
// -----------------------------------------------------------------------------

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

// Return whether JSON NODE can be encoded as TYPE, judged by its JSON type alone; NULL,
// a record member the JSON omits, fits a null.  A union picks the first branch that fits.
static bool FitsQ(lib_avro::FType &type, lib_json::FNode *node) {
    u32 json = node ? node->type : u32(lib_json_FNode_type_null);
    bool num = json == lib_json_FNode_type_number;
    bool whole = num && algo::FindChar(node->value, '.') == -1 && algo::FindChar(node->value, 'e') == -1 && algo::FindChar(node->value, 'E') == -1;
    bool ret = false;
    switch (type.kind.value) {
    case lib_avro_Kind_null:    ret = json == lib_json_FNode_type_null; break;
    case lib_avro_Kind_boolean: ret = json == lib_json_FNode_type_true || json == lib_json_FNode_type_false; break;
    case lib_avro_Kind_int:
    case lib_avro_Kind_long:    ret = whole; break;
    case lib_avro_Kind_float:
    case lib_avro_Kind_double:  ret = num; break;
    case lib_avro_Kind_bytes:
    case lib_avro_Kind_string:
    case lib_avro_Kind_fixed:
    case lib_avro_Kind_enum:    ret = json == lib_json_FNode_type_string; break;
    case lib_avro_Kind_record:
    case lib_avro_Kind_map:     ret = json == lib_json_FNode_type_object; break;
    case lib_avro_Kind_array:   ret = json == lib_json_FNode_type_array; break;
    case lib_avro_Kind_union:   ret = true; break;
    default: break;
    }
    return ret;
}

// Push onto the encode stack a frame for JSON value NODE as type TYPE.
static void PushEnc(lib_avro::FType *type, lib_json::FNode *node) {
    lib_avro::Encframe &frame = lib_avro::encframe_Alloc();
    frame.p_type = type;
    frame.p_node = node;
    frame.p_field = type && type->kind == lib_avro_Kind_record ? lib_avro::zd_child_First(*type) : NULL;
    frame.next = 0;
    frame.begun = false;
}

// Append S to OUT as an Avro string: its length, then its bytes.
static void PutString(algo::ByteAry &out, algo::strptr s) {
    algo::EncodeVLCLEI64Z(out, ch_N(s));
    ary_Addary(out, algo::strptr_ToMemptr(s));
}

// Return the value of map entry FIELD, a JSON field node: its one child.
static lib_json::FNode *GetFieldValue(lib_json::FNode &field) {
    return c_child_N(field) == 1 ? c_child_Find(field, 0) : NULL;
}

// Encode JSON NODE as a value of SCHEMA's root type, in Avro binary, onto the end of
// OUT, and return whether it encodes; on failure ERR holds the reason and OUT is
// unchanged.  The JSON is read as a person writes it: a record is an object of its
// fields, a union takes the first branch the JSON type fits, an enum is its symbol,
// bytes and fixed are strings, and an omitted record field is a null.  The walk keeps
// its stack on FDb.encframe, so nesting costs heap, never C++ stack.
bool lib_avro::EncodeJson(lib_avro::FSchema &schema, lib_json::FNode *node, algo::ByteAry &out, algo::cstring &err) {
    i64 start = out.ary_n;
    bool ok = schema.p_root != NULL;
    lib_avro::encframe_RemoveAll();
    PushEnc(schema.p_root, node);
    while (ok && lib_avro::encframe_N() > 0) {
        i64 top = lib_avro::encframe_N() - 1;
        lib_avro::FType &type = *lib_avro::encframe_qFind(top).p_type;
        lib_json::FNode *val = lib_avro::encframe_qFind(top).p_node;
        bool fits = FitsQ(type, val);
        if (!fits) {
            err << (val ? tempstr() << "a JSON " << lib_json::type_ToCstr(*val) : tempstr() << "a missing member") << " does not encode as " << type.kind;
            ok = false;
        } else {
            switch (type.kind.value) {
            case lib_avro_Kind_null:
                lib_avro::encframe_RemoveLast();
                break;
            case lib_avro_Kind_boolean:
                ary_Alloc(out) = val->type == lib_json_FNode_type_true ? 1 : 0;
                lib_avro::encframe_RemoveLast();
                break;
            case lib_avro_Kind_int:
            case lib_avro_Kind_long: {
                i64 i = 0;
                ok = i64_ReadStrptrMaybe(i, val->value) && (tempstr() << i) == val->value;
                ok = ok && (type.kind == lib_avro_Kind_long || (i >= INT32_MIN && i <= INT32_MAX));
                if (ok) {
                    algo::EncodeVLCLEI64Z(out, i);
                } else {
                    err << val->value << " is out of range for " << type.kind;
                }
                lib_avro::encframe_RemoveLast();
            } break;
            case lib_avro_Kind_float:
            case lib_avro_Kind_double: {
                double d = 0;
                ok = double_ReadStrptrMaybe(d, val->value);
                float f = float(d);
                if (!ok) {
                    err << val->value << " does not read as " << type.kind;
                } else if (type.kind == lib_avro_Kind_float) {
                    ary_Addary(out, algo::memptr((u8*)&f, 4));
                } else {
                    ary_Addary(out, algo::memptr((u8*)&d, 8));
                }
                lib_avro::encframe_RemoveLast();
            } break;
            case lib_avro_Kind_bytes:
            case lib_avro_Kind_string:
                PutString(out, val->value);
                lib_avro::encframe_RemoveLast();
                break;
            case lib_avro_Kind_fixed:
                ok = ch_N(val->value) == type.size;
                if (ok) {
                    ary_Addary(out, algo::strptr_ToMemptr(val->value));
                } else {
                    err << "fixed " << type.fullname << " takes " << type.size << " bytes";
                }
                lib_avro::encframe_RemoveLast();
                break;
            case lib_avro_Kind_enum: {
                i64 idx = -1;
                for (i64 i = 0; i < symbol_N(type) && idx == -1; i++) {
                    if (symbol_qFind(type, i) == val->value) {
                        idx = i;
                    }
                }
                ok = idx >= 0;
                if (ok) {
                    algo::EncodeVLCLEI64Z(out, idx);
                } else {
                    err << val->value << " is no symbol of enum " << type.fullname;
                }
                lib_avro::encframe_RemoveLast();
            } break;
            case lib_avro_Kind_union: {
                i64 idx = -1;
                for (i64 i = 0; i < c_branch_N(type) && idx == -1; i++) {
                    if (FitsQ(*c_branch_Find(type, i), val)) {
                        idx = i;
                    }
                }
                ok = idx >= 0;
                lib_avro::encframe_RemoveLast();
                if (ok) {
                    algo::EncodeVLCLEI64Z(out, idx);
                    PushEnc(c_branch_Find(type, idx), val);
                } else {
                    err << "no branch of a union fits a " << lib_json::type_ToCstr(*val);
                }
            } break;
            case lib_avro_Kind_record: {
                lib_avro::FType *field = lib_avro::encframe_qFind(top).p_field;
                if (field) {
                    lib_avro::encframe_qFind(top).p_field = lib_avro::type_zd_child_Next(*field);
                    PushEnc(field->p_items, lib_json::ind_objfld_Find(lib_json::FldKey(val, field->fullname)));
                } else {
                    lib_avro::encframe_RemoveLast();
                }
            } break;
            case lib_avro_Kind_array:
            case lib_avro_Kind_map: {
                lib_avro::Encframe &frame = lib_avro::encframe_qFind(top);
                i64 n = c_child_N(*val);
                if (!frame.begun) {
                    frame.begun = true;
                    if (n > 0) {
                        algo::EncodeVLCLEI64Z(out, n);
                    }
                }
                if (frame.next < n) {
                    lib_json::FNode &child = *c_child_Find(*val, u64(frame.next));
                    frame.next++;
                    if (type.kind == lib_avro_Kind_map) {
                        PutString(out, child.value);
                        PushEnc(type.p_items, GetFieldValue(child));
                    } else {
                        PushEnc(type.p_items, &child);
                    }
                } else {
                    ary_Alloc(out) = 0;
                    lib_avro::encframe_RemoveLast();
                }
            } break;
            default:
                err << "type " << type.kind << " cannot be encoded";
                ok = false;
                break;
            }
        }
    }
    while (!ok && i64(out.ary_n) > start) {
        ary_RemoveLast(out);
    }
    return ok;
}
