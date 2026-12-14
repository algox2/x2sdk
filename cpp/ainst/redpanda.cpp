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
// Source: cpp/ainst/redpanda.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Install the redpanda broker from the vendor's apt repository, which Google Artifact
// Registry serves and signs.  The keyring and list keep the names of an earlier
// repository, so staging over an older install replaces its source line.
// The package's postinst runs /opt/redpanda/bin/rpk as user redpanda, so user
// rdpusr, whose home is /opt/redpanda, is added after the install: useradd -m
// on a missing home creates it mode 0750, which denies user redpanda the exec.
void ainst::extpkg_redpanda(ainst::FExtpkg &extpkg) {
    AddStage(extpkg,tempstr()<<"gpg --dearmor --yes --batch -o \"$(ainst_root /usr/share/keyrings/redpanda-redpanda-archive-keyring.gpg)\" < "<<GetExtpkgsrcVar(extpkg,"key"));
    AddStage(extpkg,"chmod 644 \"$(ainst_root /usr/share/keyrings/redpanda-redpanda-archive-keyring.gpg)\"");
    AddStageFile(extpkg,"/etc/apt/sources.list.d/redpanda-redpanda.list",
                 "deb [signed-by=/usr/share/keyrings/redpanda-redpanda-archive-keyring.gpg]"
                 " https://linux.pkg.redpanda.com/apt redpanda-apt main\n");
    AddPost(extpkg,"apt-get update -q");
    AddPost(extpkg,"apt-get install -y -o Dpkg::Options::=--force-confold redpanda");
    AddPost(extpkg,"useradd rdpusr -u 1082 -d /opt/redpanda -U -m -s /bin/bash || true");
    AddPost(extpkg,"ln -sfn /home/rdpusr/.ssh /opt/redpanda/.ssh");
    AddPost(extpkg,"chown -hLR rdpusr:rdpusr /opt/redpanda");
}
