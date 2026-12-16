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

    // Append codepoint C to OUT as UTF-8.  A codepoint above 10ffff appends nothing.
    // todo check and not encode:
    // d800-dfff  : UTF-16 surrogate pairs, which UTF-8/UTF-32 may not encode.
    // fdd0-fdef  : Non-characters.
    // xfffe-xffff: Unassigned (x from 0 to 10 hex): fffe-ffff, 1fffe-1ffff, etc.
    void Utf8Encode(u32 c, cstring &out);

    // Read the codepoint at POS in S into C, move POS past it, and return whether S holds a
    // valid UTF-8 sequence there (algo::Utf8SeqLen).  An ASCII byte is its own codepoint.
    bool Utf8Decode(strptr s, int &pos, u32 &c);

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

    // Delete the tree PARSER holds and give PARSER the state of a new parser, so one parser
    // reads one text after another (JsonParse) or takes a tree built without text.
    void JsonParseReset(lib_json::FParser &parser);

    // Write STR to OUT as a JSON string, quotes included.  Solidus need not be
    // escaped when printing, only when parsing.  JSON text is Unicode, so a byte of
    // STR that begins no valid UTF-8 sequence is written as U+FFFD, which keeps OUT
    // parseable; a valid sequence is copied as is.  A run of bytes that go out as
    // themselves (0x20 to 0x7f but quote and backslash) is copied in one append, since
    // most strings are such a run and a call per byte cost the most of a span's write.
    void JsonSerializeString(algo::strptr str, algo::cstring &out);

    // Write STR to OUT as the inside of a JSON string, escaped as JsonSerializeString escapes it,
    // with no quotes, so a caller writes one JSON string from several parts.
    void JsonSerializeStringBody(algo::strptr str, algo::cstring &out);

    // Append the ssim tuple TUPLE to OUT as one JSON object with no whitespace: key "@type"
    // holds the head, then each attribute in order, its name the key.  A nonzero byte i of
    // BARE says attribute i's value is JSON text already (a number, true, false or an object)
    // and goes out as it is; every other value, and each one past BARE's end, is a JSON string.
    // The caller that knows the schema decides BARE; a caller that does not passes it empty.
    void TupleToJson(algo::Tuple &tuple, algo::aryptr<u8> bare, algo::cstring &out);

    // The JSON forms of a scalar: each row of dmmeta.jsonform is one way to print a scalar as
    // JSON, and JsonForm<Form> prints a typed value in form <form>.  Code amc generates calls
    // it for a protobuf field; the row's hook (jsonform_<form>_print) calls it for a value
    // whose form is read at run time (lib_avro's FAvscalar.p_jsonform, resolved as the codec
    // table loads, and lib_parquet through it).  A form no
    // generated code prints (null, uint, decimal, binary) has its hook alone.
    //
    // Append VALUE to OUT as true or false.
    void JsonFormBool(algo::cstring &out, bool value);

    // Append VALUE to OUT as a JSON number: a signed integer in decimal.
    void JsonFormInt(algo::cstring &out, i64 value);

    // Append VALUE to OUT as a decimal string, as proto3 writes a 64-bit integer, since a JSON
    // number holds 53 bits exactly.
    void JsonFormQuoted(algo::cstring &out, i64 value);

    // Append the unsigned VALUE to OUT as a decimal string.
    void JsonFormQuoted(algo::cstring &out, u64 value);

    // Append VALUE to OUT as a JSON number in the fewest digits that read back as the double,
    // in plain or scientific notation, whichever is shorter (1.5, 2, 1e+100).  JSON has no NaN
    // or infinity, so they print as the strings "NaN", "Infinity" and "-Infinity", as proto3
    // JSON writes them.
    void JsonFormReal(algo::cstring &out, double value);

    // Append VALUE to OUT as JsonFormReal of a double does, in the fewest digits that read back
    // as the float.
    void JsonFormReal(algo::cstring &out, float value);

    // Append the UTF-8 text VALUE to OUT as a JSON string (JsonSerializeString).
    void JsonFormString(algo::cstring &out, algo::strptr value);

    // Append BYTES to OUT as a JSON string of their base64.
    void JsonFormBase64(algo::cstring &out, algo::memptr bytes);

    // Append BYTES to OUT as a JSON string of their lowercase hex, as OTLP JSON writes a trace
    // or span id.
    void JsonFormHex(algo::cstring &out, algo::memptr bytes);

    // A group prints by its members, and a codec read in parts by its walk events, so its value
    // prints nothing.
    //     (user-implemented function, prototype is in amc-generated header)
    // void jsonform_none_print(lib_json::Jsonval &val); // dmmeta.jsonform:none

    // Print null.
    // void jsonform_null_print(lib_json::Jsonval &val); // dmmeta.jsonform:null

    // Print VAL.i as a boolean (JsonFormBool).
    // void jsonform_bool__print(lib_json::Jsonval &val); // dmmeta.jsonform:bool

    // Print VAL.i as a signed integer (JsonFormInt).
    // void jsonform_int__print(lib_json::Jsonval &val); // dmmeta.jsonform:int

    // Print the 64 bits of VAL.i as an unsigned integer in decimal.
    // void jsonform_uint_print(lib_json::Jsonval &val); // dmmeta.jsonform:uint

    // Print VAL.i as a decimal string (JsonFormQuoted).
    // void jsonform_quoted_print(lib_json::Jsonval &val); // dmmeta.jsonform:quoted

    // Print VAL.d as a float when VAL.f32, else as a double (JsonFormReal).
    // void jsonform_real_print(lib_json::Jsonval &val); // dmmeta.jsonform:real

    // Print the unscaled integer VAL.dec as a JSON number with VAL.scale places, every place
    // printed (12.50).
    // void jsonform_decimal_print(lib_json::Jsonval &val); // dmmeta.jsonform:decimal

    // Print VAL.bytes as a JSON string of one character per byte, U+0000 to U+00FF, as Avro's
    // JSON encoding writes bytes and fixed values: each byte reads back from its character.
    // void jsonform_binary_print(lib_json::Jsonval &val); // dmmeta.jsonform:binary

    // Print VAL.bytes as a JSON string of UTF-8 text (JsonFormString).
    // void jsonform_string_print(lib_json::Jsonval &val); // dmmeta.jsonform:string

    // Print VAL.bytes in base64 (JsonFormBase64).
    // void jsonform_base64_print(lib_json::Jsonval &val); // dmmeta.jsonform:base64

    // Print VAL.bytes in lowercase hex (JsonFormHex).
    // void jsonform_hex_print(lib_json::Jsonval &val); // dmmeta.jsonform:hex

    // Make W write onto the end of OUT, owing no comma.
    void JsonStart(lib_json::JsonWriter &w, algo::cstring &out);

    // Open an object when OBJ is set, else an array, as the next value of W.
    void JsonBegin(lib_json::JsonWriter &w, bool obj);

    // Close the object, when OBJ is set, or the array that W has open.
    void JsonEnd(lib_json::JsonWriter &w, bool obj);

    // Write the member name NAME as a string; the member's value is next.
    void JsonKey(lib_json::JsonWriter &w, algo::strptr name);

    // Write a member name from VALUE, the JSON text of a value: a string as it is, and any
    // other value as a string of its text, since a JSON member name is a string.
    void JsonKeyValue(lib_json::JsonWriter &w, algo::strptr value);

    // Start the next value of W, an item or a member's value: write the comma it owes, and
    // return the text the caller appends the value to.
    algo::cstring &JsonValue(lib_json::JsonWriter &w);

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

    // Return the last element of ARRAY whose field "key" holds the text KEY: the entry of KEY in a
    // list of {"key":...,"value":...} objects, as OTLP attributes and cloud labels and metadata
    // are written; the last one wins when the list repeats a key.  NULL when ARRAY is NULL, is
    // no array, or holds no such element.  O(elements).
    lib_json::FNode* KeyEntryFind(lib_json::FNode* array, strptr key);

    // Get node value as string; empty on error or null value; true/false become 0/1
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    strptr strptr_Get(lib_json::FNode* parent, strptr path);

    // Set TEXT to the text of the scalar NODE and return true: the value of a string or
    // a number, "true" or "false".  For any other node (null, array, object, field) return
    // false and append the node type to the error text.  The generated JSON readers
    // ($Name_ReadJsonMaybe) read a scalar field through its String read of this text.
    bool ScalarTextMaybe(lib_json::FNode &node, algo::strptr &text);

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

    // Get node value as u64.  DFLT is returned if the path is not found or the value is
    // malformatted.  true/false become 0/1; a string of digits reads as its number, as the
    // protobuf JSON mapping writes a 64-bit integer.
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    u64 u64_Get(lib_json::FNode* parent, strptr path, u64 dflt = 0);

    // Get node value as i64.  DFLT is returned if the path is not found or the value is
    // malformatted.  true/false become 0/1; a string of digits reads as its number, as the
    // protobuf JSON mapping writes a 64-bit integer.
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    i64 i64_Get(lib_json::FNode* parent, strptr path, i64 dflt = 0);

    // Get node value as double.  DFLT is returned if the path is not found or the value is
    // malformatted.  true/false become 0/1; a number, or a string holding one, reads as it is;
    // the strings NaN, Infinity and -Infinity, as the protobuf JSON mapping writes a non-finite
    // double, read as those values.
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    double double_Get(lib_json::FNode* parent, strptr path, double dflt = 0);

    // Get node value as bool.  A number is true if nonzero; a string is true if
    // non-empty.  DFLT is returned on any error.
    // PARENT    node to start from
    // PATH      dot-separated list of field keys
    u32 bool_Get(lib_json::FNode* parent, strptr path, int dflt = false);
    //     (user-implemented function, prototype is in amc-generated header)
    // lib_json::FldKey fldkey_Get(lib_json::FNode &node);

    // Start SCAN on TEXT, the whole JSON text, at its first byte, with no fault.  A scan reads the
    // text in one pass with no tree, for a reader that walks the text itself (lib_pb::JsonToPbuf):
    // the caller steps with ScanTake, ScanSepMaybe, ScanKey, ScanScalar and ScanSkip, which read
    // strings, escapes, numbers and words as JsonParse reads them.  The first fault clears
    // SCAN.ok, and every step after it does nothing.
    void ScanStart(lib_json::FScan &scan, strptr text);

    // Delete the token node ScanStart allocated for SCAN, as SCAN ends.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tok_Cleanup(lib_json::FScan &scan); // dmmeta.ffunc:lib_json.FScan.tok.Cleanup

    // Skip the whitespace at SCAN.at (RFC 8259: space, tab, newline, carriage return).
    void ScanWs(lib_json::FScan &scan);

    // Skip whitespace, and return the character at SCAN.at, 0 at the end.
    char ScanPeek(lib_json::FScan &scan);

    // Take the character C after whitespace, or record a fault.
    void ScanTake(lib_json::FScan &scan, char c);

    // Take the separator after a member or an element, ',' or CLOSE, and return whether another
    // member or element follows: false at CLOSE or at a fault.
    bool ScanSepMaybe(lib_json::FScan &scan, char close);

    // Read the JSON string at SCAN.at into OUT, its escapes undone; a run with no escape copies
    // in one append.
    void ScanString(lib_json::FScan &scan, cstring &out);

    // Read the JSON string at SCAN.at, a key, and return it: a view into the text when it holds
    // no escape, else its text undone into SCAN.keybuf.
    strptr ScanKey(lib_json::FScan &scan);

    // Read the JSON scalar at SCAN.at into SCAN.tok: a string, a number (its text), true, false
    // or null, typed as JsonParse types its node.  An object, an array or another word is a fault.
    void ScanScalar(lib_json::FScan &scan);

    // Skip the JSON value at SCAN.at, checking its syntax, at DEPTH levels of objects and arrays
    // below where the caller's walk stands.
    // cpp.recursion: the depth stops at SCAN.skipdepth_max levels, past which the value is a fault.
    void ScanSkip(lib_json::FScan &scan, int depth);

    // Skip trailing whitespace, and return whether SCAN read its whole text with no fault.
    bool ScanDoneMaybe(lib_json::FScan &scan);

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
