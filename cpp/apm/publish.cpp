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
// Target: apm (exe) -- Algo Package Manager
// Exceptions: yes
// Source: cpp/apm/publish.cpp
//
// apm -publish, the one way a package leaves this tree: produce it in a fresh clone of
// its destination, regenerate and verify it, show the maintainer the delta, run the
// destination's CI, and push after a yes.  apm -build runs the same stages in an empty
// repository, with no destination.

#include "include/algo.h"
#include "include/apm.h"

#include "include/lib_cred.h"
#include "include/lib_git.h"

// Print the heading of stage NAME of apm action ACTION, so the run shows which step
// failed.
static void PrintStage(algo::strptr action, algo::strptr name) {
    prlog("");
    prlog("== apm." << action << "  " << name);
}

// -----------------------------------------------------------------------------

// Ask the maintainer QUESTION; true when the answer line begins with y.  End of input is a
// no, so a run with nobody at the terminal publishes nothing.
static bool AskYes(algo::strptr question) {
    prlog(question << " [y/N]");
    char buf[256];
    bool got = fgets(buf, sizeof(buf), stdin) != NULL;
    return got && (buf[0] == 'y' || buf[0] == 'Y');
}

// -----------------------------------------------------------------------------

// Run shell command CMD in directory DIR and return true when it exits 0.
static bool RunIn(algo::strptr dir, algo::strptr cmd) {
    tempstr line;
    line << "cd " << algo::strptr_ToBash(dir) << " && " << cmd;
    return algo::SysCmd(line, algo::FailokQ(true)) == 0;
}

// -----------------------------------------------------------------------------

