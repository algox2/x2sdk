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
// Target: sv2ssim (exe) -- sv2ssim - Separated Value file processor
// Exceptions: yes
// Header: include/sv2ssim.h
//

#include "include/algo.h"
#include "include/gen/sv2ssim_gen.h"
#include "include/gen/sv2ssim_gen.inl.h"

namespace sv2ssim { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/sv2ssim.cpp
    //

    // Add a new field with name NAME
    // The name of the field is stripped of all non-identifier characters
    // Field is indexed and added to the selected set (zd_selfield) if it matches _db.cmdline.field regx
    void AllocField(strptr name);

    // Convert LINE into token array _db.linetok.  With a headerline, drop fields beyond it;
    // without one, create fields on the fly.
    void TokenizeLine(strptr line);

    // Create FIELD records out of current tokens
    void CreateFields();

    // Update FIELD records based on current tokens
    void UpdateFields();

    // Pick types for each field and print ctype definition
    void OutputSchema();
    void ValidateCmdline();

    // Print the current tuple in the output format.  With -outseparator, "," gives csv; any other
    // separator is stripped from each token before printing.
    tempstr CurlineToString();
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:sv2ssim
}
