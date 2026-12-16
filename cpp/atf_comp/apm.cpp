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
// Target: atf_comp (exe) -- Component test runner: spawn processes and diff the log against a reference
// Exceptions: yes
// Source: cpp/atf_comp/apm.cpp
//
// Comptests for apm, the package manager.  Every apm action ends in one
// transaction, a shell script that apm composes and then runs or, under -dry_run,
// prints.  These tests pin that transaction's contract.

#include "include/algo.h"
#include "include/atf_comp.h"

// Run the shell command CMD, $-substituted, in the test's tempdir, out of the test
// log and under what is left of the test's timeout (atf_comp::SysEval), with stderr folded
// into stdout, and return what it printed.  STATUS returns its exit code, or -1
// when it did not exit.
static tempstr ApmRun(strptr cmd, int &status) {
    int raw = 0;
    tempstr ret = atf_comp::SysEval(tempstr() << "cd " << strptr_ToBash(atf_comp::Subst("$tempdir")) << " && " << atf_comp::Subst(cmd) << " 2>&1"
                                    , algo::FailokQ(true), 1 << 24, false, &raw);
    status = WIFEXITED(raw) ? WEXITSTATUS(raw) : -1;
    return ret;
}

// Run CMD in the test's tempdir (ApmRun), and fail the test unless it exits 0.
static void ApmRunX(strptr cmd) {
    int status = 0;
    tempstr out = ApmRun(cmd, status);
    vrfy(status == 0, tempstr() << "atf_comp.apm_step" << Keyval("cmd", cmd) << Keyval("out", out));
}

// Run apm -e -dry_run from a tempdir that holds no temp/ subdirectory, and check
// that apm prints the plan, exits 0 and leaves no temp/ behind (apm.no_script).
// A dry run skips running the plan, so it must work without a writable transaction
// script.  The test uses -e because its whole plan is one acr command; an update
// computes its plan from files under temp/ and a dry run of one writes them.
// The test reaches apm and the schema through $topdir, so it reads the real data/
// and writes nowhere near it.  The package comes from test/apm/one_package.ssim.
void atf_comp::comptest_apm_DryRun() {
    atf_comp::ProcStart("bash -c 'cd $tempdir && $topdir/$bindir/apm -in:$topdir/data -pkgdata:$topdir/test/apm/one_package.ssim apm -e -dry_run"
                        " && test ! -e temp && echo apm.no_script'");
}

