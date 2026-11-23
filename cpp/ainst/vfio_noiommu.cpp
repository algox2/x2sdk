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
// Source: cpp/ainst/vfio_noiommu.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Let vfio hand a device to a userspace driver on a machine with no IOMMU.  SPDK drives
// an NVMe drive, and DPDK a network adapter, through vfio-pci, and vfio refuses a device
// that no IOMMU isolates.  A virtualized EC2 instance has no IOMMU, so vfio-pci binds
// nothing there until no-IOMMU mode is on.  The mode gives the userspace driver DMA to all
// of memory, which adds nothing to a process that already runs as root.  The option takes
// effect whenever vfio loads, and vfio-pci loads at boot, so the mode is on before
// anything binds a device.
void ainst::extpkg_vfio_noiommu(ainst::FExtpkg &extpkg) {
    AddStageFile(extpkg,"/etc/modprobe.d/vfio_noiommu.conf","options vfio enable_unsafe_noiommu_mode=1\n");
    AddStageFile(extpkg,"/etc/modules-load.d/vfio_noiommu.conf","vfio-pci\n");
    AddPost(extpkg,"modprobe vfio-pci");
    AddPost(extpkg,"echo 1 > /sys/module/vfio/parameters/enable_unsafe_noiommu_mode");
    AddPost(extpkg,"grep -qx Y /sys/module/vfio/parameters/enable_unsafe_noiommu_mode");
}
