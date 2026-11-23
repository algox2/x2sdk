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
// Target: samp_exch (exe) -- Sample X2 exchange: fan-in order entry, a hot-hot matcher pair and a trade tape
// Exceptions: yes
// Header: include/samp_exch.h
//

#include "include/gen/samp_exch_gen.h"
#include "include/gen/samp_exch_gen.inl.h"

namespace samp_exch { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_exch/samp_exch.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:samp_exch

    // -------------------------------------------------------------------
    // cpp/samp_exch/sim.cpp
    //

    // Start the simulator: list -nsymbol symbols and the users for the matcher, which drops an
    // order whose symbol or user it was never given, then schedule the first order.  Symbol
    // SYM<i> is anchored at 10 + 15i.  A matcher that knows a symbol or user ignores the second
    // listing, so the simulator can start against a seeded book.
    void StartSim();
}
