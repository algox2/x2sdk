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
// Source: cpp/ainst/runsc.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------
// Install gVisor's runsc under /opt/gvisor/<version> from the pinned release tarball,
// with the gvisor-bin directory this release keeps beside the binary (runsc finds its
// helpers there), point /opt/gvisor/current at it, and link runsc into $PREFIX/bin.
// Sandbox hosts run it as root with cgroups.
void ainst::extpkg_runsc(ainst::FExtpkg &extpkg) {
    tempstr dir(tempstr()<<"/opt/gvisor/"<<GetExtpkgVersion(extpkg));
    AddStage(extpkg,tempstr()<<"src=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"tbz")<<")");
    AddStage(extpkg,"ainst_mkdir /opt/gvisor");
    AddStage(extpkg,tempstr()<<"rm -rf \"$(ainst_root "<<dir<<")\"");
    AddStage(extpkg,tempstr()<<"ainst_mkdir "<<dir);
    AddStage(extpkg,tempstr()<<"cp -R \"$src/runsc\" \"$src/gvisor-bin\" \"$(ainst_root "<<dir<<")/\"");
    AddStage(extpkg,tempstr()<<"chmod -R a+rX \"$(ainst_root "<<dir<<")\"");
    AddStage(extpkg,tempstr()<<"ln -sfn "<<dir<<" \"$(ainst_root /opt/gvisor/current)\"");
    AddStage(extpkg,"ainst_mkdir \"$PREFIX/bin\"");
    AddStage(extpkg,"ln -sfn /opt/gvisor/current/runsc \"$(ainst_root \"$PREFIX/bin/runsc\")\"");
}
