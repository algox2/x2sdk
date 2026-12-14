// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Target: jkv (exe) -- JSON <-> key-value mapping tool
// Exceptions: yes
// Header: include/jkv.h
//

#include "include/gen/jkv_gen.h"
#include "include/gen/jkv_gen.inl.h"

namespace jkv { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/jkv/jkv.cpp
    //

    // Append to OUT the key-value lines of NODE, each path starting with PREFIX.
    // A string that HeredocQ accepts prints as a heredoc: PREFIX:<<DELIM on one
    // line, the string as it is, and DELIM on a line of its own.  The lines
    // between the first and the last, joined with newlines, are the string, so a
    // string that ends in a newline prints an empty line before DELIM.  The output reads
    // back to the same document when its top level is an object; a top-level array prints
    // paths that start with '-', which ApplyKv reads as relative to the previous key.
    void PrintKv(lib_json::FNode &node, algo::strptr prefix, cstring &out);

    // Store the value that VAL parsed under NODE at the path KEY, making the
    // objects, fields and array elements the path names.  A path is a run of
    // segments: .NAME or a NAME at the start names an object field, and -INDEX an
    // array element.  A NAME that starts with a double quote is a json string up
    // to its closing quote, so it may hold any character; a bare NAME ends at the
    // next . or -.  The value is a scalar, {} or [], so its type and text are
    // copied, and VAL keeps its node, which it frees even when a bad KEY is
    // refused.
    void SetPath(lib_json::FNode *node, algo::strptr key, lib_json::FParser &val);

    // Apply the key-value KV to NODE.  The value follows the first colon outside a quoted
    // field name: a string after "::", and json otherwise, which never starts with ':' or
    // '<'; so the two characters after the key tell the forms apart, ":<<" opening the
    // heredoc that ApplyKvText reads.  A key that starts with '.' or '-' extends the previous
    // key, and an empty key names the next array element.  Refuse a quoted field name that
    // no double quote closes, and a value that is not json (jkv.badval), which includes the
    // empty value of a KV with no colon: a dropped key-value would read as success.
    void ApplyKv(lib_json::FNode &node, algo::strptr kv);

    // Apply to NODE every key-value of TEXT, one per line, as ApplyKv does.  A
    // line KEY:<<DELIM opens a heredoc: the lines after it up to a line equal to
    // DELIM, joined with newlines, are the string KEY takes.  An empty line outside
    // a heredoc holds no key-value and is skipped.  A heredoc that TEXT ends inside
    // of is refused.
    void ApplyKvText(lib_json::FNode &node, algo::strptr text);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:jkv
}
