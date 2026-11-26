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
// Target: atf_comp (exe) -- Component test runner: spawn processes and diff the log against a reference
// Exceptions: yes
// Source: cpp/atf_comp/bash2html.cpp
//

#include "include/algo.h"
#include "include/atf_comp.h"

// -----------------------------------------------------------------------------

// Convert a line holding a lone ESC before an img tag, and check that the tag
// comes out escaped as text.
// 1. Pipe the line through bash2html; keep the one body line of the page.
// 2. Check that the body reads `ESC &lt;img`, with no live tag.
void atf_comp::comptest_bash2html_Escape() {
    atf_comp::ProcStart("printf 'a\\033<img src=x onerror=alert(1)>\\n' | $bindir/bash2html | sed -n 2p");
}
