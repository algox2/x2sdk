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
// Target: sandbox (exe) -- Make, reset, run and delete sandboxes: scratch copies of the checkout under temp/sandbox/
// Exceptions: yes
// Header: include/sandbox.h
//

#include "include/gen/sandbox_gen.h"
#include "include/gen/sandbox_gen.inl.h"

namespace sandbox { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/sandbox/sandbox.cpp
    //

    // Select sandboxes by the name regex and perform the requested actions on each; -list prints
    // the surviving state, and is the action of a run that names none.  A name no sandbox holds makes an unregistered sandbox for an action
    // inside it.  -del acts on one sandbox named exactly, and a run with no name deletes nothing; a
    // pattern prints a single-sandbox -del per sandbox, which | bash runs, and deletes nothing itself.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:sandbox
}
