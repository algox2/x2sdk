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
// Target: lib_llp (lib) -- The llp file: a tool asks its reqs there, a harness answers them, checked
// Exceptions: yes
// Source: cpp/lib_llp/lib_llp.cpp
//
// The checks every harness of the llp file (txt/protocol/llp/README.md) runs
// on an answer before it writes it: the schema of the req and the secrets of
// dev.cred (CheckAnswer), the sentence that asks a model for JSON that
// follows a schema (AddSchema), and the one more ask of a model whose answer
// broke the schema (RetryQ, AskText).  The errors name the check that failed, never
// a secret.  Every harness reads a req's model, a model spec, with one syntax
// (SplitModelSpec).  file.cpp reads and writes the file itself.

#include "include/algo.h"
#include "include/lib_llp.h"
#include "include/lib_json.h"

// The deepest nesting of a schema the check walks
static const int MAX_SCHEMA_DEPTH = 32;

// Split SPEC, a model spec <model>[.<level>] (opus55.4), into MODEL, an
// lltdb.model id or short name, and LEVEL, the digits after its last dot, an
// lltdb.effort level; LEVEL is empty when the spec ends in no dot and digits.
// The caller resolves both against its tables, so llt, lltui and every tool
// that passes a spec on read one syntax.
void lib_llp::SplitModelSpec(strptr spec, strptr &model, strptr &level) {
    algo::i32_Range dot = algo::ch_FindLast(spec, '.');
    strptr tail(dot.beg < dot.end ? algo::RestFrom(spec, dot.end) : strptr());
    bool digits = ch_N(tail) > 0;
    for (int i = 0; i < ch_N(tail); i++) {
        digits = digits && algo_lib::DigitCharQ(tail[i]);
    }
    model = digits ? ch_FirstN(spec, dot.beg) : spec;
    level = digits ? tail : strptr();
}

// Return TEXT with a sentence asking for JSON that follows SCHEMA after it,
// or TEXT itself when SCHEMA is empty.
tempstr lib_llp::AddSchema(strptr text, strptr schema) {
    tempstr ret(text);
    if (schema != "") {
        ret << "\n\nAnswer with one JSON value that follows this JSON schema, and nothing else:\n" << schema;
    }
    return ret;
}

// Return the text a harness sends a model for a to:model req with TEXT and
// SCHEMA (AddSchema), after the line naming RESP, the error of its last
// answer, when the harness asks the req again (an open req whose resp holds
// the error, RetryQ); a req on its first ask has an empty RESP.
tempstr lib_llp::AskText(strptr text, strptr schema, strptr resp) {
    tempstr ret;
    if (resp != "") {
        ret << "Your last answer to the question below failed its check: " << resp << "\nAnswer the question again, whole.\n\n";
    }
    ret << AddSchema(text, schema);
    return ret;
}

// True when a harness asks a req to TO, whose resp holds RESP, once more after
// its answer failed with ERR, instead of filling it err: a to:model req whose
// answer broke its schema (lib_llp.schema) on its first ask (RESP empty).  The
// harness writes the req open with ERR as its resp, which AskText sends.
bool lib_llp::RetryQ(strptr to, strptr resp, strptr err) {
    return to == "model" && resp == "" && algo::Pathcomp(err, " LL") == "lib_llp.schema";
}