// Run apm's update chain once per step, failing that one step each time, and check that
// the update stops at the failed step:
// 1. Link data/ in from the checkout, and write stubs for the children into the
//    test's own bin/.  The stub chosen as the fate fails; the others hand the call on.
// 2. Run the control, which fails no step, and check that it prints a five-record
//    plan and exits 0.
// 3. Run the update with -dry_run from the test's tempdir once per step, and check
//    apm's exit code, the diagnostic the failed step printed, and the plan's size.
// 4. Flip the package's key on dmmeta.ns:apm to exclude:Y and run the control again.
//    Check that the plan deletes no row the package no longer holds.
// An update is a chain of steps (two sandbox checkouts, two record reads, one
// three-way merge, three file-list reads).  Each step's output goes to a file that a
// later step reads, and the redirect truncates it, so a failed child leaves an empty
// file; an empty "theirs" would delete every record.  apm finds a child at bin/ or on
// PATH, so the stubs count calls in a tempdir file, and the acr stub fails only the
// first call, which reads the whole record database.
void atf_comp::comptest_apm_UpdateFate() {
    ApmRunX("ln -sfn $topdir/data data && mkdir -p bin");
    tempstr fatedir(algo::GetFullPath(atf_comp::Subst("$tempdir")));
    tempstr root(atf_comp::Subst("$topdir"));
    tempstr acr;
    acr << "#!/bin/bash\n";
    acr << "n=$(( $(cat " << fatedir << "/n_acr 2>/dev/null || echo 0) + 1 ))\n";
    acr << "echo $n > " << fatedir << "/n_acr\n";
    acr << "if [ \"$apm_fate\" = loadrec ] && [ \"$n\" = 1 ]; then exit 1; fi\n";
    acr << "exec " << root << "/bin/acr \"$@\"\n";
    algo::StringToFile(acr, atf_comp::TempPath("bin/acr"));
    tempstr sandbox;
    sandbox << "#!/bin/bash\n";
    sandbox << "n=$(( $(cat " << fatedir << "/n_sandbox 2>/dev/null || echo 0) + 1 ))\n";
    sandbox << "echo $n > " << fatedir << "/n_sandbox\n";
    sandbox << "if [ \"$apm_fate\" = \"sandbox$n\" ]; then exit 1; fi\n";
    sandbox << "name=\"\"\n";
    sandbox << "for arg in \"$@\"; do case $arg in -name:*) name=${arg#-name:};; esac; done\n";
    sandbox << "mkdir -p " << fatedir << "/temp/sandbox/$name\n";
    algo::StringToFile(sandbox, atf_comp::TempPath("bin/sandbox"));
    tempstr apmstub;
    apmstub << "#!/bin/bash\n";
    apmstub << "case \" $* \" in\n";
    apmstub << "  *\" -showrec\"*)\n";
    apmstub << "    n=$(( $(cat " << fatedir << "/n_showrec 2>/dev/null || echo 0) + 1 ))\n";
    apmstub << "    echo $n > " << fatedir << "/n_showrec\n";
    apmstub << "    if [ \"$apm_fate\" = \"showrec$n\" ]; then exit 1; fi\n";
    apmstub << "    echo 'dmmeta.ctype  ctype:apm.FDb  comment:\"\"'\n";
    apmstub << "    echo 'dmmeta.ns  ns:apm  nstype:exe  license:GPL  comment:\"\"'\n";
    apmstub << "    echo 'dmmeta.ssimfile  ssimfile:dmmeta.ctype  ctype:dmmeta.Ctype'\n";
    apmstub << "    echo 'dmmeta.ssimfile  ssimfile:dmmeta.ns  ctype:dmmeta.Ns'\n";
    apmstub << "    echo 'dmmeta.ssimfile  ssimfile:dmmeta.ssimfile  ctype:dmmeta.Ssimfile'\n";
    apmstub << "    ;;\n";
    apmstub << "  *\" -showfile\"*)\n";
    apmstub << "    n=$(( $(cat " << fatedir << "/n_showfile 2>/dev/null || echo 0) + 1 ))\n";
    apmstub << "    echo $n > " << fatedir << "/n_showfile\n";
    apmstub << "    if [ \"$apm_fate\" = \"showfile$n\" ]; then exit 1; fi\n";
    apmstub << "    ;;\n";
    apmstub << "esac\n";
    algo::StringToFile(apmstub, atf_comp::TempPath("bin/apm"));
    tempstr acr_dm;
    acr_dm << "#!/bin/bash\n";
    acr_dm << "if [ \"$apm_fate\" = merge ]; then set -- \"$1\" \"$2\" nosuchfile; fi\n";
    acr_dm << "exec " << root << "/bin/acr_dm \"$@\"\n";
    algo::StringToFile(acr_dm, atf_comp::TempPath("bin/acr_dm"));
    ApmRunX("chmod +x bin/acr bin/sandbox bin/apm bin/acr_dm");
    tempstr apm(atf_comp::Subst("$topdir/$bindir/apm"));
    strptr fate_list = "none loadrec sandbox1 showrec1 sandbox2 showrec2 merge showfile1 showfile2 showfile3";
    ind_beg(algo::Word_curs, fate, fate_list) {
        ApmRunX("rm -rf temp n_acr n_sandbox n_showrec n_showfile && mkdir -p temp");
        int status = 0;
        tempstr out = ApmRun(tempstr() << "apm_fate=" << fate << " " << apm << " -in:data -pkgdata:" << root << "/test/apm/one_package.ssim apm -update -dry_run", status);
        ind_beg(algo::Line_curs, line, out) {
            if (algo::StartsWithQ(line, "apm.sandbox_create  ") || algo::StartsWithQ(line, "apm.pkgrec_read  ")
                || algo::StartsWithQ(line, "apm.pkgfile_read  ") || algo::StartsWithQ(line, "apm.recmerge  ")) {
                atf_comp::Log(line);
            }
        }ind_end;
        atf_comp::Log(tempstr() << "apm.update_fate" << Keyval("step", fate) << Keyval("exit", status)
                      << Keyval("delete", atf_comp::CountMatch(out, "acr.delete %")) << Keyval("replace", atf_comp::CountMatch(out, "acr.replace %")));
    }ind_end;
    // exclude flips the package's key on dmmeta.ns:apm to exclude:Y, as a tree does
    // after a push
    ApmRunX("rm -rf temp n_acr n_sandbox n_showrec n_showfile && mkdir -p temp");
    tempstr package(algo::FileToString(tempstr() << root << "/test/apm/one_package.ssim", algo::FileFlags()));
    tempstr exclude;
    ind_beg(algo::Line_curs, line, package) {
        tempstr row(line);
        if (algo::StartsWithQ(line, "dev.pkgkey  pkgkey:apm/dmmeta.ns:apm ")) {
            (void)algo::Replace(row, "exclude:N", "exclude:Y");
        }
        exclude << row << "\n";
    }ind_end;
    algo::StringToFile(exclude, atf_comp::TempPath("exclude_package.ssim"));
    int status = 0;
    tempstr out = ApmRun(tempstr() << "apm_fate=exclude " << apm << " -in:data -pkgdata:exclude_package.ssim apm -update -dry_run", status);
    atf_comp::Log(tempstr() << "apm.update_fate" << Keyval("step", "exclude") << Keyval("exit", status)
                  << Keyval("delete", atf_comp::CountMatch(out, "acr.delete %")) << Keyval("replace", atf_comp::CountMatch(out, "acr.replace %"))
                  << Keyval("delete_excluded", atf_comp::CountMatch(out, "acr.delete dmmeta.ns  ns:apm %")));
}

