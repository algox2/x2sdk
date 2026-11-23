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
// Source: cpp/ainst/kafka_connectors.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Install the s3 and iceberg connectors that kafka connect loads from
// /opt/kafka/plugins.  Iceberg reads its version from version.txt when present, and
// otherwise derives one from the newest tag by bumping the minor and appending
// -SNAPSHOT, so a tree at apache-iceberg-1.11.0 builds as 1.12.0-SNAPSHOT.  The apache
// source release carries version.txt for that reason, and so does this.  Gradle builds
// only the two outputs installed below, since a whole-tree build also format-checks and
// tests every module and opens more files than a container build allows.  The build
// writes git.properties into its jars from the .git directory, and a tarball has none,
// so skip that task.  The iceberg tree and its version come from the file that the url
// ends with, apache-iceberg-<version>.tar.gz.
void ainst::extpkg_kafka_connectors(ainst::FExtpkg &extpkg) {
    algo::strptr iceberg = algo::Pathcomp(algo::Pathcomp(GetExtpkgsrcFile(extpkg,"iceberg"),".RL"),".RL");
    algo::strptr icever = algo::Pathcomp(iceberg,"-RR");
    AddStage(extpkg,"aiven=$(ainst_root /opt/kafka/plugins/aiven-kafka-connect-s3)");
    AddStage(extpkg,"confl=$(ainst_root /opt/kafka/plugins/confluent-kafka-connect-s3)");
    AddStage(extpkg,"ainst_mkdir /opt/kafka/plugins/aiven-kafka-connect-s3");
    AddStage(extpkg,"ainst_mkdir /opt/kafka/plugins/confluent-kafka-connect-s3");
    AddStage(extpkg,"ainst_mkdir /opt/kafka/plugins/iceberg");
    AddStage(extpkg,tempstr()<<"unzip -oq "<<GetExtpkgsrcVar(extpkg,"aiven_sink")<<" -d \"$aiven\"");
    AddStage(extpkg,tempstr()<<"unzip -oq "<<GetExtpkgsrcVar(extpkg,"aiven_source")<<" -d \"$aiven\"");
    AddStage(extpkg,tempstr()<<"unzip -oq "<<GetExtpkgsrcVar(extpkg,"confluent_sink")<<" -d \"$confl\"");
    AddStage(extpkg,tempstr()<<"unzip -oq "<<GetExtpkgsrcVar(extpkg,"confluent_source")<<" -d \"$confl\"");
    AddStage(extpkg,tempstr()<<"ice=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"iceberg")<<")/iceberg-"<<iceberg);
    AddStage(extpkg,tempstr()<<"echo "<<icever<<" > \"$ice/version.txt\"");
    AddStage(extpkg,"(cd \"$ice\" && ./gradlew :iceberg-kafka-connect:iceberg-kafka-connect-runtime:distZip -x generateGitProperties)");
    AddStage(extpkg,tempstr()<<"unzip -oq \"$ice/kafka-connect/kafka-connect-runtime/build/distributions"
             "/iceberg-kafka-connect-runtime-"<<icever<<".zip\" -d \"$(ainst_root /opt/kafka/plugins/iceberg)\"");
    AddStage(extpkg,"(cd \"$ice\" && ./gradlew :iceberg-open-api:shadowJar -x generateGitProperties)");
    AddStage(extpkg,"cp \"$ice\"/open-api/build/libs/iceberg-open-api-test-fixtures-runtime-*.jar"
             " \"$(ainst_root /opt/kafka/plugins/iceberg)\"");
    AddStage(extpkg,"find \"$(ainst_root /opt/kafka/plugins)\" -type d -exec chmod 755 {} \\;");
    AddStage(extpkg,"find \"$(ainst_root /opt/kafka/plugins)\" -type f -exec chmod 644 {} \\;");
    AddPost(extpkg,"chown -R 1101:1101 /opt/kafka");
}
