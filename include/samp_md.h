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
// Target: samp_md (exe) -- Sample market data: a matcher's book, a keyed stream per symbol
// Exceptions: yes
// Header: include/samp_md.h
//

#include "include/gen/samp_md_gen.h"
#include "include/gen/samp_md_gen.inl.h"

namespace samp_md { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_md/samp_md.cpp
    //

    // Write the order MSG announces.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_SampMengNewOrderMsg(ams::SampMengNewOrderMsg &msg); // dmmeta.dispatch_msg:samp_md.In/ams.SampMengNewOrderMsg

    // Write trade MSG under its symbol's last trade, and what it leaves of the resting order it
    // filled.  An emptied order keeps its key and its last value until the matcher's next
    // cancel deletes it: a value of quantity zero would draw an empty order until then.
    // void In_SampMengOrderTradeMsg(ams::SampMengOrderTradeMsg &msg); // dmmeta.dispatch_msg:samp_md.In/ams.SampMengOrderTradeMsg

    // Delete the key of the order MSG cancels.
    // void In_SampMengCancelOrderMsg(ams::SampMengCancelOrderMsg &msg); // dmmeta.dispatch_msg:samp_md.In/ams.SampMengCancelOrderMsg

    // Run in the mode the options choose: with -cut, or as a template child, a checkpointing X2
    // reader declaring one output per symbol; otherwise a pipe filter.  A reader that names no
    // symbol refuses to start.
    // void Main(); // dmmeta.main:samp_md
}