// Run an apm transaction whose script meets each fate in turn, and check that apm
// exits with the script's own exit code:
// 1. Symlink data/ from the checkout root into the test's tempdir.
// 2. For each of exit 0, 1, 127 and 255, write a bin/acr shim that exits with that
//    code, run apm -e, and check that the exit code comes back unchanged.
// 3. Write a shim that sends SIGTERM to its parent, the bash running the plan, and
//    then closes its output and sleeps.  Run apm -e, and check that apm exits 143.
// The caller reads the script's exit code as the machine-readable result.  waitpid
// reports exit 1 as status 256 and a SIGTERM kill as status 15, the same word that
// exit(15) produces, so apm decodes the status before it becomes its own exit
// code.  143 is the shell convention of 128 plus the signal number.  Exit 0 and
// exit 255 are the controls.
// The -e plan runs bin/acr relative to the current directory, so a shim under the
// test's bin/ chooses the fate.  The signalling shim outlives its parent and
// inherited the harness's output pipe, so it closes its copy before it sleeps.
// The run works from the test's tempdir and -e writes only under temp/.
void atf_comp::comptest_apm_TransactionExit() {
    atf_comp::ProcStart("bash -c 'cd $tempdir && mkdir -p bin temp && ln -sfn $topdir/data data"
                        " && for fate in 0 1 127 255; do"
                        " echo \"#!/bin/bash\" > bin/acr; echo \"exit $$fate\" >> bin/acr; chmod +x bin/acr;"
                        " $topdir/$bindir/apm -in:data -pkgdata:$topdir/test/apm/one_package.ssim apm -e;"
                        " echo \"apm.transaction_exit  script:exit-$$fate  exit:$$?\";"
                        " done;"
                        " echo \"#!/bin/bash\" > bin/acr; echo \"kill -TERM \\$$PPID\" >> bin/acr;"
                        " echo \"exec 1>&- 2>&-\" >> bin/acr; echo \"sleep 5\" >> bin/acr; chmod +x bin/acr;"
                        " $topdir/$bindir/apm -in:data -pkgdata:$topdir/test/apm/one_package.ssim apm -e;"
                        " echo \"apm.transaction_exit  script:sigterm  exit:$$?\"'");
}

