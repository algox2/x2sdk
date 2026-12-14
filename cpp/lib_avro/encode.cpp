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
// Source: cpp/lib_avro/encode.cpp
//
// The encoder from JSON to an Avro body.
// - The JSON form of a value must fit its type (avjson_<avjson>_fits).
// - The form of the type writes the value (avwire_<avwire>_encode).
// - The codec of each scalar writes its bytes (avscalar_<avscalar>_encode).

#include "include/algo.h"
#include "include/lib_avro.h"
#include "include/lib_json.h"

#include <charconv>
#include <cmath>

// Return the JSON type of CTX's node; a record member the JSON omits reads as null.
static u32 FitJson(lib_avro::Fitctx &ctx) {
    return ctx.p_node ? ctx.p_node->type : u32(lib_json_FNode_type_null);
}

// Return whether CTX's node is a JSON number written as a whole number.
static bool FitWholeQ(lib_avro::Fitctx &ctx) {
    algo::strptr text = ctx.p_node ? algo::strptr(ctx.p_node->value) : algo::strptr();
    return FitJson(ctx) == lib_json_FNode_type_number && algo::FindChar(text, '.') == -1
        && algo::FindChar(text, 'e') == -1 && algo::FindChar(text, 'E') == -1;
}

// No JSON value has form none.
void lib_avro::avjson_none_fits(lib_avro::Fitctx &ctx) {
    ctx.fits = false;
}

// JSON null, or an omitted member.
void lib_avro::avjson_null_fits(lib_avro::Fitctx &ctx) {
    ctx.fits = FitJson(ctx) == lib_json_FNode_type_null;
}

// JSON true or false.
void lib_avro::avjson_bool__fits(lib_avro::Fitctx &ctx) {
    ctx.fits = FitJson(ctx) == lib_json_FNode_type_true || FitJson(ctx) == lib_json_FNode_type_false;
}

// A whole JSON number.
void lib_avro::avjson_whole_fits(lib_avro::Fitctx &ctx) {
    ctx.fits = FitWholeQ(ctx);
}

// A JSON number.
void lib_avro::avjson_number_fits(lib_avro::Fitctx &ctx) {
    ctx.fits = FitJson(ctx) == lib_json_FNode_type_number;
}

// A JSON string.
void lib_avro::avjson_string_fits(lib_avro::Fitctx &ctx) {
    ctx.fits = FitJson(ctx) == lib_json_FNode_type_string;
}

// A JSON string; ReadBinary refuses a character above U+00FF.
void lib_avro::avjson_binary_fits(lib_avro::Fitctx &ctx) {
    ctx.fits = FitJson(ctx) == lib_json_FNode_type_string;
}

// A JSON object.
void lib_avro::avjson_object_fits(lib_avro::Fitctx &ctx) {
    ctx.fits = FitJson(ctx) == lib_json_FNode_type_object;
}

// A JSON array.
void lib_avro::avjson_array_fits(lib_avro::Fitctx &ctx) {
    ctx.fits = FitJson(ctx) == lib_json_FNode_type_array;
}

// Any JSON value; a union's encode picks the branch.
void lib_avro::avjson_any_fits(lib_avro::Fitctx &ctx) {
    ctx.fits = true;
}

// Return whether JSON NODE can be encoded as TYPE, judged by its JSON type alone
// (avjson_<avjson>_fits, TYPE's JSON form).
static bool FitsQ(lib_avro::FType &type, lib_json::FNode *node) {
    lib_avro::Fitctx ctx;
    ctx.p_type = &type;
    ctx.p_node = node;
    lib_avro::fits_Call(*type.p_json, ctx);
    return ctx.fits;
}

