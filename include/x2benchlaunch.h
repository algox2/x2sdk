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
// Target: x2benchlaunch (exe) -- Launcher of a bench worker's container on a bare-metal bench host
// Exceptions: yes
// Header: include/x2benchlaunch.h
//

#include "include/gen/x2benchlaunch_gen.h"
#include "include/gen/x2benchlaunch_gen.inl.h"
#include "include/lib_netio.h"

namespace x2benchlaunch { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/x2benchlaunch/x2benchlaunch.cpp
    //

    // Run the worker that -worker names in the container the -benchhost row of this release
    // describes (see the file header).  The rows come from -in: atfdb.benchhost and the x2db
    // netstack tables the release ships.  With -dry_run, print the command as
    // x2benchlaunch.cmd and return; else replace this process with it, so the ssh session's
    // stdin reaches the worker.  A missing -wname, a row the release lacks, a row naming no
    // image and a failed exec stop the run with a named error; -wname has no default, since
    // podman replaces a running container of the name it gets.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:x2benchlaunch
}