// Scan hand-written sources for the records that their code names, and check what
// apm carries and what -check reports:
// 1. Build a small data directory in the tempdir from test/apm/srcscan_pkg.ssim and
//    links into data/.
// 2. Write srcscan.cpp, which compares against dmmeta_Reftype_reftype_Val, calls
//    dmmeta::Reftype_Print, and mentions two other reftype constants only in a
//    comment and a string.
// 3. Write srcmixed.cpp, which defines the comptest functions of apm.DryRun and
//    apm.SrcScan and calls apm.UpdateFate's from a body.  Between the two
//    definitions stands a raw string literal that holds a quote and a {.
// 4. Run apm srcref -showrec, where package srcref takes srcscan.cpp with ref:Y.
//    Check that it gains the Val row and the ctype, and neither of the other two
//    rows.
// 5. Run apm srcbare -check, where package srcbare takes the file alone, and check
//    that it reports both records as dangling (apm.dangling).
// 6. Run apm srcmixed -check, where package srcmixed builds atf_comp and carries
//    DryRun and UpdateFate.  Check that it reports srcmixed.cpp as mixed
//    (apm.mixedfile): one record carried, one missing.  The scan skips the raw
//    string whole, so the second definition still counts as one.
// A hand-written source references each record whose generated symbol its code
// names.  The call to UpdateFate's function is a use, so UpdateFate counts on
// neither side.
void atf_comp::comptest_apm_SrcScan() {
    atf_comp::ProcStart("bash -c 'top=$$PWD && cd $tempdir && mkdir -p d/amcdb d/gendb d/dmmeta d/dev"
                        " && ln -s $$top/data/amcdb/bltin.ssim d/amcdb/"
                        " && ln -s $$top/data/gendb/cppsym.ssim d/gendb/"
                        " && for t in ctype field ns ssimfile ssimreq ssimsort substr; do ln -s $$top/data/dmmeta/$$t.ssim d/dmmeta/; done"
                        " && grep ^dev.package $$top/test/apm/srcscan_pkg.ssim > d/dev/package.ssim"
                        " && grep ^dev.pkgkey $$top/test/apm/srcscan_pkg.ssim > d/dev/pkgkey.ssim"
                        " && touch d/dev/pkgdep.ssim"
                        " && printf \"// dmmeta_Reftype_reftype_Ptr appears only in this comment\\n\" > srcscan.cpp"
                        " && printf \"bool ValQ(dmmeta::Reftype &row) {\\n\" >> srcscan.cpp"
                        " && printf \"    const char *text = \\\"dmmeta_Reftype_reftype_Lary\\\";\\n\" >> srcscan.cpp"
                        " && printf \"    dmmeta::Reftype_Print(row, out);\\n\" >> srcscan.cpp"
                        " && printf \"    return row.reftype == dmmeta_Reftype_reftype_Val;\\n}\\n\" >> srcscan.cpp"
                        " && printf \"void atf_comp::comptest_apm_DryRun() {\\n    atf_comp::comptest_apm_UpdateFate();\\n}\\n\" > srcmixed.cpp"
                        " && printf \"static const char *raw = R\\\"x( \\\"{ )x\\\";\\n\" >> srcmixed.cpp"
                        " && printf \"void atf_comp::comptest_apm_SrcScan() {\\n}\\n\" >> srcmixed.cpp"
                        " && cp $$top/test/apm/srcscan.ssim recs.ssim && echo dev.gitfile  gitfile:$tempdir/srcscan.cpp >> recs.ssim"
                        " && echo dev.gitfile  gitfile:$tempdir/srcmixed.cpp >> recs.ssim"
                        " && echo dev.targsrc  targsrc:atf_comp/$tempdir/srcmixed.cpp >> recs.ssim"
                        " && cd $$top"
                        " && $bindir/apm srcref -showrec -in:$tempdir/d -data_in:$tempdir/recs.ssim"
                        " && $bindir/apm srcbare -check -in:$tempdir/d -data_in:$tempdir/recs.ssim 2>&1 | grep apm.dangling"
                        "; $bindir/apm srcmixed -check -in:$tempdir/d -data_in:$tempdir/recs.ssim 2>&1 | grep apm.mixedfile'");
}

// Select rows of a table by a field term in a package key, and check what each
// key takes:
// 1. Stand up a tree in the test's tempdir with the checkout's schema tables and
//    the three packages of test/apm/keyterm_pkg.ssim.
// 2. Show the records of package termsel, whose key takes the fields of
//    apmtest.Rec that are arrays.  Check that it takes b and c, and leaves a.
// 3. Run apm -check on termbad, whose term misspells its field, and on termlit,
//    whose literal key names a row that its term rules out.  Check that each
//    key reports apm.emptykey.
void atf_comp::comptest_apm_KeyTerm() {
    atf_comp::ProcStart("bash -c 'top=$$PWD && cd $tempdir && mkdir -p d/amcdb d/gendb d/dmmeta d/dev"
                        " && ln -s $$top/data/amcdb/bltin.ssim d/amcdb/"
                        " && ln -s $$top/data/gendb/cppsym.ssim d/gendb/"
                        " && for t in ctype field ns ssimfile ssimreq ssimsort substr; do ln -s $$top/data/dmmeta/$$t.ssim d/dmmeta/; done"
                        " && grep ^dev.package $$top/test/apm/keyterm_pkg.ssim > d/dev/package.ssim"
                        " && grep ^dev.pkgkey $$top/test/apm/keyterm_pkg.ssim > d/dev/pkgkey.ssim"
                        " && touch d/dev/pkgdep.ssim"
                        " && cd $$top"
                        " && $bindir/apm termsel -showrec -in:$tempdir/d -data_in:test/apm/keyterm.ssim"
                        " && $bindir/apm \"termbad|termlit\" -check -in:$tempdir/d -data_in:test/apm/keyterm.ssim 2>&1 | grep apm.emptykey.*dmmeta.field'");
}

