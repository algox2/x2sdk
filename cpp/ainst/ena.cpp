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
// Source: cpp/ainst/ena.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Install the ENA network driver from amzn-drivers, built with the PTP hardware clock.
// An EC2 instance in a precision-time placement group reads the AWS reference clock
// through its network adapter, which can stamp each received packet with it.  The
// distribution kernel's driver reports no hardware stamp modes; the amzn-drivers release
// adds them, and exposes the clock only when built with ENA_PHC_INCLUDE and loaded with
// phc_enable=1.
// dkms builds the module for every kernel and places it under updates/, ahead of the
// kernel's own driver.  Rebuild the initramfs to carry the module and its option.  The
// module takes effect at the next boot, because reloading here would drop the network.
// The udev rule names the clock /dev/ptp_ena whatever index the kernel gives it.
// The driver stamps packets only once SIOCSHWTSTAMP asks, and the request ends with the
// interface.  A second udev rule sends it with hwstamp_ctl (linuxptp) as each ENA
// interface appears, sorted after 80-net-setup-link.rules, which fixes the final name.
void ainst::extpkg_ena(ainst::FExtpkg &extpkg) {
    algo::strptr version = GetExtpkgVersion(extpkg);
    tempstr usrsrc;
    usrsrc << "/usr/src/ena-" << version;
    AddStage(extpkg,tempstr()<<"dir=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"src")<<")/amzn-drivers-ena_linux_"<<version<<"/kernel/linux");
    AddStage(extpkg,tempstr()<<"cp -r \"$dir/ena\" \"$(ainst_root "<<usrsrc<<"/kernel/linux/ena)\"");
    AddStage(extpkg,tempstr()<<"cp -r \"$dir/common\" \"$(ainst_root "<<usrsrc<<"/kernel/linux/common)\"");
    AddStageFile(extpkg,tempstr()<<usrsrc<<"/dkms.conf",
                 tempstr()<<"PACKAGE_NAME=\"ena\"\n"
                 <<"PACKAGE_VERSION=\""<<version<<"\"\n"
                 <<"BUILT_MODULE_NAME[0]=\"ena\"\n"
                 <<"BUILT_MODULE_LOCATION[0]=\"kernel/linux/ena\"\n"
                 <<"DEST_MODULE_LOCATION[0]=\"/updates/dkms\"\n"
                 <<"MAKE[0]=\"make -C kernel/linux/ena BUILD_KERNEL=${kernelver} ENA_PHC_INCLUDE=1\"\n"
                 <<"CLEAN=\"make -C kernel/linux/ena BUILD_KERNEL=${kernelver} clean\"\n"
                 <<"AUTOINSTALL=\"yes\"\n");
    AddStageFile(extpkg,"/etc/modprobe.d/ena.conf","options ena phc_enable=1\n");
    AddStageFile(extpkg,"/etc/udev/rules.d/53-ena-ptp.rules",
                 "SUBSYSTEM==\"ptp\", ATTR{clock_name}==\"ena-ptp-*\", SYMLINK += \"ptp_ena\"\n");
    AddStageFile(extpkg,"/etc/udev/rules.d/99-ena-rxstamp.rules",
                 "ACTION==\"add\", SUBSYSTEM==\"net\", DRIVERS==\"ena\", RUN+=\"/usr/sbin/hwstamp_ctl -i $name -r 1\"\n");
    AddPost(extpkg,"apt-get update -qq");
    AddPost(extpkg,"apt-get install -y -o Dpkg::Options::=--force-confold dkms \"linux-headers-$(uname -r)\"");
    AddPost(extpkg,tempstr()<<"dkms status ena/"<<version<<" | grep -q ena || dkms add -m ena -v "<<version);
    AddPost(extpkg,tempstr()<<"dkms install --force -m ena -v "<<version);
    AddPost(extpkg,"update-initramfs -u -k \"$(uname -r)\"");
    AddPost(extpkg,tempstr()<<"modinfo -k \"$(uname -r)\" -F version ena | grep -qx "<<version<<"g");
    AddPost(extpkg,"modinfo -k \"$(uname -r)\" -F parm ena | grep -q '^phc_enable:'");
}