// Put the token of destination PKGUPSTREAM in the environment as APM_TOKEN; false when
// its cred names one credd does not give.  A destination with no cred uses git's ssh agent.
// The token lives only while a stage talks to the origin, never during build and test.
static bool LoadToken(apm::FPkgupstream &pkgupstream) {
    bool ret = true;
    if (pkgupstream.cred != "") {
        algo::cstring value;
        algo::cstring err;
        ret = lib_cred::Fetch("apm", pkgupstream.cred, value, err);
        if (ret) {
            setenv("APM_TOKEN", Zeroterm(value), 1);
        } else {
            prerr("apm.publish_cred" << Keyval("cred", pkgupstream.cred) << Keyval("err", err)
                  << Keyval("comment", "credd gives no token for this destination; start credd or add the credential"));
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Run this tree's apm on PACKAGE with the action APM names already set; true on exit 0.
// DEST names the destination it acts on.
static bool RunApm(command::apm_proc &apm, apm::FPackage &package, algo::strptr dest) {
    apm.path = apm::GetOurApmPath();
    apm.cmd.package.expr = package.package;
    apm.cmd.dest = dest;
    return apm_Exec(apm) == 0;
}

// -----------------------------------------------------------------------------

// TRUE when the last report.abt line of build log LOG says n_err:0; ai exits 0 after a
// failed build, so abt's report is the verdict.
static bool BuildOkQ(algo::strptr log) {
    bool ret = false;
    ind_beg(algo::Line_curs, line, log) {
        if (StartsWithQ(line, "report.abt")) {
            ret = FindStr(line, "n_err:0 ") != -1 || EndsWithQ(line, "n_err:0");
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Print what the commit in clone DIR would publish: tree size, files added, changed and
// deleted against the origin's head per top directory, and every added file by name.
// Return the number of changed files.
static int ShowDelta(algo::strptr dir) {
    (void)algo::SysCmd(tempstr() << "git -C " << algo::strptr_ToBash(dir) << " add -A", algo::FailokQ(false));
    tempstr status(algo::SysEval(tempstr() << "git -C " << algo::strptr_ToBash(dir) << " diff --cached --name-status --no-renames", algo::FailokQ(false), 1024*1024*64));
    tempstr tree(algo::SysEval(tempstr() << "git -C " << algo::strptr_ToBash(dir) << " ls-files", algo::FailokQ(false), 1024*1024*64));
    int ntree = 0;
    ind_beg(algo::Line_curs, line, tree) if (ch_N(line) > 0) {
        ntree++;
    }ind_end;
    apm::delta_RemoveAll();
    int nchange = 0;
    ind_beg(algo::Line_curs, line, status) if (ch_N(line) > 2) {
        algo::strptr path = Pathcomp(line, "\tLR");
        algo::strptr top = FindChar(path, '/') == -1 ? algo::strptr(".") : Pathcomp(path, "/LL");
        apm::FDelta &delta = apm::ind_delta_GetOrCreate(top);
        delta.nadd += line[0] == 'A';
        delta.nmod += line[0] == 'M';
        delta.ndel += line[0] == 'D';
        nchange++;
    }ind_end;
    prlog("apm.publish_tree  files:" << ntree << "  delta:" << nchange);
    ind_beg(apm::_db_delta_curs, delta, apm::_db) {
        prlog("apm.publish_delta" << Keyval("dir", delta.delta) << Keyval("added", delta.nadd)
              << Keyval("changed", delta.nmod) << Keyval("deleted", delta.ndel));
    }ind_end;
    ind_beg(algo::Line_curs, line, status) if (StartsWithQ(line, "A\t")) {
        prlog("apm.publish_new" << Keyval("file", Pathcomp(line, "\tLR")));
    }ind_end;
    apm::delta_RemoveAll();
    return nchange;
}

// -----------------------------------------------------------------------------

// Build and install, in the current directory SRC, the tools that the produce and regenerate
// stages run through SRC's bin/: apm (the push), acr and acr_dm (the push's script and
// update-gitfile), amc, src_ed (update-hdr), abt_md and acr_compl (abt_md's command check),
// and atf_ci (the bootstrap scripts).
// So the projection of SRC is regenerated by generators built from SRC, never by an older
// build.  The build runs HERE's abt by absolute path, which first rebuilds SRC's abt when it
// is older than SRC's sources; on a built tree it builds nothing.  A failed build prints
// apm.tools_fail with the build log.  Return true on success.
static bool BuildToolsMaybe(apm::FPackage &package, algo::strptr here) {
    tempstr log(DirFileJoin(algo::GetCurDir(), "temp/apm.tools.log"));
    command::abt_proc abt;
    abt.path = DirFileJoin(here, "bin/abt");
    abt.cmd.target.expr = "apm|acr|acr_dm|amc|src_ed|abt_md|acr_compl|atf_ci";
    abt.cmd.build = true;
    abt.cmd.install = true;
    abt.proc.fstdout << ">" << log;
    abt.proc.fstderr = ">&1";
    bool ok = algo::CreateDirRecurse("temp", false);
    ok = ok && abt_Exec(abt) == 0;
    if (!ok) {
        prerr("apm.tools_fail" << Keyval("package", package.package) << Keyval("dir", algo::GetCurDir()) << Keyval("log", log)
              << Keyval("comment", "the tools that regenerate the package do not build from its source"));
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Make git checkout DIR hold PACKAGE as DEST's destination would after a push, and build
// it there, in four stages: tools (build SRC's generators, BuildToolsMaybe), produce (push
// the projection of SRC, a checkout of this repository), regenerate (amc, update-hdr, the
// bootstrap scripts, abt_md's README.md with SRC's binaries, which DIR reaches through its
// build/release) and
// build (DIR's own binaries), each printed under ACTION.  Return true when all succeed.
// Every other page keeps SRC's render, inline commands included: they read rows the
// package leaves out (the kapi table, the command pages), and a render here empties them.
// The stages that read the source (the tools, the push, the source commit, the gitinfo row)
// run with SRC as the current directory; SRC is this tree, or the clone of a commit
// (CloneSourceMaybe).  The build compiles through this tree's gcache, linked from DIR, so a
// fresh repository does not recompile every source.  With COMMIT, commit the regenerated
// projection before the build as "Build <package> from <source>" (source commit, marked
// -dirty), dated as the source; a failed build rewrites the subject to "Failed build of
// <package>".  -publish commits later and passes false.
static bool ProduceBuild(algo::strptr action, apm::FPackage &package, algo::strptr dest, algo::strptr dir, algo::strptr src, bool commit) {
    tempstr here(algo::GetCurDir());
    algo_lib::PushDir(src);
    PrintStage(action, "tools");
    bool ok = BuildToolsMaybe(package, here);
    if (ok) {
        PrintStage(action, "produce");
        command::apm_proc apm;
        apm.cmd.push = true;
        apm.cmd.l = true;
        apm.cmd.origin = dir;
        ok = RunApm(apm, package, dest);
    }
    if (ok) {
        PrintStage(action, "regenerate");
        // DIR has no tools of its own yet, and amc and update-hdr call each other through bin/,
        // so link DIR's build/release to SRC's, which the tools stage built, for this stage.
        ok = RunIn(dir, tempstr() << "mkdir -p build && rm -rf build/release && ln -s "
                   << algo::strptr_ToBash(DirFileJoin(src, "build/release")) << " build/release");
        // acr rewrites every ssimfile canonically, as the destination's normalize_acr citest
        // does; the push leaves a repo-local table's rows as the origin wrote them
        ok = ok && RunIn(dir, "bin/acr -query:% -write:Y -report:N -print:N");
        ok = ok && RunIn(dir, "bin/amc -report:N");
        ok = ok && RunIn(dir, "bin/update-hdr");
        // the bootstrap scripts compile the sources the package's targets list, which differ
        // from this tree's (a dmmeta.cppsplit file another package carries)
        command::atf_ci_proc atf_ci;
        atf_ci.cmd.citest.expr = "bootstrap";
        atf_ci.cmd.check_clean = false;
        ok = ok && RunIn(dir, atf_ci_ToCmdline(atf_ci));
        // README.md is abt_md's copy of the current package's readmefile, and the push marked
        // PACKAGE current in the projection
        ok = ok && RunIn(dir, tempstr() << "bin/abt_md -readmefile:" << algo::strptr_ToBash(package.readmefile) << " -evalcmd:N");
        // amc writes files the projection did not carry (a namespace's ts module); the
        // destination's gitfile citest lists every tracked file, so list them before the commit
        ok = ok && RunIn(dir, "git add -A -N . && PATH=bin:$PATH bin/update-gitfile");
        (void)RunIn(dir, "rm -f build/release");
    }
    if (ok && commit) {
        PrintStage(action, "commit");
        tempstr source(algo::Trimmed(algo::SysEval("git describe --always --dirty --abbrev=40 --exclude='*'", algo::FailokQ(true))));
        tempstr msg;
        msg << "Build " << package.package << " from " << source;
        // The commit takes the source commit's date so one source makes one commit and a release
        // tree packs the same bytes; apm is the author, since a CI runner has no git identity.
        tempstr date(algo::Trimmed(algo::SysEval("git log -1 --format=%cI HEAD", algo::FailokQ(true))));
        tempstr env;
        if (date != "") {
            env << "GIT_AUTHOR_DATE=" << algo::strptr_ToBash(date) << " GIT_COMMITTER_DATE=" << algo::strptr_ToBash(date) << " ";
        }
        ok = RunIn(dir, tempstr() << "git add -A && " << env << "git -c user.name=apm -c user.email=apm@localhost commit -q -m " << algo::strptr_ToBash(msg));
    }
    if (ok && commit) {
        // The clone records this tree's commit so abt stamps it into every binary.  Add the row
        // after the commit, so the commit's files stay the package's source.
        dev::Gitinfo gitinfo = lib_git::GetTreeGitinfo("data");
        if (ch_N(gitinfo.gitref) > 0) {
            cstring row;
            dev::Gitinfo_Print(gitinfo, row);
            StringToFile(tempstr() << row << eol, DirFileJoin(dir, "data/dev/gitinfo.ssim"), algo::FileFlags());
        }
    }
    if (ok) {
        PrintStage(action, "build");
        if (algo::DirectoryQ(DirFileJoin(here, ".gcache/"))) {
            ok = RunIn(dir, tempstr() << "ln -sfn " << algo::strptr_ToBash(DirFileJoin(here, ".gcache")) << " .gcache");
        }
        // ai exits nonzero when abt cannot start, leaving BuildOkQ the log of a build that never
        // ran; a build that failed to compile exits 0 and the report says so.  Both must pass.
        tempstr log("temp/apm.ai.log");
        ok = ok && RunIn(dir, "mkdir -p temp && bin/ai > temp/apm.ai.log 2>&1");
        ok = ok && BuildOkQ(algo::FileToString(DirFileJoin(dir, log)));
        // a package that builds abt_ts carries its TypeScript source, and its bundle is part of the
        // build
        if (ok && algo::FileQ(DirFileJoin(dir, "bin/abt_ts"))) {
            log = "temp/apm.abt_ts.log";
            ok = RunIn(dir, tempstr() << "bin/abt_ts -build > " << log << " 2>&1");
        }
        if (!ok) {
            prerr("apm.build_fail" << Keyval("package", package.package) << Keyval("log", DirFileJoin(dir, log))
                  << Keyval("comment", "the package does not build from its projection"));
        }
        // the subject "Build <package> from <source>" says the tree is current, and tools build
        // nothing again on its word, so a failed build takes it back
        if (!ok && commit) {
            (void)RunIn(dir, tempstr() << "git -c user.name=apm -c user.email=apm@localhost commit -q --amend -m "
                        << algo::strptr_ToBash(tempstr() << "Failed build of " << package.package));
        }
    }
    algo_lib::PopDir();
    return ok;
}

// -----------------------------------------------------------------------------

// Publish the selected package to the dev.pkgupstream row -dest names: produce it in a
// fresh clone of the origin, regenerate, verify, show the delta, push after a yes.  A
// failing stage stops the run and leaves the clone under temp/apm-publish as found; -dry_run
// stops before the question.  Stages:
// - check: apm -check over this tree;
// - clone: the origin fresh, at the destination's baseref, so the push loses nothing newer;
// - tools: abt builds the tools the next two stages run, where out of date (BuildToolsMaybe);
// - produce: apm -push of this tree's projection into the clone;
// - regenerate: amc, update-hdr, the bootstrap scripts and the README.md copy, with this tree's binaries;
// - build: ai in the clone;
// - docs: the clone's abt_md; secrets: the clone's secret badlines;
// - show: tree size and delta against the origin's head;
// - commit: a local commit in the clone;
// - ci: the destination's own CI on that commit;
// - push, after a yes, with the destination's credd token;
// - reset: record the pushed commit as the destination's baseref.
void apm::Main_Publish() {
    apm::FPackage *package = NULL;
    ind_beg(_db_zd_sel_package_curs, sel, _db) if (!package && Regx_Match(_db.cmdline.package, sel.package)) {
        package = &sel;
    }ind_end;
    vrfy(package, "apm.publish  comment:'select one package'");
    apm::FPkgupstream *pkgupstream = GetPkgupstream(*package);
    vrfy(pkgupstream, tempstr() << "apm.publish_nodest" << Keyval("package", package->package)
         << Keyval("comment", "the package has no destination; -reset -dest:<name> -origin:<url> creates one"));
    tempstr dest(dest_Get(*pkgupstream));
    tempstr dir(DirFileJoin(algo::GetCurDir(), tempstr() << "temp/apm-publish/" << pkgupstream->pkgupstream));
    prlog("apm.publish" << Keyval("package", package->package) << Keyval("dest", dest)
          << Keyval("origin", pkgupstream->origin) << Keyval("baseref", pkgupstream->baseref) << Keyval("clone", dir));
    // the check fetches the origin to compare with the last sync, so load the token before it
    // and drop it after the clone
    bool ok = LoadToken(*pkgupstream);
    if (ok) {
        PrintStage("publish", "check");
        command::apm_proc apm;
        apm.cmd.check = true;
        ok = RunApm(apm, *package, dest);
    }
    if (ok) {
        PrintStage("publish", "clone");
        tempstr cmd;
        cmd << "rm -rf " << algo::strptr_ToBash(dir) << " && mkdir -p " << algo::strptr_ToBash(GetDirName(dir))
            << " && " << apm::GitCmd() << " clone -q " << algo::strptr_ToBash(pkgupstream->origin) << " " << algo::strptr_ToBash(dir);
        ok = algo::SysCmd(cmd, algo::FailokQ(true)) == 0;
    }
    unsetenv("APM_TOKEN");
    if (ok) {
        algo_lib::PushDir(dir);
        tempstr head(apm::RevParseMaybe("HEAD"));
        algo_lib::PopDir();
        ok = pkgupstream->baseref == "" || pkgupstream->baseref == head;
        if (!ok) {
            prerr("apm.origin_moved" << Keyval("baseref", pkgupstream->baseref) << Keyval("head", head)
                  << Keyval("comment", "the origin is not at the last sync; run apm -update first"));
        }
    }
    if (ok) {
        ok = ProduceBuild("publish", *package, dest, dir, algo::GetCurDir(), false);
    }
    if (ok) {
        PrintStage("publish", "docs");
        ok = RunIn(dir, "bin/abt_md");
    }
    if (ok) {
        PrintStage("publish", "secrets");
        ok = RunIn(dir, "bin/src_ed -check:badline -badline:'secret_%'");
    }
    int nchange = 0;
    if (ok) {
        PrintStage("publish", "show");
        nchange = ShowDelta(dir);
        prlog("apm.publish_diff" << Keyval("cmd", tempstr() << "git -C " << dir << " diff HEAD~1"));
    }
    // commit the candidate in the clone before the gate, because the destination's CI refuses
    // a dirty tree; the commit stays local
    if (ok && nchange > 0) {
        tempstr msg;
        msg << "Sync " << package->package << " from " << RevParseMaybe("HEAD");
        ok = RunIn(dir, tempstr() << "git commit -q -m " << algo::strptr_ToBash(msg));
    }
    // The gate is the build-and-test step of the destination's CI, so a passing push passes there
    // (valgrind memcheck excluded).  The log goes beside the clone.
    if (ok && nchange > 0) {
        PrintStage("publish", "ci");
        tempstr log(tempstr() << dir << ".ci.log");
        ok = RunIn(dir, tempstr() << "bin/normalize > " << algo::strptr_ToBash(log) << " 2>&1"
                   << " && bin/atf_ci -cijob:" << algo::strptr_ToBash("comp-0|comp-1|comp-2|comp-3")
                   << " >> " << algo::strptr_ToBash(log) << " 2>&1");
        if (!ok) {
            prerr("apm.publish_ci" << Keyval("log", log)
                  << Keyval("comment", "the destination's CI fails on the clone"));
        }
    }
    bool go = ok && !_db.cmdline.dry_run && nchange > 0;
    tempstr pushed;
    if (go) {
        PrintStage("publish", "push");
        algo_lib::PushDir(dir);
        pushed = apm::RevParseMaybe("HEAD");
        algo_lib::PopDir();
        tempstr branch(Trimmed(algo::SysEval(tempstr() << "git -C " << algo::strptr_ToBash(dir) << " rev-parse --abbrev-ref HEAD", algo::FailokQ(true))));
        go = AskYes(tempstr() << "Push " << pushed << " to " << pkgupstream->origin << " branch " << branch << "?");
        if (go) {
            ok = LoadToken(*pkgupstream);
            go = ok;
        }
        if (go) {
            tempstr remote(lib_git::GetRemote(dir, branch));
            go = RunIn(dir, tempstr() << apm::GitCmd() << " push -q " << algo::strptr_ToBash(remote) << " HEAD:" << algo::strptr_ToBash(branch));
            ok = go;
        }
    }
    if (go) {
        PrintStage("publish", "reset");
        command::apm_proc apm;
        apm.cmd.reset = true;
        apm.cmd.ref = pushed;
        apm.cmd.origin = pkgupstream->origin;
        ok = RunApm(apm, *package, dest);
        prlog("apm.publish_done" << Keyval("commit", pushed)
              << Keyval("comment", "commit the dev.pkgupstream row this tree now carries"));
    }
    unsetenv("APM_TOKEN");
    if (!ok) {
        algo_lib::_db.exit_code = 1;
    }
}

// -----------------------------------------------------------------------------

// Check out COMMIT of this repository at SRC, a clone that borrows this repository's
// objects, and give it a build of its own: build/release links to a directory of the clone
// named like this tree's build/release target, and .gcache links to this tree's gcache when
// there is one, so the tools stage compiles the commit's tools through the cache.  Nothing
// links into this tree's build, so the commit's projection is regenerated by the commit's
// tools.  A clone, since a git worktree would write under .git, which a sandboxed task
// cannot.  Return true on success; a failure prints apm.build_source.
static bool CloneSourceMaybe(algo::strptr commit, algo::strptr src) {
    tempstr here(algo::GetCurDir());
    (void)algo::RemDirRecurse(src, true);
    bool ok = algo::SysCmd(tempstr() << "git clone -q --shared --no-checkout . " << algo::strptr_ToBash(src), algo::FailokQ(true)) == 0;
    ok = ok && algo::SysCmd(tempstr() << "git -C " << algo::strptr_ToBash(src) << " -c advice.detachedHead=false checkout -q --detach "
                            << algo::strptr_ToBash(commit), algo::FailokQ(true)) == 0;
    // the push writes its scratch files under temp/
    ok = ok && algo::CreateDirRecurse(DirFileJoin(src, "temp"), false);
    // abt takes the build's uname, compiler and arch from the name build/release links to
    tempstr target(algo::StripDirName(algo::ReadLink(DirFileJoin(here, "build/release"))));
    tempstr builddir(DirFileJoin(src, tempstr() << "build/" << (target == "" ? strptr("release") : strptr(target))));
    ok = ok && algo::CreateDirRecurse(builddir, false);
    if (ok && target != "") {
        ok = symlink(Zeroterm(target), Zeroterm(tempstr(DirFileJoin(src, "build/release")))) == 0;
    }
    if (ok && algo::DirectoryQ(DirFileJoin(here, ".gcache/"))) {
        tempstr cache(DirFileJoin(here, ".gcache"));
        ok = symlink(Zeroterm(cache), Zeroterm(tempstr(DirFileJoin(src, ".gcache")))) == 0;
    }
    if (!ok) {
        prerr("apm.build_source" << Keyval("commit", commit) << Keyval("dir", src)
              << Keyval("comment", "cannot check out the commit -ref names; its output is above"));
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Build each selected package from nothing in an empty repository under
// temp/apm-build/<package>, with the stages of -publish.  The source is this tree as it
// stands, or with -ref the commit it names, checked out under temp/apm-src
// (CloneSourceMaybe), whatever this tree's HEAD and changes.  Either way the tools stage
// builds the source's own generators first, and on a built tree finds nothing to do.  The
// CI job sdk runs it for every package leaving this tree.  A failure sets the exit code
// and the others still build; a selection matching no package fails; -dry_run prints the
// plan.
void apm::Main_Build() {
    bool found = false;
    tempstr src(algo::GetCurDir());
    bool ok_src = true;
    if (_db.cmdline.ref != "") {
        tempstr commit(apm::RevParseMaybe(_db.cmdline.ref));
        vrfy(commit != "", tempstr() << "apm.badref" << Keyval("ref", _db.cmdline.ref)
             << Keyval("comment", "-ref names no commit of this repository"));
        src = DirFileJoin(algo::GetCurDir(), "temp/apm-src");
        prlog("apm.build_source" << Keyval("commit", commit) << Keyval("dir", src));
        ok_src = _db.cmdline.dry_run || CloneSourceMaybe(commit, src);
    }
    ind_beg(_db_zd_sel_package_curs, package, _db) if (Regx_Match(_db.cmdline.package, package.package)) {
        found = true;
        tempstr dir(DirFileJoin(algo::GetCurDir(), tempstr() << "temp/apm-build/" << package.package));
        prlog("apm.build" << Keyval("package", package.package) << Keyval("dir", dir));
        tempstr cmd;
        cmd << "rm -rf " << algo::strptr_ToBash(dir) << " && mkdir -p " << algo::strptr_ToBash(dir)
            << " && git -C " << algo::strptr_ToBash(dir) << " init -q";
        bool ok = ok_src;
        if (ok && !_db.cmdline.dry_run) {
            ok = algo::SysCmd(cmd, algo::FailokQ(true)) == 0;
            ok = ok && ProduceBuild("build", package, "", dir, src, true);
        }
        if (!ok) {
            algo_lib::_db.exit_code = 1;
        }
    }ind_end;
    if (!found) {
        prerr("apm.build" << Keyval("package", _db.cmdline.package.expr) << Keyval("comment", "no package matches"));
        algo_lib::_db.exit_code = 1;
    }
}
