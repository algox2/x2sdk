// Copyright (C) 2024,2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2014-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: lib_json (lib) -- Full json support library
// Exceptions: NO
// Header: include/lib_json.h
//
// JSON library
// predefined conversions from basic types to json nodes

#pragma once

#include "include/gen/lib_json_gen.h"
lib_json::FNode *u64_FmtJson(u64 value, lib_json::FNode *parent);
lib_json::FNode *u32_FmtJson(u32 value, lib_json::FNode *parent);
lib_json::FNode *u16_FmtJson(u16 value, lib_json::FNode *parent);
lib_json::FNode *u8_FmtJson(u8 value, lib_json::FNode *parent);
lib_json::FNode *i64_FmtJson(i64 value, lib_json::FNode *parent);
lib_json::FNode *i32_FmtJson(i32 value, lib_json::FNode *parent);
lib_json::FNode *i16_FmtJson(i16 value, lib_json::FNode *parent);
lib_json::FNode *i8_FmtJson(i8 value, lib_json::FNode *parent);
lib_json::FNode *double_FmtJson(double value, lib_json::FNode *parent);
lib_json::FNode *float_FmtJson(float value, lib_json::FNode *parent);
lib_json::FNode *bool_FmtJson(bool value, lib_json::FNode *parent);
lib_json::FNode *char_FmtJson(char value, lib_json::FNode *parent);

namespace lib_json { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib/lib_json.cpp
    //

    // Create new node
    // enforce hierarchy rules
    lib_json::FNode &NewNode(lib_json::FNode *parent, lib_json_FNode_type_Enum type, strptr field);

    // PARENT    parent node or NULL
    // TYPE      node type
    // VALUE     node value where applicable (only for field, string, number)
    lib_json::FNode &NewNode(lib_json::FNode *parent, lib_json_FNode_type_Enum type);

    // PARENT    parent node or NULL
    // TYPE      node type
    // VALUE     node value where applicable (only for field, string, number)
    // Construct 2 nodes, a "field" node named FIELD, and its value of type TYPE.
    // Return the VALUE.
    lib_json::FNode &NewFieldVal(lib_json::FNode *parent, lib_json_FNode_type_Enum type, strptr field);
    lib_json::FNode &NewFieldNode(lib_json::FNode *parent, strptr field);
    lib_json::FNode &NewObjectNode(lib_json::FNode *parent, strptr field = strptr());
    lib_json::FNode &NewArrayNode(lib_json::FNode *parent, strptr field = strptr());
    lib_json::FNode &NewStringNode(lib_json::FNode *parent, strptr field = strptr(), strptr value = strptr());
    lib_json::FNode &NewNumberNode(lib_json::FNode *parent, strptr field = strptr(), strptr value = strptr("0"));
    lib_json::FNode &NewBoolNode(lib_json::FNode *parent, strptr field = strptr(), bool value = true);

    // Parse JSON text into a tree according to ECMA-404.  Call repeatedly with new
    // data portions; usable directly as a read hook.
    //
    // PARSER    parser handle
    // BUF       input buffer; non-zero-length parses a new portion, zero-length
    // finalizes and checks completeness
    // RETURN    true for OK, false for parse error
    //
    // After finalization the root node is parser.root_node.  The parser destructor
    // deletes the tree; to detach it set parser.root_node=NULL.
    bool JsonParse(lib_json::FParser &parser, strptr buf);

    // AMC cleanup function - automatically delete parsed JSON tree
    //     (user-implemented function, prototype is in amc-generated header)
    // void root_node_Cleanup(lib_json::FParser& parent); // dmmeta.ffunc:lib_json.FParser.root_node.Cleanup

    // Write STR to OUT as a JSON string, quotes included.  Solidus need not be
    // escaped when printing, only when parsing.  JSON text is Unicode, so a byte of
    // STR that begins no valid UTF-8 sequence is written as U+FFFD, which keeps OUT
    // parseable; a valid sequence is copied as is.
    void JsonSerializeString(algo::strptr str, algo::cstring &out);

