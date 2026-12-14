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
// Target: atf_amc (exe) -- Unit tests for amc (see amctest table)
// Exceptions: yes
// Source: cpp/atf_amc/json.cpp -- JSON read and print of generated ctypes
//

#include "include/algo.h"
#include "include/atf_amc.h"


// -----------------------------------------------------------------------------

// Parse TEXT and read its root node into ROW with JsonRecord_ReadJsonMaybe.
// Return false when the parse or the read refuses.
static bool ReadRecordJson(atf_amc::JsonRecord &row, algo::strptr text) {
    lib_json::FParser parser;
    bool ok = lib_json::JsonParse(parser, text);
    ok = ok && lib_json::JsonParse(parser, "");
    ok = ok && parser.root_node != NULL;
    ok = ok && atf_amc::JsonRecord_ReadJsonMaybe(row, *parser.root_node);
    return ok;
}

// -----------------------------------------------------------------------------

// Read TEXT into a new JsonRecord, check that the read fails, and return the error text.
static tempstr ReadRecordJsonErr(algo::strptr text) {
    atf_amc::JsonRecord row;
    bool ok = ReadRecordJson(row, text);
    tempstr err(algo_lib::DetachBadTags());
    vrfy(!ok, tempstr() << "atf_amc.json_read_accepted" << Keyval("text", text));
    return err;
}

// -----------------------------------------------------------------------------

// Print a JsonRecord that sets every field kind with FmtJson, read the text back with
// ReadJsonMaybe, and check that the copy holds the values and prints the same text.
// 1. Fill scalars, a nested ctype, a Tary of scalars, a Tary of ctypes and both Inlary kinds.
// 2. Print it and read the text into a new row; check that the read succeeds.
// 3. Check the values, then check that the new row prints the same text.
void atf_amc::amctest_JsonReadRoundTrip() {
    atf_amc::JsonRecord out;
    out.count = 3;
    out.flag = true;
    out.label = "a \"quoted\" label";
    out.item.id = -5;
    out.item.name = "inner";
    num_Alloc(out) = -1;
    num_Alloc(out) = 2;
    atf_amc::JsonItem &elem = items_Alloc(out);
    elem.id = 9;
    elem.name = "elem";
    pair_Getary(out)[0] = 10;
    pair_Getary(out)[1] = 11;
    small_Alloc(out) = 4;
    tempstr text(lib_json::JsonSerializeDelete(*atf_amc::JsonRecord_FmtJson(out, NULL)));

    atf_amc::JsonRecord in;
    vrfy_(ReadRecordJson(in, text));
    vrfyeq_(in.count, 3u);
    vrfy_(in.flag);
    vrfyeq_(in.label, out.label);
    vrfyeq_(in.item.id, -5);
    vrfyeq_(in.item.name, "inner");
    vrfyeq_(num_N(in), 2);
    vrfyeq_(num_qFind(in, 0), -1);
    vrfyeq_(num_qFind(in, 1), 2);
    vrfyeq_(items_N(in), 1);
    vrfyeq_(items_qFind(in, 0).id, 9);
    vrfyeq_(items_qFind(in, 0).name, "elem");
    vrfyeq_(pair_qFind(in, 1), 11);
    vrfyeq_(small_N(in), 1);
    vrfyeq_(small_qFind(in, 0), 4);
    vrfyeq_(lib_json::JsonSerializeDelete(*atf_amc::JsonRecord_FmtJson(in, NULL)), text);
}

// -----------------------------------------------------------------------------

// Read an object that omits most members, holds a null and a member the ctype does not
// declare, and check that each absent field keeps its default and its presence bit.
// 1. Read {"label":"x","flag":null,"other":[1]}; check that the read succeeds.
// 2. Check that count keeps its default 7 and num stays empty.
// 3. Check that only label is present.
void atf_amc::amctest_JsonReadAbsent() {
    atf_amc::JsonRecord in;
    vrfy_(ReadRecordJson(in, "{\"label\":\"x\",\"flag\":null,\"other\":[1]}"));
    vrfyeq_(in.count, 7u);
    vrfyeq_(in.label, "x");
    vrfy_(!in.flag);
    vrfyeq_(num_N(in), 0);
    vrfy_(label_PresentQ(in));
    vrfy_(!count_PresentQ(in));
    vrfy_(!flag_PresentQ(in));
    vrfy_(!item_PresentQ(in));
}

// -----------------------------------------------------------------------------

