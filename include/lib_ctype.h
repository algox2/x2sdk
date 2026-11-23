// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2023 Astra
// Copyright (C) 2017-2019 NYSE | Intercontinental Exchange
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
// Target: lib_ctype (lib) -- Helpful library for reading/writing ctypes as text tuples
// Exceptions: yes
// Header: include/lib_ctype.h
//

#include "include/algo.h"
#include "include/gen/lib_ctype_gen.h"
#include "include/gen/lib_ctype_gen.inl.h"

namespace lib_ctype { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib/lib_ctype.cpp
    //

    // Find ctype from ctype name
    // Supports ctype and ssimfile lookups.
    lib_ctype::FCtype *TagToCtype(strptr name);

    // Find ctype from tuple type tag.
    // Supports ctype and ssimfile lookups.
    lib_ctype::FCtype *TagToCtype(algo::Tuple &tuple);

    // Check if specified attribute matches the default value for the field.
    bool EqualDefaultQ(algo::Attr *attr, lib_ctype::FField &field);

    // Print attributes of TUPLE, of ctype CTYPE, to TEXT in normalized field order,
    // respecting Base.  With SKIP_DFLT, omit fields that match their default.
    // Varlen fields and nested tuples are handled, the latter recursively.
    void PrintTupleAttrs(cstring& text, algo::Tuple &tuple, lib_ctype::FCtype &ctype, bool skip_dflt);

    // Return the tuple STR in normal form for the ctype its tag names, as a table's
    // ssimfile or as a ctype; empty when STR is no tuple or its tag names no ctype.
    // The normal form keeps the tag, prints the attributes that are fields of the
    // ctype in field order, and drops the rest; Tuple-format fields recurse.  With
    // SKIP_DFLT, fields equal to their default are dropped too.
    tempstr NormalizeSsimTuple(strptr str, bool skip_dflt);

    // Retrieve base type for the given ctype
    lib_ctype::FCtype *Basetype(lib_ctype::FCtype &ctype);

    // Find field NAME in CTYPE, scanning base fields.  A dot-suffix is skipped first:
    // attr "abc.4" is looked up as "abc" (used for Varlen fields).
    lib_ctype::FField *FindField(lib_ctype::FCtype &ctype, strptr name);

    // Check if field is printed as tuple -- i.e. requires recursive parsing
    bool TupleFieldQ(lib_ctype::FField &field);

    // True if the attribute is a tuple.  Like TupleFieldQ, but false for empty Opt fields.
    bool TupleAttrQ(lib_ctype::FField &field, strptr val);

    // Prepare main schema
    void Init();

    // Find fconst from field and ssim attr value.
    lib_ctype::FFconst *FindFconst(lib_ctype::FField *field, cstring& attr_value);

    // Match Tuple EXPECT against RESULT; EXPECT must be a subset of RESULT.  The
    // match distance and other results go to MATCH; the search exits early past
    // match.maxdist.
    void Match_Tuple(lib_ctype::Match &match, Tuple &expect, Tuple &result);

    // Remove from the tuple in STR the fields listed in dmmeta.unstablefld, print it
    // back and return it.
    tempstr StabilizeSsimTuple(strptr str);

    // Same as tuple version of FillReplscope, but also parses the tuple from STR
    void FillReplscope(algo_lib::Replscope &R, strptr str);

    // Fill Replscope R with the attribute values of TUPLE, substrings included, for
    // $-substitution.  For dev.targdep targdep:a.b comment:"blah" it holds
    // $targdep, $target, $parent and $comment.
    void FillReplscope(algo_lib::Replscope &R, algo::Tuple &tuple);
}
