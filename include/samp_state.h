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
// Target: samp_state (exe) -- Sample stateful userproc: keeps keyed state in lib_rocksdb and checkpoints it
// Exceptions: yes
// Header: include/samp_state.h
//

#include "include/gen/samp_state_gen.h"
#include "include/gen/samp_state_gen.inl.h"

namespace samp_state { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_state/samp_state.cpp
    //

    // Userproc entry point: declare the streams and two tables, open the store in the checkpoints
    // of -statedir (or the cut's directory), and run as a checkpointing reader until stopped.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:samp_state
}
