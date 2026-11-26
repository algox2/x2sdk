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
// Source: cpp/ainst/golang_migrate.cpp
//

#include "include/algo.h"
#include "include/ainst.h"

// -----------------------------------------------------------------------------

// Build the migrate cli of golang-migrate from the release source, with the clickhouse
// driver, which the Langfuse web runs to apply its ClickHouse migrations.  The version
// goes into the binary, so migrate -version answers the probe.  go build downloads the
// module dependencies, into a cache it leaves writable so the scratch directory goes on exit.
void ainst::extpkg_golang_migrate(ainst::FExtpkg &extpkg) {
    AddStage(extpkg,tempstr()<<"dir=$(ainst_unpack "<<GetExtpkgsrcVar(extpkg,"src")<<")/migrate-"<<GetExtpkgVersion(extpkg));
    AddStage(extpkg,"gopath=$(ainst_tmpdir)");
    AddStage(extpkg,"gocache=$(ainst_tmpdir)");
    AddStage(extpkg,"bin=$(ainst_root \"$PREFIX/bin/migrate\")");
    AddStage(extpkg,tempstr()<<"(cd \"$dir\" && CGO_ENABLED=0 GOPATH=\"$gopath\" GOCACHE=\"$gocache\" go build -modcacherw -trimpath -tags clickhouse"
             " -ldflags='-s -w -X main.Version="<<GetExtpkgVersion(extpkg)<<"' -o \"$bin\" ./cmd/migrate)");
}
