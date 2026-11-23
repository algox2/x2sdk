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
// Target: samp_agg (exe) -- Sample windowing userproc: counts clicks per page per window, resumes from a checkpoint
// Exceptions: yes
// Header: include/samp_agg.h
//

#include "include/gen/samp_agg_gen.h"
#include "include/gen/samp_agg_gen.inl.h"

namespace samp_agg { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_agg/samp_agg.cpp
    //

    // Userproc entry point: create the aggregation from the command line, declare the reader's
    // streams, bring up the native-api client, and let MainLoop drive the sequence until killed.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:samp_agg
}
