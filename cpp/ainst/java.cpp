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
// Source: cpp/ainst/java.cpp
//

#include "include/algo.h"
#include "include/ainst.h"


// -----------------------------------------------------------------------------
// Install a Java development kit under /opt/java, point /opt/java/current at its home,
// and put its java and javac on PATH.  The kit is Temurin's build of the OpenJDK release
// the distribution ships, so Linux and macOS run the same one.  Kafka's tools need the
// runtime, and the Java client and its tests need javac too.  A macOS kit's home is
// Contents/Home, so /opt/java/current names the home on both, and
// JAVA_HOME=/opt/java/current serves either.  A runtime-only install of the same
// release (the -jre name) is removed with the kit's old copy, since nothing points at it
// once current names the kit.
//
// On Linux /usr/bin/java and /usr/bin/javac are the distribution's alternatives links,
// which a JDK deb also claims, and a build tool such as maven finds its javac through
// them.  So the kit joins the alternatives at the lowest priority: it provides java and
// javac where nothing else does, and a JDK that the host carries stays the default.  On
// macOS $PREFIX is /usr/local, which no package manager owns, so the links are plain.
void ainst::extpkg_java(ainst::FExtpkg &extpkg) {
    tempstr jdk(tempstr()<<"jdk-"<<GetExtpkgVersion(extpkg));
    AddStage(extpkg,tempstr()<<"dir=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"tgz")<<")/"<<jdk);
    AddStage(extpkg,"ainst_mkdir /opt/java");
    AddStage(extpkg,tempstr()<<"rm -rf \"$(ainst_root /opt/java/"<<jdk<<")\" \"$(ainst_root /opt/java/"<<jdk<<"-jre)\"");
    AddStage(extpkg,"cp -R \"$dir\" \"$(ainst_root /opt/java/)\"");
    AddStage(extpkg,tempstr()<<"chmod -R a+rX \"$(ainst_root /opt/java/"<<jdk<<")\"");
    AddStage(extpkg,tempstr()<<"home=/opt/java/"<<jdk);
    AddStage(extpkg,"if [[ $DARWIN == Y ]]; then home=$home/Contents/Home; fi");
    AddStage(extpkg,"ln -sfn \"$home\" \"$(ainst_root /opt/java/current)\"");
    AddStage(extpkg,"if [[ $DARWIN == Y ]]; then");
    AddStage(extpkg,"    ainst_mkdir \"$PREFIX/bin\"");
    AddStage(extpkg,"    ln -sfn /opt/java/current/bin/java \"$(ainst_root \"$PREFIX/bin/java\")\"");
    AddStage(extpkg,"    ln -sfn /opt/java/current/bin/javac \"$(ainst_root \"$PREFIX/bin/javac\")\"");
    AddStage(extpkg,"fi");
    AddPost(extpkg,"if [[ $DARWIN == N ]]; then update-alternatives --install /usr/bin/java java /opt/java/current/bin/java 1; fi");
    AddPost(extpkg,"if [[ $DARWIN == N ]]; then update-alternatives --install /usr/bin/javac javac /opt/java/current/bin/javac 1; fi");
}
