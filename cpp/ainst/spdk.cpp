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
//
// Say a release machine has AVX-512, and a customer's host is an AMD EPYC of Zen 2,
// which has none.  SPDK's configure targets the CPU that builds it unless told
// otherwise, so SPDK and the DPDK inside it would carry AVX-512 into every binary that
// links them, and such a binary would stop with SIGILL on the customer's host.  A
// binary's instruction set is a property of the platform it ships for, never of the
// machine that built it.  So an x86_64 build targets x86-64-v2, the SSE4.2 baseline that
// abt compiles the tree for.  DPDK still compiles a few handlers for AVX and AVX-512, and
// picks them at run time only on a CPU that has them.
//
// An aarch64 build has the same defect in a second form.  A build on a Graviton4 compiles
// DPDK for Neoverse V2 and SPDK's base64 for SVE, and the program then stops with SIGILL
// at startup on a Graviton2.  DPDK takes its ARM compiler flags from its platform option,
// which SPDK sets to native on a known core whatever configure says.  So the stage adds
// -Dplatform=generic to SPDK's DPDK options, and gives SPDK armv8.2-a, a subset of the
// Neoverse N1 that abt compiles the tree for.  The edit names the line it changes, and a
// release of SPDK that moves the line stops the install.
//
// Say a build host has an SPDK that an older stage compiled for the host's CPU.  spdk_tgt
// and the fio plugin are there, so a probe that looks for them skips the step, and the
// host keeps the old build.  So the stage writes the pinned version to
// /usr/local/share/spdk/ainst-baseline, and the probe asks for that version there.  An
// install from an older stage, or of an older pin, has no such file, and ainst builds
// SPDK again.
void ainst::extpkg_spdk(ainst::FExtpkg &extpkg) {
    AddStage(extpkg,"src=$(ainst_tmpdir)");
    AddStage(extpkg,tempstr()<<"git clone --branch v"<<GetExtpkgVersion(extpkg)<<" --depth 1 https://github.com/spdk/spdk.git \"$src/spdk\"");
    AddStage(extpkg,"(cd \"$src/spdk\" && git submodule update --init)");
    AddStage(extpkg,"fio_src=\"$ROOT$PREFIX/src/fio\"");
    AddStage(extpkg,"[ -f \"$fio_src/fio.h\" ] || fio_src=\"$PREFIX/src/fio\"");
    AddStage(extpkg,"[ -f \"$fio_src/fio.h\" ] || { echo \"ainst.nofio  path:$fio_src  comment:'install the fio package before spdk'\" >&2; false; }");
    AddStage(extpkg,"arch=native");
    AddStage(extpkg,"[ \"$(uname -m)\" != x86_64 ] || arch=x86-64-v2");
    AddStage(extpkg,"[ \"$(uname -m)\" != aarch64 ] || arch=armv8.2-a");
    AddStage(extpkg,"dpdkmk=\"$src/spdk/dpdkbuild/Makefile\"");
    AddStage(extpkg,"[ \"$arch\" != armv8.2-a ] || sed -i 's/^DPDK_OPTS = -Denable_docs=false$/& -Dplatform=generic/' \"$dpdkmk\"");
    AddStage(extpkg,"[ \"$arch\" != armv8.2-a ] || grep -q '^DPDK_OPTS = -Denable_docs=false -Dplatform=generic$' \"$dpdkmk\""
             " || { echo \"ainst.spdk_platform  path:$dpdkmk  comment:'the DPDK options line moved; set the generic ARM platform there'\" >&2; false; }");
    AddStage(extpkg,"(cd \"$src/spdk\" && ./configure --target-arch=\"$arch\" --with-fio=\"$fio_src\" && make -j\"$(ainst_nproc)\")");
    AddStage(extpkg,"(cd \"$src/spdk\" && make install DESTDIR=\"$ROOT\")");
    AddStageFile(extpkg,"/usr/local/share/spdk/ainst-baseline",GetExtpkgVersion(extpkg));
}