// -----------------------------------------------------------------------------

// Link a file the package leaves out from a section the projection regenerates
// and from a section written by hand, and check that apm -check reports the
// second link alone:
// 1. Stand up a tree in the test's tempdir with the checkout's schema tables and
//    package regen of test/apm/regenlink_pkg.ssim, which carries doc.md and the
//    dev.mdsection row that marks its Commands section as regenerated.
// 2. Write doc.md with one link to target.md under Commands and one under
//    Description, and list target.md as a file regen does not carry.
// 3. Run apm -check on regen.  Check that it reports the link on the
//    Description line and passes over the one under Commands.
void atf_comp::comptest_apm_RegenLink() {
    atf_comp::ProcStart("bash -c 'top=$$PWD && cd $tempdir && mkdir -p d/amcdb d/gendb d/dmmeta d/dev"
                        " && ln -s $$top/data/amcdb/bltin.ssim d/amcdb/"
                        " && ln -s $$top/data/gendb/cppsym.ssim d/gendb/"
                        " && for t in ctype field ns ssimfile ssimreq ssimsort substr; do ln -s $$top/data/dmmeta/$$t.ssim d/dmmeta/; done"
                        " && grep ^dev.package $$top/test/apm/regenlink_pkg.ssim > d/dev/package.ssim"
                        " && grep ^dev.pkgkey $$top/test/apm/regenlink_pkg.ssim > d/dev/pkgkey.ssim"
                        " && grep ^dev.mdsection $$top/test/apm/regenlink_pkg.ssim > d/dev/mdsection.ssim"
                        " && touch d/dev/pkgdep.ssim"
                        " && printf \"## doc\\n\\n### Commands\\n\\n[t](/$tempdir/target.md)\\n\\n### Description\\n\\n[t](/$tempdir/target.md)\\n\" > doc.md"
                        " && cp d/dev/mdsection.ssim recs.ssim"
                        " && echo dev.gitfile  gitfile:$tempdir/doc.md >> recs.ssim"
                        " && echo dev.gitfile  gitfile:$tempdir/target.md >> recs.ssim"
                        " && cd $$top"
                        " && $bindir/apm regen -check -in:$tempdir/d -data_in:$tempdir/recs.ssim 2>&1 | grep apm.deadlink'");
}

// -----------------------------------------------------------------------------

// Log every file the git repository ORIGIN, under the test's tempdir, tracks
// outside data/, with its first line, in byte order whatever the locale.
static void ApmPkgfileShow(strptr origin) {
    int status = 0;
    tempstr files = ApmRun(tempstr() << "git -C " << origin << " ls-files | sort", status);
    ind_beg(algo::Line_curs, file, files) {
        if (ch_N(file) > 0 && !algo::StartsWithQ(file, "data/")) {
            tempstr text(algo::FileToString(atf_comp::TempPath(tempstr() << origin << "/" << file), algo::FileFlags()));
            atf_comp::Log(tempstr() << "apm.pkgfile_origin" << Keyval("file", file) << "  text:" << algo::strptr_ToSsim(Pathcomp(text, "\nLL")));
        }
    }ind_end;
}

