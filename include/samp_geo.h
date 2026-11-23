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
// Target: samp_geo (exe) -- Sample geofence userproc: vehicle positions into a keyed change stream for Postgres and Redis
// Exceptions: yes
// Header: include/samp_geo.h
//

#include "include/gen/samp_geo_gen.h"
#include "include/gen/samp_geo_gen.inl.h"

namespace samp_geo { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_geo/samp_geo.cpp
    //

    // Userproc entry point: read the zones from the command line, declare the reader's streams,
    // bring up the native-api client, and let MainLoop drive the checkpoint sequence until killed.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:samp_geo
}
