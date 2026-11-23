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
// Source: cpp/ainst/spdk.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Install the storage performance development kit, built from the release dev.extpkgver
// pins, so -update moves the clone with the version it records.  This is the one
// installation that clones instead of fetching an artifact, because spdk carries its
// dependencies as git submodules, and a github release tarball carries none of them.  The
// build dependencies (libaio-dev, libcunit1-dev, libnuma-dev, libssl-dev, uuid-dev, meson,
// python3-pyelftools) are debs of the image that names this package, as for nginx and vma.
// The clone and its build tree, two gigabytes, live in a scratch directory that goes when
// the script exits.
//
// The build includes SPDK's fio plugins, which make install places in /usr/local/lib/fio:
// spdk_nvme, the ioengine that drives a drive, and spdk_bdev.  The plugins compile against
// the fio source tree that the fio package keeps at $PREFIX/src/fio, so fio installs first,
// and the script stops with ainst.nofio when that tree is missing.  Look for the tree under
// the staging root first, where an install of both packages under one -root put it, and on
// the live system second, where an rpm of fio put it.
void ainst::extpkg_spdk(ainst::FExtpkg &extpkg) {
    AddStage(extpkg,"src=$(ainst_tmpdir)");
    AddStage(extpkg,tempstr()<<"git clone --branch v"<<GetExtpkgVersion(extpkg)<<" --depth 1 https://github.com/spdk/spdk.git \"$src/spdk\"");
    AddStage(extpkg,"(cd \"$src/spdk\" && git submodule update --init)");
    AddStage(extpkg,"fio_src=\"$ROOT$PREFIX/src/fio\"");
    AddStage(extpkg,"[ -f \"$fio_src/fio.h\" ] || fio_src=\"$PREFIX/src/fio\"");
    AddStage(extpkg,"[ -f \"$fio_src/fio.h\" ] || { echo \"ainst.nofio  path:$fio_src  comment:'install the fio package before spdk'\" >&2; false; }");
    AddStage(extpkg,"(cd \"$src/spdk\" && ./configure --with-fio=\"$fio_src\" && make -j\"$(ainst_nproc)\")");
    AddStage(extpkg,"(cd \"$src/spdk\" && make install DESTDIR=\"$ROOT\")");
}
