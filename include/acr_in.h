// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Target: acr_in (exe) -- ACR Input - compute set of ssimfiles or tuples used by a specific target
// Exceptions: yes
// Header: include/acr_in.h
//

#include "include/algo.h"
#include "include/gen/acr_in_gen.h"
#include "include/gen/acr_in_gen.inl.h"

namespace acr_in { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/acr_in/acr_in.cpp
    //

    // Find or create an nsssimfile entry, ns/ssimfile, the finput relation between ns and
    // ssimfile.
    acr_in::FNsssimfile &ind_nsssimfile_GetOrCreate(algo::strptr ns, algo::strptr ssimfile);

    // True for a reverse lookup of namespaces by ssimfile, false for a forward lookup of
    // ssimfiles by namespace.
    bool ReverseLookupQ();

    // Return the base type of CTYPE, the ctype of the ssimfile it is loaded from,
    // which its Base field names; a ctype with no Base field is its own base type.
    acr_in::FCtype *GetBasetype(acr_in::FCtype &ctype);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:acr_in

    // -------------------------------------------------------------------
    // cpp/acr_in/data.cpp
    //

    // Return the value of FIELD in TUPLE, a row of FIELD's ctype.  A field that a
    // substring derives is computed from its source attribute.
    tempstr EvalAttr(algo::Tuple &tuple, acr_in::FField &field);

    // Create table acr_in::_db.tuple with all tuples to print for this run.
    void Main_Data();

    // -------------------------------------------------------------------
    // cpp/acr_in/standalone.cpp
    //

    // Print the schema rows that a reader of this run's output needs, so the output
    // written to a directory serves acr_in and acr as both -in and -schema, and
    // withdraw the rows of the schema tables from the data this run prints.
    //
    // The tables keyed by their own rows come from acr_in's tables: the selected
    // namespaces and targets and the dependencies among them, the marked ctypes and
    // fields, the ssimfiles of the visited ctypes and the dispatch signatures of the
    // selected namespaces.  The schema tables keyed by another table's row, such as
    // the input fields and the substrings, are copied from the -schema directory,
    // when acr or acr_in reads them or a selected program does.
    void Main_Standalone();
}