// Stand up a tree for package pkg in the test's tempdir.  Link every table of the
// checkout except the package tables and file list, which come from
// test/apm/pkgfile.ssim and three files the tree holds, and put an acr in bin/ that reads
// the tempdir's schema.  Package base carries its front page txt/README.md; package pkg
// builds on base, carries txt/pkg/, makes txt/pkg/README.md its front page, and maps
// txt/pkg/AGENTS.md to AGENTS.md.
static void ApmPkgTree() {
    tempstr root(atf_comp::Subst("$topdir"));
    ApmRunX("mkdir -p data/dev bin temp txt/pkg");
    ind_beg(algo::Dir_curs, dir, tempstr() << root << "/data/*") {
        if (dir.is_dir && strptr(dir.filename) != "dev") {
            ApmRunX(tempstr() << "ln -sfn " << strptr_ToBash(dir.pathname) << " data/" << dir.filename);
        }
    }ind_end;
    strptr own = " gitfile.ssim package.ssim pkgdep.ssim pkgkey.ssim pkgfile.ssim pkgkeyword.ssim pkgupstream.ssim readmefile.ssim ";
    ind_beg(algo::Dir_curs, file, tempstr() << root << "/data/dev/*.ssim") {
        if (algo::FindStr(own, tempstr() << " " << file.filename << " ") == -1) {
            ApmRunX(tempstr() << "ln -sfn " << strptr_ToBash(file.pathname) << " data/dev/");
        }
    }ind_end;
    tempstr fixture(algo::FileToString(tempstr() << root << "/test/apm/pkgfile.ssim", algo::FileFlags()));
    strptr table_list = "package pkgdep pkgkey pkgfile";
    ind_beg(algo::Word_curs, table, table_list) {
        tempstr rows;
        ind_beg(algo::Line_curs, line, fixture) {
            if (algo::StartsWithQ(line, tempstr() << "dev." << table << " ")) {
                rows << line << "\n";
            }
        }ind_end;
        algo::StringToFile(rows, atf_comp::TempPath(tempstr() << "data/dev/" << table << ".ssim"));
    }ind_end;
    algo::StringToFile("", atf_comp::TempPath("data/dev/pkgkeyword.ssim"));
    algo::StringToFile("", atf_comp::TempPath("data/dev/pkgupstream.ssim"));
    algo::StringToFile("", atf_comp::TempPath("data/dev/readmefile.ssim"));
    tempstr gitfile;
    gitfile << "dev.gitfile  gitfile:txt/README.md\n";
    gitfile << "dev.gitfile  gitfile:txt/pkg/AGENTS.md\n";
    gitfile << "dev.gitfile  gitfile:txt/pkg/README.md\n";
    algo::StringToFile(gitfile, atf_comp::TempPath("data/dev/gitfile.ssim"));
    algo::StringToFile("## Base\n", atf_comp::TempPath("txt/README.md"));
    algo::StringToFile("## Package front page\n", atf_comp::TempPath("txt/pkg/README.md"));
    algo::StringToFile("## Package guidance for agents\n", atf_comp::TempPath("txt/pkg/AGENTS.md"));
    tempstr acr;
    acr << "#!/bin/bash\nexec " << strptr_ToBash(atf_comp::Subst("$topdir/$bindir/acr"));
    acr << " -schema:" << strptr_ToBash(algo::GetFullPath(atf_comp::TempPath("data"))) << " \"$@\"\n";
    algo::StringToFile(acr, atf_comp::TempPath("bin/acr"));
    ApmRunX("chmod +x bin/acr");
    ApmRunX(atf_comp::Subst("ln -sfn $topdir/$bindir/acr_dm bin/acr_dm && ln -sfn $topdir/$bindir/apm bin/apm && ln -sfn $topdir/bin/update-gitfile bin/update-gitfile"));
}

// -----------------------------------------------------------------------------

