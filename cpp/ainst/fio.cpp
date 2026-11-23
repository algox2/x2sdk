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
// Source: cpp/ainst/fio.cpp
//

#include "include/algo.h"
#include "include/ainst.h"


// -----------------------------------------------------------------------------

// Install fio, built from the release dev.extpkgver pins, and keep its configured
// source tree at $PREFIX/src/fio.  SPDK's fio plugin compiles against fio's source, and
// fio refuses a plugin whose ioengine interface version differs from its own.  So the
// spdk package builds its plugin against this tree, and an image installs fio before
// spdk.  Copy the tree after configure, which writes the config-host.h the plugin
// includes, and before make, so it holds no object files.
void ainst::extpkg_fio(ainst::FExtpkg &extpkg) {
    AddStage(extpkg,tempstr()<<"dir=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"src")<<")/fio-fio-"<<GetExtpkgVersion(extpkg));
    AddStage(extpkg,"(cd \"$dir\" && ./configure --prefix=\"$PREFIX\")");
    AddStage(extpkg,"rm -rf \"$(ainst_root \"$PREFIX/src/fio\")\"");
    AddStage(extpkg,"cp -R \"$dir\" \"$(ainst_root \"$PREFIX/src/fio\")\"");
    AddStage(extpkg,"(cd \"$dir\" && make -j\"$(ainst_nproc)\" && make install DESTDIR=\"$ROOT\" mandir=\"$PREFIX/share/man\")");
}
