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
// Target: ainst (exe) -- Install third-party software described by dev.extpkg
// Exceptions: yes
// Source: cpp/ainst/cosign.cpp
//

#include "include/algo.h"
#include "include/ainst.h"


// -----------------------------------------------------------------------------

// Install cosign into $PREFIX/bin from the upstream release, which publishes
// one static binary per platform.  A release host runs it to sign container
// images and files with a key in a KMS, and to verify those signatures.
void ainst::extpkg_cosign(ainst::FExtpkg &extpkg) {
    AddStage(extpkg,tempstr()<<"ainst_install 755 "<<GetExtpkgsrcVar(extpkg,"bin")<<" \"$PREFIX/bin/cosign\"");
}
