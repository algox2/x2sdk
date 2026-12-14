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
// Source: cpp/ainst/confluent.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Install the Confluent Platform community release under /opt/confluent: Schema Registry
// and the Avro console clients that the Kafka tests run against the gateway.  Each release
// unpacks under its own versioned directory and a "current" symlink names the one in force.
void ainst::extpkg_confluent(ainst::FExtpkg &extpkg) {
    tempstr cp(tempstr()<<"confluent-"<<GetExtpkgVersion(extpkg));
    AddStage(extpkg,tempstr()<<"dir=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"tgz")<<")");
    AddStage(extpkg,"ainst_mkdir /opt/confluent/versions");
    AddStage(extpkg,tempstr()<<"cp -r \"$dir/"<<cp<<"\" \"$(ainst_root /opt/confluent/versions)/\"");
    AddStage(extpkg,tempstr()<<"chmod -R a+rX \"$(ainst_root /opt/confluent/versions/"<<cp<<")\"");
    AddStage(extpkg,tempstr()<<"ln -sfn /opt/confluent/versions/"<<cp<<" \"$(ainst_root /opt/confluent/current)\"");
}
