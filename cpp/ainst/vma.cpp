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
// Source: cpp/ainst/vma.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Install mellanox libvma, built from the release tag that its artifact url names.  The
// script this replaced fetched refs/heads/master.zip, which names a different tree every
// day; 9.8.84 is the newest upstream release and is newer than the OFED beside it.
// conf/ainst/vma/scan-once.patch makes VMA's startup scan of the interfaces dump the
// links once: stock VMA dumped every link about ten times per interface
// (check_bond_device_exist, getifaddrs), and on a host with mlx5 representors each
// dump reads firmware counters under the rtnl lock, so one VMA startup on a bench host
// with 59 links took 5.7 s, and 0.6 s with the patch.  git applies it, since an image
// carries git and lacks patch; the ceiling stops git at the source tree, since inside
// a checkout (AINST_TMP under one) git apply skips every path outside the checkout's
// top and exits 0.
void ainst::extpkg_vma(ainst::FExtpkg &extpkg) {
    AddStage(extpkg,tempstr()<<"dir=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"src")<<")/libvma-"<<GetExtpkgVersion(extpkg));
    AddStageTextFrom(extpkg,"\"$dir/scan-once.patch\"","conf/ainst/vma/scan-once.patch");
    AddStage(extpkg,"(cd \"$dir\" && GIT_CEILING_DIRECTORIES=\"$(dirname \"$dir\")\" git apply scan-once.patch)");
    AddStage(extpkg,"(cd \"$dir\" && ./autogen.sh)");
    AddStage(extpkg,"(cd \"$dir\" && ./configure --with-ofed=/usr --prefix=/usr --libdir=/usr/lib"
             " --includedir=/usr/include --docdir=/usr/share/doc/libvma --sysconfdir=/etc)");
    AddStage(extpkg,"(cd \"$dir\" && make -j\"$(ainst_nproc)\")");
    AddStage(extpkg,"(cd \"$dir\" && make install DESTDIR=\"$ROOT\")");
    AddPost(extpkg,"ldconfig");
    AddPost(extpkg,"chmod u+s /usr/lib/libvma*");
    AddPost(extpkg,"chmod u+s /sbin/sysctl");
}
