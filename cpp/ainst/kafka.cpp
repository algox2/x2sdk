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
// Source: cpp/ainst/kafka.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Install the kafka broker under /opt/kafka, beside the jmx exporter it runs with.  Each
// release unpacks under its own versioned directory and a "current" symlink names the
// one in force, so an upgrade moves the symlink.  The directory and jar names come from
// the files that the URLs end with, so an upgrade changes only the extpkgver and
// extpkgsrc rows.
void ainst::extpkg_kafka(ainst::FExtpkg &extpkg) {
    algo::strptr kafka = algo::Pathcomp(GetExtpkgsrcFile(extpkg,"tgz"),".RL");
    algo::strptr jar = GetExtpkgsrcFile(extpkg,"prom");
    AddStage(extpkg,tempstr()<<"dir=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"tgz")<<")");
    AddStage(extpkg,"ainst_mkdir /opt/kafka/versions");
    AddStage(extpkg,tempstr()<<"cp -r \"$dir/"<<kafka<<"\" \"$(ainst_root /opt/kafka/versions)/\"");
    AddStage(extpkg,tempstr()<<"chmod -R a+rX \"$(ainst_root /opt/kafka/versions/"<<kafka<<")\"");
    AddStage(extpkg,tempstr()<<"ln -sfn /opt/kafka/versions/"<<kafka<<" \"$(ainst_root /opt/kafka/current)\"");
    AddStage(extpkg,tempstr()<<"ainst_install 644 "<<GetExtpkgsrcVar(extpkg,"prom")<<" /opt/kafka/prometheus/"<<jar);
    AddStage(extpkg,tempstr()<<"ln -sfn /opt/kafka/prometheus/"<<jar<<" \"$(ainst_root /opt/kafka/prometheus/current.jar)\"");
}
