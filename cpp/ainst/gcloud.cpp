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
// Source: cpp/ainst/gcloud.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Install the Google Cloud command line, whose Application Default Credentials
// let a person's tools sign in to Google as that person.  The release is a tarball of
// one directory that bundles its own Python, installed whole under /usr/local
// with gcloud linked onto the path.
void ainst::extpkg_gcloud(ainst::FExtpkg &extpkg) {
    AddStage(extpkg,tempstr()<<"dir=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"tgz")<<")/google-cloud-sdk");
    AddStage(extpkg,"rm -rf \"$(ainst_root /usr/local/google-cloud-sdk)\"");
    AddStage(extpkg,"ainst_mkdir /usr/local/bin");
    AddStage(extpkg,"cp -R \"$dir\" \"$(ainst_root /usr/local/)\"");
    AddStage(extpkg,"chmod -R a+rX \"$(ainst_root /usr/local/google-cloud-sdk)\"");
    AddStage(extpkg,"ln -sfn /usr/local/google-cloud-sdk/bin/gcloud \"$(ainst_root /usr/local/bin/gcloud)\"");
}
