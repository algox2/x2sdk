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
// Header: include/lib_avro.h
//

#include "include/gen/lib_avro_gen.h"
#include "include/gen/lib_avro_gen.inl.h"

namespace lib_avro { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_avro/lib_avro.cpp
    //

    // Parse JSON, an Avro schema, into the schema named NAME and return it.  A schema
    // already loaded under NAME is returned as is, since a name identifies one text.  A
    // non-schema text returns NULL, loads nothing and leaves the reason in ERR.
    lib_avro::FSchema *SchemaLoad(algo::strptr name, algo::strptr json, algo::cstring &err);

    // Look up PATH, field names and item keys joined by dots, in BODY, the Avro binary of
    // a value of SCHEMA's root type, and return what the walk found.  On found, VALUE holds
    // the value the path ends at: a null, a scalar, or only the kind of a compound.  A
    // union is read through to the branch the body took, so a path into another branch is
    // missing.  An empty PATH names the whole body.  The walk returns unparsed when the
    // body ends early or breaks the schema: a branch index out of range, an int outside
    // 32 bits, an enum index past the symbols.  Its cost is linear in the body, whatever
    // item count a block claims.
    lib_avro::Find LookupField(lib_avro::FSchema &schema, algo::memptr body, algo::strptr path, lib_avro::Value &value);

    // Write to OUT the text a schema is stored and hashed as: JSON with no whitespace
    // between tokens, members in written order, so a pretty and a one-line schema share
    // one text and one id.  Return whether JSON parses.
    bool GetCanonText(algo::strptr json, algo::cstring &out);

    // Encode JSON NODE as a value of SCHEMA's root type, in Avro binary, onto the end of
    // OUT, and return whether it encodes; on failure ERR holds the reason and OUT is
    // unchanged.  The JSON is read as a person writes it: a record is an object of its
    // fields, a union takes the first branch the JSON type fits, an enum is its symbol,
    // bytes and fixed are strings, and an omitted record field is a null.  The walk keeps
    // its stack on FDb.encframe, so nesting costs heap, never C++ stack.
    bool EncodeJson(lib_avro::FSchema &schema, lib_json::FNode *node, algo::ByteAry &out, algo::cstring &err);
}