// Read members of the wrong JSON type and values a read refuses, and check that each
// read fails and names the reason and the field.
// 1. Check a root that is no object.
// 2. Check an object and an array for a scalar, and a text the scalar read refuses.
// 3. Check a scalar for an array, an object for an array element, and a string for a ctype.
// 4. Check one element more than each Inlary holds.
void atf_amc::amctest_JsonReadWrongType() {
    vrfy_(algo::FindStr(ReadRecordJsonErr("[1]"), "JSON object expected") != -1);
    tempstr err(ReadRecordJsonErr("{\"count\":{}}"));
    vrfy_(algo::FindStr(err, "JSON scalar expected") != -1);
    vrfy_(algo::FindStr(err, "field:count") != -1);
    vrfy_(algo::FindStr(ReadRecordJsonErr("{\"label\":[\"x\"]}"), "field:label") != -1);
    vrfy_(algo::FindStr(ReadRecordJsonErr("{\"count\":\"abc\"}"), "field:count") != -1);
    err = ReadRecordJsonErr("{\"num\":5}");
    vrfy_(algo::FindStr(err, "JSON array expected") != -1);
    vrfy_(algo::FindStr(err, "field:num") != -1);
    vrfy_(algo::FindStr(ReadRecordJsonErr("{\"num\":[{}]}"), "field:num") != -1);
    err = ReadRecordJsonErr("{\"item\":\"x\"}");
    vrfy_(algo::FindStr(err, "JSON object expected") != -1);
    vrfy_(algo::FindStr(err, "field:item") != -1);
    vrfy_(algo::FindStr(ReadRecordJsonErr("{\"items\":[{\"id\":\"q\"}]}"), "field:items") != -1);
    vrfy_(algo::FindStr(ReadRecordJsonErr("{\"small\":[1,2,3]}"), "too many array elements") != -1);
    vrfy_(algo::FindStr(ReadRecordJsonErr("{\"pair\":[1,2,3]}"), "too many array elements") != -1);
}

// -----------------------------------------------------------------------------

// Read an array member into a row that holds elements, and check that the JSON array
// replaces them.
// 1. Read {"num":[1]}, then {"num":[2,3]} into the same row.
// 2. Check that num holds 2 and 3.
void atf_amc::amctest_JsonReadReplace() {
    atf_amc::JsonRecord in;
    vrfy_(ReadRecordJson(in, "{\"num\":[1]}"));
    vrfy_(ReadRecordJson(in, "{\"num\":[2,3]}"));
    vrfyeq_(num_N(in), 2);
    vrfyeq_(num_qFind(in, 0), 2);
    vrfyeq_(num_qFind(in, 1), 3);
}

// -----------------------------------------------------------------------------

// Print and read JsonWrap, a ctype with one field and printfmt:Raw, whose JSON node is the field's
// array itself, and check that an object is refused.
// 1. Print a JsonWrap holding 1 and 2; check the text is [1,2].
// 2. Read the text back; check the elements.
// 3. Read {"num":[1]}; check that the read fails.
void atf_amc::amctest_JsonReadWrap() {
    atf_amc::JsonWrap out;
    num_Alloc(out) = 1;
    num_Alloc(out) = 2;
    tempstr text(lib_json::JsonSerializeDelete(*atf_amc::JsonWrap_FmtJson(out, NULL)));
    vrfyeq_(text, "[1,2]");
    lib_json::FParser parser;
    vrfy_(lib_json::JsonParse(parser, text) && lib_json::JsonParse(parser, ""));
    atf_amc::JsonWrap in;
    vrfy_(atf_amc::JsonWrap_ReadJsonMaybe(in, *parser.root_node));
    vrfyeq_(num_N(in), 2);
    vrfyeq_(num_qFind(in, 1), 2);
    lib_json::FParser parser2;
    vrfy_(lib_json::JsonParse(parser2, "{\"num\":[1]}") && lib_json::JsonParse(parser2, ""));
    atf_amc::JsonWrap in2;
    vrfy_(!atf_amc::JsonWrap_ReadJsonMaybe(in2, *parser2.root_node));
    (void)algo_lib::DetachBadTags();
}

// -----------------------------------------------------------------------------

// Print and read JsonOne, a one-field ctype whose Json cfmt has printfmt:Auto, and
// check that its JSON node is an object, never the field's value.
// 1. Print a JsonOne holding 5; check the text is {"id":5}.
// 2. Read the text back; check the field.
// 3. Read the bare value 5; check that the read fails.
void atf_amc::amctest_JsonReadOne() {
    atf_amc::JsonOne out;
    out.id = 5;
    tempstr text(lib_json::JsonSerializeDelete(*atf_amc::JsonOne_FmtJson(out, NULL)));
    vrfyeq_(text, "{\"id\":5}");
    lib_json::FParser parser;
    vrfy_(lib_json::JsonParse(parser, text) && lib_json::JsonParse(parser, ""));
    atf_amc::JsonOne in;
    vrfy_(atf_amc::JsonOne_ReadJsonMaybe(in, *parser.root_node));
    vrfyeq_(in.id, 5);
    lib_json::FParser parser2;
    vrfy_(lib_json::JsonParse(parser2, "5") && lib_json::JsonParse(parser2, ""));
    atf_amc::JsonOne in2;
    vrfy_(!atf_amc::JsonOne_ReadJsonMaybe(in2, *parser2.root_node));
    vrfy_(algo::FindStr(algo_lib::DetachBadTags(), "JSON object expected") != -1);
}
