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
// Target: samp_pcapjoin (exe) -- Sample reader: joins two hosts' pcap captures into one record per request
// Exceptions: yes
// Header: include/samp_pcapjoin.h
//

#include "include/lib_snf.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"
#include "include/gen/samp_pcapjoin_gen.h"
#include "include/gen/samp_pcapjoin_gen.inl.h"

namespace samp_pcapjoin { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_pcapjoin/samp_pcapjoin.cpp
    //

    // Join the client capture -a and the gateway capture -b into one record per request.  With
    // -proc they are x2.FileBlock streams joined into -out; without it they are pcap files.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:samp_pcapjoin
}
