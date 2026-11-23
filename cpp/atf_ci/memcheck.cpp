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
// Target: atf_ci (exe) -- Normalization tests (see citest table)
// Exceptions: yes
// Source: cpp/atf_ci/memcheck.cpp
//

#include "include/algo.h"
#include "include/atf_ci.h"

// -----------------------------------------------------------------------------

// Make build/memcheck name the memcheck builddir, so a run can reach the
// annotated binaries.  atf_comp names a tool as build/<cfg>/<tool>, while abt
// writes it into build/<uname>-<compiler>.<cfg>-<arch>, and a soft link connects
// the two.  The bootstrap plants one link per configuration and runs only when abt
// is absent, so a configuration added later has no link on a tree already built,
// and abt asks dev.builddir for the key -.memcheck-, which no row carries.  The
// host and toolchain names are the same in every configuration's link, so plant
// the memcheck link from the release link's.
static void SetupMemcheckLink() {
    tempstr link(tempstr()<<"build/"<<dev_Cfg_cfg_memcheck);
    tempstr release_builddir(algo::ReadLink(tempstr()<<"build/"<<dev_Cfg_cfg_release));
    if (algo::ReadLink(link) == "" && release_builddir != "") {
        tempstr uname(dev::Builddir_uname_Get(release_builddir));
        tempstr compiler(dev::Builddir_compiler_Get(release_builddir));
        tempstr arch(dev::Builddir_arch_Get(release_builddir));
        tempstr builddir(dev::Builddir_Concat_uname_compiler_cfg_arch(uname,compiler,dev_Cfg_cfg_memcheck,arch));
        algo::CreateDirRecurse(DirFileJoin("build",builddir));
        errno_vrfy_(symlink(Zeroterm(builddir),Zeroterm(link))==0);
    }
}

// -----------------------------------------------------------------------------

// First memcheck citest: build every target with the memcheck cfg, which is
// release with valgrind's client requests compiled in.  The requests let a checker
// account for the records inside an amc pool, and cost a dozen instructions on
// every allocation and free, so the shipped configuration omits them.  The
// optimization stays identical to release, so the binary a checker examines is
// generated as the shipped one is.
// No -install, so bin/ keeps pointing at the release build; the run reaches the
// annotated binaries through atf_comp's -cfg:memcheck.  Each shard's first citest
// calls this, and the build cache makes that a few seconds on a warm runner.
void atf_ci::BuildMemcheck() {
    SetupMemcheckLink();
    command::abt_proc abt;
    Regx_ReadSql(abt.cmd.target, "%", true);
    abt.cmd.cfg.expr = dev_Cfg_cfg_memcheck;
    abt.cmd.install = false;
    abt_ExecX(abt);
}

// -----------------------------------------------------------------------------

// Run one shard of the comptests under valgrind memcheck against the annotated
// build that BuildMemcheck produced.  CIJOB names the shard: atf_comp runs the
// comptests whose memcheck field carries it.
// One job running every comptest under valgrind took 47 minutes while every other
// job finished inside 20, so the suite is cut by target into three jobs of about
// 15 minutes.
void atf_ci::RunMemcheckShard(strptr cijob) {
    command::atf_comp_proc atf_comp;
    atf_comp.cmd.maxerr = 3;
    atf_comp.cmd.cfg = dev_Cfg_cfg_memcheck;
    atf_comp.cmd.mode = command_atf_comp_mode_memcheck;
    Regx_ReadSql(atf_comp.cmd.cijob, cijob, true);
    atf_comp_ExecX(atf_comp);
}