    // Serialize the JSON tree to text.
    // NODE      root node to start from
    // OUT       target string
    // PRETTY    0 = compact; 1 = algo style pretty printer; 2 = standard (jq) style
    // INDENT    level of indenting (for pretty-formatting)
    void JsonSerialize(lib_json::FNode* node, cstring &out, u32 pretty = 0, u32 indent = 0);

    // Return the text of ROOT, a tree that the caller built to print or send, and delete
    // the tree.  PRETTY is JsonSerialize's.
    tempstr JsonSerializeDelete(lib_json::FNode &root, u32 pretty = 0);

    // Return the last line of TEXT that opens a JSON object, or an empty string.  A tool
    // that prints one object as its answer logs its other lines around it.
    tempstr GetObjectLine(strptr text);

    // Return the value node of the field KEY of the JSON object MAP, or NULL when MAP
    // is NULL or lacks it.  KEY is one key, which may hold a dot.  ind_objfld indexes
    // the value node of a field, keyed by the object and the field's name.
    lib_json::FNode *FindMapValue(lib_json::FNode *map, strptr key);

    // Add to the JSON object MAP the string VALUE under the key KEY: one object of a
    // map from object key to value, which a tool prints for the objects that its
    // rows ask for, or for those that a device holds.  A key that MAP holds with
    // VALUE is the same object, met twice, as a route that a tool reads once for
    // each gateway that shares its route table.  A key that MAP holds with another
    // value is two objects with one key,
    // which a reader of the map would see as one: print lib_json.map_dupkey, keep
    // the first value, and set the exit code, so the run fails.
    void AddMapValue(lib_json::FNode &map, strptr key, strptr value);

    // Return, one per line, the keys of the map WANT whose value the map READ lacks
    // or holds otherwise, then the keys of READ that WANT lacks: the drift between
    // the objects that rows ask for and those that a device holds.  A terraform
    // module that records one object per key computes the same drift, so a tool's
    // check and the module agree.  An empty string means the maps agree.  WANT and READ are JSON objects of strings, or NULL for no map.
    tempstr GetMapDrift(lib_json::FNode *want, lib_json::FNode *read);

    // Find node in object chain
    // PARENT    node to start from
    // PATH      dot-separated list of field keys, e.g. abc.def.ghi
    lib_json::FNode* node_Find(lib_json::FNode* parent, strptr path);

    // Get node value as string; empty on error or null value; true/false become 0/1
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    strptr strptr_Get(lib_json::FNode* parent, strptr path);

    // Get array node, NULL on error
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    lib_json::FNode* node_GetArray(lib_json::FNode* parent, strptr path);

    // The values of the array node at PATH, joined with commas; empty when there is
    // no array there.  Labels and tags travel as comma lists in filters and record
    // fields, while gitlab answers an array.
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    tempstr csv_Get(lib_json::FNode* parent, strptr path);

    // Get node value as u32.  DFLT is returned if the path is not found or the value
    // is malformatted.  true/false become 0/1; a string of digits reads as its number.
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    u32 u32_Get(lib_json::FNode* parent, strptr path, int dflt = 0);

    // Get node value as i32.  DFLT is returned if the path is not found or the value
    // is malformatted.  true/false become 0/1; a string of digits reads as its number.
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    i32 i32_Get(lib_json::FNode* parent, strptr path, int dflt = 0);

    // Get node value as bool.  A number is true if nonzero; a string is true if
    // non-empty.  DFLT is returned on any error.
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    u32 bool_Get(lib_json::FNode* parent, strptr path, int dflt = false);
    //     (user-implemented function, prototype is in amc-generated header)
    // lib_json::FldKey fldkey_Get(lib_json::FNode &node);

    // -------------------------------------------------------------------
    // include/lib_json.inl.h
    //

    // Check for parse error
    //
    // PARSER    parser handle
    // RETURN    true for OK, false for parse error
    inline bool JsonParseOkQ(lib_json::FParser &parser);
}

#include "include/lib_json.inl.h"
#include "include/gen/lib_json_gen.inl.h"
