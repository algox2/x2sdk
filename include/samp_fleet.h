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
// Target: samp_fleet (exe) -- Sample fleet telemetry: MQTT in; Kafka, Redis, Postgres and NATS out of one stream
// Exceptions: yes
// Header: include/samp_fleet.h
//

#include "include/gen/samp_fleet_gen.h"
#include "include/gen/samp_fleet_gen.inl.h"

namespace samp_fleet { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_fleet/samp_fleet.cpp
    //

    // Entry point: stop, start and simulate in that order, as the options ask.  A -start with
    // -fg stays up until stdin ends and stops the fleet on the way out; a start whose setup
    // failed says nothing is ready and stops at once.  Every client this process runs is pointed
    // at the fleet's instance through X2INITDIR, whatever the caller's shell exported.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:samp_fleet
}