// Append to OUT the bytes JSON string TEXT stands for, one byte per character, U+0000 to
// U+00FF, as Avro's JSON encoding writes bytes and fixed values; return whether TEXT holds
// only such characters.
static bool ReadBinary(algo::strptr text, algo::ByteAry &out) {
    bool ret = true;
    int pos = 0;
    u32 c = 0;
    while (ret && pos < text.n_elems) {
        ret = lib_json::Utf8Decode(text, pos, c) && c <= 0xff;
        ary_Alloc(out) = u8(c);
    }
    return ret;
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

// Refuse the JSON value of W: set the reason, which names the kind it does not encode as.
void lib_avro::EncRefuse(lib_avro::Walk &w, algo::strptr reason) {
    *w.err << reason;
    w.ok = false;
}

// Return whether W's JSON value has the JSON form of W's type, and refuse
// it when it has not.
static bool EncFitQ(lib_avro::Walk &w) {
    bool ret = FitsQ(*w.p_type, w.p_node);
    if (!ret) {
        lib_avro::EncRefuse(w, tempstr() << (w.p_node ? tempstr() << "a JSON " << lib_json::type_ToCstr(*w.p_node) : tempstr() << "a missing member")
                            << " does not encode as " << w.p_type->p_kind->avkind);
    }
    return ret;
}

// No value has codec none.
void lib_avro::avscalar_none_encode(lib_avro::Walk &w) {
    lib_avro::EncRefuse(w, tempstr() << "type " << w.p_type->p_kind->avkind << " is no value");
}

// A null writes nothing.
void lib_avro::avscalar_null_encode(lib_avro::Walk &w) {
    (void)w;
}

// A boolean writes one byte.
void lib_avro::avscalar_boolean_encode(lib_avro::Walk &w) {
    algo::EncodeBoolean(*w.out, w.p_node->type == lib_json_FNode_type_true);
}

// A whole number writes a varint; one of 4 bytes (an int) refuses a value outside 32 bits.
void lib_avro::avscalar_whole_encode(lib_avro::Walk &w) {
    algo::strptr text = w.p_node->value;
    i64 i = 0;
    w.ok = i64_ReadStrptrMaybe(i, text) && (tempstr() << i) == text;
    w.ok = w.ok && (w.p_type->size == 8 || (i >= INT32_MIN && i <= INT32_MAX));
    if (w.ok) {
        algo::EncodeVLCLEI64Z(*w.out, i);
    } else {
        *w.err << text << " is out of range for " << w.p_type->p_kind->avkind;
    }
}

// A real writes IEEE 754 in its 4 or 8 bytes.
void lib_avro::avscalar_real_encode(lib_avro::Walk &w) {
    double d = 0;
    w.ok = double_ReadStrptrMaybe(d, w.p_node->value);
    if (!w.ok) {
        *w.err << w.p_node->value << " does not read as " << w.p_type->p_kind->avkind;
    } else if (w.p_type->size == 4) {
        algo::EncodeLEF32(*w.out, float(d));
    } else {
        algo::EncodeLEF64(*w.out, d);
    }
}

// Bytes and a fixed write one byte per character of the string (ReadBinary): bytes after
// their count, a fixed exactly its size.
void lib_avro::avscalar_binary_encode(lib_avro::Walk &w) {
    lib_avro::FType &type = *w.p_type;
    bool fixed = KindQ(type, lib_avro_Kind_fixed);
    algo::ByteAry bytes;
    w.ok = ReadBinary(w.p_node->value, bytes) && (!fixed || ary_N(bytes) == type.size);
    if (w.ok && !fixed) {
        algo::EncodeVLCLEI64Z(*w.out, ary_N(bytes));
    }
    if (w.ok) {
        ary_Addary(*w.out, ary_Getary(bytes));
    } else if (fixed) {
        *w.err << "fixed " << type.fullname << " takes " << type.size << " bytes";
    } else {
        *w.err << "bytes hold a character above U+00FF";
    }
}

// A string writes its bytes after their length.
void lib_avro::avscalar_string_encode(lib_avro::Walk &w) {
    PutString(*w.out, w.p_node->value);
}

// An enum writes the index of its symbol (ind_symbol).
void lib_avro::avscalar_enum__encode(lib_avro::Walk &w) {
    lib_avro::FType &type = *w.p_type;
    lib_avro::FSymbol *symbol = lib_avro::ind_symbol_Find(type, w.p_node->value);
    w.ok = symbol != NULL;
    if (symbol) {
        algo::EncodeVLCLEI64Z(*w.out, symbol->idx);
    } else {
        *w.err << w.p_node->value << " is no symbol of enum " << type.fullname;
    }
}

// A decimal writes the unscaled integer of its number (algo::ReadScaledMaybe) in big-endian
// two's complement: a fixed in its size, a bytes in the fewest bytes after their count.
// A number with more digits than the precision, or past the scale, refuses.
void lib_avro::avscalar_decimal_encode(lib_avro::Walk &w) {
    lib_avro::FType &type = *w.p_type;
    bool fixed = KindQ(type, lib_avro_Kind_fixed);
    i128 unscaled = 0;
    w.ok = algo::ReadScaledMaybe(w.p_node->value, type.scale, type.precision, unscaled);
    i64 width = fixed ? type.size : algo::SignedByteWidth(unscaled);
    w.ok = w.ok && algo::SignedByteWidth(unscaled) <= width;
    if (w.ok && !fixed) {
        algo::EncodeVLCLEI64Z(*w.out, width);
    }
    if (w.ok) {
        algo::EncodeBEIntN(*w.out, unscaled, width);
    } else {
        *w.err << w.p_node->value << " is no decimal of precision " << type.precision << " and scale " << type.scale;
    }
}

// Encode W's JSON value as TYPE, one level deeper, by the hook of its shape
// (avwire_<avwire>_encode), which calls EncodeValue again for each field or item.
void lib_avro::EncodeValue(lib_avro::Walk &w, lib_avro::FType &type) {
    if (lib_avro::EnterMaybe(w)) {
        w.p_type = &type;
        lib_avro::encode_Call(*type.p_kind->p_wire, w);
    }
    w.depth--;
}

// A kind with shape none (a field) has no value of its own.
void lib_avro::avwire_none_encode(lib_avro::Walk &w) {
    lib_avro::EncRefuse(w, tempstr() << "type " << w.p_type->p_kind->avkind << " is no value");
}

// A scalar of the JSON form of its type writes by its codec (avscalar_<avscalar>_encode).
void lib_avro::avwire_scalar_encode(lib_avro::Walk &w) {
    if (EncFitQ(w)) {
        lib_avro::encode_Call(*w.p_type->p_scalar, w);
    }
}

// A record writes each field's value from the member of its name, in declaration
// order; an omitted member encodes as a null.
void lib_avro::avwire_fields_encode(lib_avro::Walk &w) {
    lib_avro::FType &record = *w.p_type;
    lib_json::FNode *object = w.p_node;
    if (EncFitQ(w)) {
        ind_beg(lib_avro::type_zd_child_curs, field, record) if (w.ok) {
            w.p_node = lib_json::FindMapValue(object, field.fullname);
            lib_avro::EncodeValue(w, *field.p_items);
        }ind_end;
    }
}

// An array or a map writes one block: its count, unless it is empty, each item (a map
// entry's key, then its value), then the zero count that ends the blocks.
static void EncodeBlocks(lib_avro::Walk &w) {
    lib_avro::FType &container = *w.p_type;
    lib_json::FNode *node = w.p_node;
    bool map = KindQ(container, lib_avro_Kind_map);
    if (EncFitQ(w)) {
        if (c_child_N(*node) > 0) {
            algo::EncodeVLCLEI64Z(*w.out, c_child_N(*node));
        }
        ind_beg(lib_json::node_c_child_curs, child, *node) if (w.ok) {
            if (map) {
                PutString(*w.out, child.value);
            }
            w.p_node = map ? GetFieldValue(child) : &child;
            lib_avro::EncodeValue(w, *container.p_items);
        }ind_end;
        ary_Alloc(*w.out) = 0;
    }
}

// An array.
void lib_avro::avwire_blocks_encode(lib_avro::Walk &w) {
    EncodeBlocks(w);
}

// A map.
void lib_avro::avwire_keyblocks_encode(lib_avro::Walk &w) {
    EncodeBlocks(w);
}

// A union writes the index of the first branch whose JSON form the value has
// (lib_avro.union), then the value as that branch, at the union's own depth.
void lib_avro::avwire_branch_encode(lib_avro::Walk &w) {
    lib_avro::FType &type = *w.p_type;
    lib_avro::FType *branch = NULL;
    i32 idx = 0;
    for (; idx < i32(c_branch_N(type)) && !branch; idx++) {
        lib_avro::FType *cand = c_branch_Find(type, idx);
        branch = FitsQ(*cand, w.p_node) ? cand : NULL;
    }
    if (branch) {
        algo::EncodeVLCLEI64Z(*w.out, idx - 1);
        w.p_type = branch;
        lib_avro::encode_Call(*branch->p_kind->p_wire, w);
    } else {
        lib_avro::EncRefuse(w, tempstr() << "no branch of a union fits a " << (w.p_node ? lib_json::type_ToCstr(*w.p_node) : algo::strptr("missing member")));
    }
}
