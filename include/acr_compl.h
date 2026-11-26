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
// Target: acr_compl (exe) -- ACR shell auto-complete for all targets
// Exceptions: NO
// Header: include/acr_compl.h
//

#include "include/algo.h"
#include "include/gen/acr_compl_gen.h"
#include "include/gen/acr_compl_gen.inl.h"

namespace acr_compl { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/acr_compl/main.cpp
    //

    // adapted from cpp/amc/global.cpp
    tempstr GetCmdArgType(acr_compl::FField& field);

    // adapted from cpp/amc/global.cpp
    bool CmdArgValueRequiredQ(acr_compl::FField &field);

    // adapted from cpp/amc/global.cpp
    bool CmdArgRequiredQ(acr_compl::FField &field);

    // adapted from cpp/amc/global.cpp
    acr_compl::FField *GetEnumField(acr_compl::FField &field);
    acr_compl::FCompletion &AddFieldToCompletion(acr_compl::FField &field, acr_compl_BadnessEnum badness);

    // mark as seen field and linked alias or base field
    void MarkSeen(acr_compl::FField &field);

    // whether the field is eligible to be proposed, e.g. not already seen
    bool EligibleQ(acr_compl::FField &field);
    bool CumulativeQ(acr_compl::FField &field);

    // Whether the completion is unique at the lowest badness: compare the badnesses of the
    // first two heap elements.
    bool UniqueCompletionQ();

    // Read source data for completions from file FNAME into global table _db.complsource
    void LoadComplsource(strptr fname);

    // Create completion entries for string VALUE, a piece of a key for type CTYPE.
    void Main_Line_Ctype(acr_compl::FCtype *ctype, strptr value, strptr compl_prefix, bool exact);
    void Main_Line_Ctype(acr_compl::FCtype *ctype, strptr value, strptr compl_prefix);

    // Insert-mode completion for composite-pkey flags annotated via dmmeta.finsertwhen: offer
    // values for the component at the cursor.  Handles 2-component pkeys; return true if any
    // candidate was emitted.
    bool Main_Line_Insert(acr_compl::FField *cur_field, strptr value, strptr compl_prefix);

    // process ACR query attribute
    void Main_Line_Acr(acr_compl::FField *, strptr value, cstring &compl_prefix);

    // Complete the command line -line at the cursor -point and print the candidates.
    // An option's value completes from one of five sources: three that the schema names
    // (the ssimfile of its arg ctype, the fconsts of its enum, the directory of its
    // dmmeta.fcompldir row) and two in code (a bool completes to Y and N, and
    // command.acr.query completes to ssimfile names, then to their keys).
    void Main_Line();
    void LoadCmds();

    // Generate a script to install completion handler
    void Main_Install(strptr prog);

    // Check command line validity: call Main_Line in -check mode and report any error
    // from _db.parse_error.
    void Main_Check();

    // Batch mode: read acr_compl.checkreq rows from stdin and emit acr_compl.checkerr rows for
    // failures only, echoing the id.  A row that fails to parse fails the run via stderr.
    void Main_CheckBatch();

    // main routine
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:acr_compl

    // -------------------------------------------------------------------
    // cpp/acr_compl/shell.cpp
    //

    // Parse _db.line into args in _db.word, more accurately than COMP_WORD.  Remove redirects
    // ([n]<word, [n]>word, >>word, &>word, <<word, n>&word and the like) only after a space state.
    bool Main_SplitLineToArgv();

    // Perform single and double quote shell expansion.  QTYPE is the quote type active at the
    // end of the input; QPOINT is where that quote starts in the ___output___ string.
    tempstr Main_ShellExpand(strptr in, acr_compl::Shellqtype *qtype, i32 *qpoint);

    // properly escape the character for: 1) readline, 2) bash
    void char_PrintEscBash(char c, cstring &out, acr_compl_ShellqtypeEnum type);
    void strptr_PrintEscBash(strptr str, cstring &out, acr_compl_ShellqtypeEnum type);
}