// Check that the JSON value NODE follows the JSON schema SCHEMA, at nesting
// DEPTH: its type, the keys an object requires, the schema of each property
// and each item, and the values an enum lists.  Return true when it does;
// else append to ERR where it does not, WHERE naming the value.  A keyword of
// another name constrains nothing here.  A schema nested deeper than
// MAX_SCHEMA_DEPTH fails, so the walk's depth has that bound.
static bool MatchSchemaMaybe(lib_json::FNode *node, lib_json::FNode *schema, strptr where, int depth, cstring &err) {
    bool ret = depth <= MAX_SCHEMA_DEPTH;
    if (!ret) {
        err << Keyval("at", where) << Keyval("comment", "the schema nests too deep");
    }
    strptr type = lib_json::strptr_Get(schema, "type");
    lib_json_FNode_type_Enum have = lib_json::type_GetEnum(*node);
    bool is_bool = have == lib_json_FNode_type_true || have == lib_json_FNode_type_false;
    if (ret && type != "") {
        ret = (type == "object" && have == lib_json_FNode_type_object)
            || (type == "array" && have == lib_json_FNode_type_array)
            || (type == "string" && have == lib_json_FNode_type_string)
            || ((type == "number" || type == "integer") && have == lib_json_FNode_type_number)
            || (type == "boolean" && is_bool)
            || (type == "null" && have == lib_json_FNode_type_null);
        if (!ret) {
            err << Keyval("at", where) << Keyval("expect", type);
        }
    }
    lib_json::FNode *required = lib_json::node_GetArray(schema, "required");
    if (ret && required && have == lib_json_FNode_type_object) {
        ind_beg(lib_json::node_c_child_curs, key, *required) if (ret && !lib_json::FindMapValue(node, key.value)) {
            ret = false;
            err << Keyval("at", where) << Keyval("missing", key.value);
        }ind_end;
    }
    lib_json::FNode *properties = lib_json::node_Find(schema, "properties");
    if (ret && properties && have == lib_json_FNode_type_object) {
        ind_beg(lib_json::node_c_child_curs, field, *properties) {
            lib_json::FNode *value = lib_json::FindMapValue(node, field.value);
            lib_json::FNode *sub = lib_json::c_child_Find(field, 0);
            if (ret && value && sub) {
                ret = MatchSchemaMaybe(value, sub, tempstr() << where << "." << field.value, depth + 1, err);
            }
        }ind_end;
    }
    lib_json::FNode *items = lib_json::node_Find(schema, "items");
    if (ret && items && have == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, item, *node) if (ret) {
            ret = MatchSchemaMaybe(&item, items, tempstr() << where << "[" << ind_curs(item).index << "]", depth + 1, err);
        }ind_end;
    }
    lib_json::FNode *values = lib_json::node_GetArray(schema, "enum");
    if (ret && values) {
        bool found = false;
        ind_beg(lib_json::node_c_child_curs, value, *values) {
            found = found || (value.value == node->value && lib_json::type_GetEnum(value) == have);
        }ind_end;
        ret = found;
        if (!ret) {
            err << Keyval("at", where) << Keyval("comment", "a value the enum does not list");
        }
    }
    return ret;
}

// Check ANSWER, the answer to a request with SCHEMA (empty for none), and
// return the error, a tuple, or empty when it passes.  An answer to a
// request with a schema must parse as JSON that follows it, and becomes the
// JSON text alone: a reply that fences its JSON in ``` lines loses the
// fence.  No answer may hold the value of a variable a dev.cred row names;
// the error names the variable, never the value.
tempstr lib_llp::CheckAnswer(strptr schema, cstring &answer) {
    tempstr err;
    if (schema != "") {
        tempstr text(algo::Trimmed(answer));
        strptr json = text;
        if (algo::StartsWithQ(text, "```") && algo::EndsWithQ(text, "```") && algo::FindChar(text, '\n') >= 0) {
            strptr inner = algo::RestFrom(json, algo::FindChar(text, '\n') + 1);
            json = algo::Trimmed(algo::FirstN(inner, ch_N(inner) - 3));
        }
        lib_json::FParser want;
        lib_json::JsonParse(want, schema);
        lib_json::JsonParse(want, "");
        lib_json::FParser have;
        lib_json::JsonParse(have, json);
        lib_json::JsonParse(have, "");
        tempstr where("lib_llp.schema");
        if (!want.root_node) {
            err << "lib_llp.schema" << Keyval("schema", schema) << Keyval("comment", "the request's schema does not parse");
        } else if (!have.root_node) {
            err << "lib_llp.schema" << Keyval("comment", "the answer does not parse as JSON");
        } else if (!MatchSchemaMaybe(have.root_node, want.root_node, "$", 0, where)) {
            err << where;
        } else {
            answer = tempstr(json);
        }
    }
    ind_beg(lib_llp::_db_cred_curs, cred, lib_llp::_db) if (err == "") {
        const char *value = getenv(algo::Zeroterm(tempstr() << cred.envvar));
        if (value && *value && algo::FindStr(answer, value) >= 0) {
            err << "lib_llp.secret" << Keyval("envvar", cred.envvar) << Keyval("comment", "the answer holds the value of this variable");
        }
    }ind_end;
    return err;
}
