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
// Target: lib_ccsettings (lib) -- Edit the Claude Code settings file in place, keeping every other byte
// Exceptions: yes
// Header: include/lib_ccsettings.h
//

#include "include/gen/lib_ccsettings_gen.h"
#include "include/gen/lib_ccsettings_gen.inl.h"
#include "include/lib_json.h"

namespace lib_ccsettings { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_ccsettings/lib_ccsettings.cpp
    //

    // Return the offset of the one occurrence of TOKEN in TEXT, or -1 when TOKEN
    // occurs nowhere or more than once.
    int FindOnce(strptr text, strptr token);

    // Return the offset in TEXT of the first byte at or after AT that is not
    // json whitespace, or a colon when COLON is set.
    int SkipSpace(strptr text, int at, bool colon);

    // Return the offset just past the json string whose opening quote is at AT in
    // TEXT.  A backslash takes the byte after it along, so an escaped quote stays
    // inside the string.
    int SkipJsonString(strptr text, int at);

    // Return TEXT with the N bytes at AT replaced by WITH.
    tempstr SpliceText(strptr text, int at, int n, strptr with);

    // Parse TEXT as json into PARSER, and return the root node, or NULL when the
    // text is not one complete json value.
    lib_json::FNode *ParseWhole(lib_json::FParser &parser, strptr text);

    // Return the offset in TEXT, which starts with one json object, of the key KEY, a
    // quoted json string, where it is a key of that object, or -1 when the object has no
    // such key.  The walk counts the nesting of objects and arrays, passes over strings,
    // and stops where the object closes, so a key of the same name deeper inside or after
    // the object is passed over.
    int FindTopKey(strptr text, strptr key);

    // Return the command of the first hook in hooks.EVENT of the parsed settings ROOT
    // whose command holds MARKER, or an empty string when no hook does.  MARKER names
    // the hooks one tool writes (as " -snapshot -repo:" names llt's), whatever path and
    // options they name.
    strptr GetHook(lib_json::FNode *root, strptr event_name, strptr marker);

    // Return TEXT, the settings file at PATH, with a hook that runs COMMAND on
    // Claude Code's event EVENT, spliced in the way the env edit is: the group goes
    // first in hooks.EVENT, which is made when missing, as is hooks.  ASYNC marks the
    // hook async, so Claude Code goes on without waiting for it.  A hook whose
    // command holds MARKER and differs from COMMAND gets COMMAND in place of its own and
    // keeps its other fields, async among them, so the file keeps one such hook per event;
    // the same command in other events stays for their own runs.  Every other byte stays.  TEXT that
    // has the hook already is returned as it is; an edit that does not parse back
    // with the hook ends the run, leaving the file unchanged.
    tempstr AddHook(strptr text, strptr path, strptr event_name, strptr marker, strptr command, bool async);
}