// Push a package that maps a file of this tree to another path of its projection, and
// check what the origin holds and what apm -check reports:
// 1. Stand up the tree of package pkg (ApmPkgTree).
// 2. Push package pkg into a fresh origin, and log the exit code, every tracked file
//    and the origin's package rows.  Check that the mapped file lands at AGENTS.md,
//    that both of pkg's files go out at their own paths, that txt/README.md stays
//    base's, and that the origin marks pkg current and base not.
// 3. Write the origin's README.md as the regenerate stage would, commit, drop the
//    mapping and push again.  Check that the push deletes AGENTS.md and keeps README.md.
// 4. Give the definitions three faults: a mapping whose source is not in the tree, a
//    mapping onto a path the package carries from its own keys, and two carried
//    packages mapping different files to one path.  Check that apm -check exits 1 and
//    reports each.
// A push of pkg carries base too, and the origin's abt_md copies pkg's front page to
// README.md.
void atf_comp::comptest_apm_Pkgfile() {
    ApmPkgTree();
    ApmRunX("git init -q origin");
    int status = 0;
    (void)ApmRun("bin/apm pkg -push -origin:origin", status);
    atf_comp::Log(tempstr() << "apm.pkgfile_push" << Keyval("n", 1) << Keyval("exit", status));
    ApmPkgfileShow("origin");
    ind_beg(algo::FileLine_curs, line, atf_comp::TempPath("origin/data/dev/package.ssim")) {
        dev::Package package;
        if (dev::Package_ReadStrptrMaybe(package, line)) {
            atf_comp::Log(tempstr() << "apm.pkgfile_package" << Keyval("package", package.package) << Keyval("current", package.current));
        }
    }ind_end;
    algo::StringToFile("## Package front page\n", atf_comp::TempPath("origin/README.md"));
    ApmRunX("git -C origin add -A && git -C origin -c user.name=apm -c user.email=apm@localhost commit -q -m one");
    algo::StringToFile("", atf_comp::TempPath("data/dev/pkgfile.ssim"));
    (void)ApmRun("bin/apm pkg -push -origin:origin", status);
    atf_comp::Log(tempstr() << "apm.pkgfile_push" << Keyval("n", 2) << Keyval("exit", status));
    ApmPkgfileShow("origin");
    tempstr gitstatus = ApmRun("git -C origin status --short", status);
    ind_beg(algo::Line_curs, line, gitstatus) {
        if (ch_N(line) > 0) {
            atf_comp::Log(line);
        }
    }ind_end;
    tempstr pkgfile;
    pkgfile << "dev.pkgfile  pkgfile:base/AGENTS.md  gitfile:txt/README.md  comment:\"\"\n";
    pkgfile << "dev.pkgfile  pkgfile:pkg/AGENTS.md  gitfile:txt/pkg/AGENTS.md  comment:\"\"\n";
    pkgfile << "dev.pkgfile  pkgfile:pkg/llms.txt  gitfile:txt/pkg/llms.txt  comment:\"\"\n";
    pkgfile << "dev.pkgfile  pkgfile:pkg/txt/pkg/AGENTS.md  gitfile:txt/pkg/README.md  comment:\"\"\n";
    algo::StringToFile(pkgfile, atf_comp::TempPath("data/dev/pkgfile.ssim"));
    ApmRunX("echo 'dev.package  package:top  opensource:N  comment:\"\"' >> data/dev/package.ssim");
    ApmRunX("echo 'dev.pkgdep  pkgdep:top.pkg  soft:N  pkgdeptype:require  comment:\"\"' >> data/dev/pkgdep.ssim");
    tempstr check = ApmRun("bin/apm '(pkg|top)' -check", status);
    atf_comp::Log(tempstr() << "apm.pkgfile_check" << Keyval("exit", status));
    ind_beg(algo::Line_curs, line, check) {
        if (algo::StartsWithQ(line, "apm.pkgfile_")) {
            atf_comp::Log(line);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Log what apm -build left in temp/apm-build/pkg after the run named RUN, which built
// from commit SOURCE: its exit STATUS, the first line of txt/pkg/README.md, whether the
// build commit's subject names SOURCE, whether the gitinfo row names COMMIT, and each run
// of the stub bin/abt with its directory and arguments.
static void ApmBuildShow(strptr run, int status, strptr source, strptr commit) {
    int rc = 0;
    tempstr subject(algo::Trimmed(ApmRun("git -C temp/apm-build/pkg log -1 --format=%s", rc)));
    tempstr readme(algo::FileToString(atf_comp::TempPath("temp/apm-build/pkg/txt/pkg/README.md"), algo::FileFlags()));
    dev::Gitinfo gitinfo;
    tempstr row(algo::Trimmed(algo::FileToString(atf_comp::TempPath("temp/apm-build/pkg/data/dev/gitinfo.ssim"), algo::FileFlags())));
    bool rowq = dev::Gitinfo_ReadStrptrMaybe(gitinfo, row);
    atf_comp::Log(tempstr() << "apm.buildref" << Keyval("run", run) << Keyval("exit", status)
                  << "  readme:" << algo::strptr_ToSsim(Pathcomp(readme, "\nLL")));
    atf_comp::Check(tempstr() << run << ".subject", subject == tempstr() << "Build pkg from " << source ? strptr("source") : strptr(subject));
    atf_comp::Check(tempstr() << run << ".gitinfo", rowq && gitinfo.gitref == commit ? strptr("commit") : strptr(row));
    tempstr tools(algo::FileToString(atf_comp::TempPath("temp/abt.log"), algo::FileFlags()));
    ind_beg(algo::Line_curs, line, tools) if (ch_N(line) > 0) {
        atf_comp::Log(line);
    }ind_end;
    (void)algo::DeleteFile(atf_comp::TempPath("temp/abt.log"));
}

// Build package pkg from a commit other than HEAD with apm -build -ref, and from the tree
// as it stands without -ref, and check that each build holds its own source:
// 1. Stand up the tree of package pkg (ApmPkgTree), give pkg the stubs bin/amc,
//    bin/update-hdr, bin/atf_ci, bin/abt_md and bin/ai that the regenerate and build
//    stages run in the build repository, and a stub bin/abt that logs its directory and
//    arguments to temp/abt.log, and make the tree a git repository.
// 2. Commit txt/pkg/README.md as "one", then as "two", then write "three" and leave it
//    uncommitted.
// 3. Run apm pkg -build -ref:HEAD~1.  Check that it exits 0, that the build repository
//    holds "one", that its commit says "Build pkg from <HEAD~1>", that its gitinfo
//    row names HEAD~1, and that the tools stage ran the tree's abt in temp/apm-src.
// 4. Run apm pkg -build.  Check that the build repository holds "three", that its commit
//    names HEAD marked -dirty, that its gitinfo row names HEAD, and that the tools stage
//    ran the tree's abt in the tree.
void atf_comp::comptest_apm_BuildRef() {
    ApmPkgTree();
    algo::StringToFile("#!/bin/sh\nexit 0\n", atf_comp::TempPath("bin/stub"));
    algo::StringToFile("#!/bin/sh\necho 'report.abt  n_target:0  n_err:0'\n", atf_comp::TempPath("bin/ai"));
    tempstr abt;
    abt << "#!/bin/sh\ntop=$(cd \"$(dirname \"$0\")/..\" && pwd -P)\nhere=$(pwd -P)\n";
    abt << "echo \"apm.buildref_tools  dir:.${here#$top}  args:'$*'\" >> \"$top/temp/abt.log\"\n";
    algo::StringToFile(abt, atf_comp::TempPath("bin/abt"));
    ApmRunX("chmod +x bin/stub bin/ai bin/abt");
    ApmRunX("ln -s stub bin/amc");
    ApmRunX("ln -s stub bin/update-hdr");
    ApmRunX("ln -s stub bin/atf_ci");
    ApmRunX("ln -s stub bin/abt_md");
    tempstr gitfile(algo::FileToString(atf_comp::TempPath("data/dev/gitfile.ssim"), algo::FileFlags()));
    strptr bin_list = "abt abt_md acr acr_dm ai amc apm atf_ci stub update-gitfile update-hdr";
    ind_beg(algo::Word_curs, bin, bin_list) {
        gitfile << "dev.gitfile  gitfile:bin/" << bin << "\n";
    }ind_end;
    algo::StringToFile(gitfile, atf_comp::TempPath("data/dev/gitfile.ssim"));
    tempstr pkgkey(algo::FileToString(atf_comp::TempPath("data/dev/pkgkey.ssim"), algo::FileFlags()));
    pkgkey << "dev.pkgkey  pkgkey:pkg/dev.gitfile:bin/%  up:N  down:N  ref:N  exclude:N  stub:N  comment:''\n";
    algo::StringToFile(pkgkey, atf_comp::TempPath("data/dev/pkgkey.ssim"));
    algo::StringToFile("temp/\n", atf_comp::TempPath(".gitignore"));
    strptr commit_cmd = "git -c user.name=apm -c user.email=apm@localhost commit -q -m";
    ApmRunX("git init -q .");
    algo::StringToFile("## Front page one\n", atf_comp::TempPath("txt/pkg/README.md"));
    ApmRunX("git add -A");
    ApmRunX(tempstr() << commit_cmd << " one");
    algo::StringToFile("## Front page two\n", atf_comp::TempPath("txt/pkg/README.md"));
    ApmRunX("git add -A");
    ApmRunX(tempstr() << commit_cmd << " two");
    algo::StringToFile("## Front page three\n", atf_comp::TempPath("txt/pkg/README.md"));
    int status = 0;
    tempstr prev(algo::Trimmed(ApmRun("git rev-parse HEAD~1", status)));
    tempstr head(algo::Trimmed(ApmRun("git rev-parse HEAD", status)));
    (void)ApmRun("bin/apm pkg -build -ref:HEAD~1", status);
    ApmBuildShow("ref", status, prev, prev);
    (void)ApmRun("bin/apm pkg -build", status);
    ApmBuildShow("tree", status, tempstr() << head << "-dirty", head);
}
