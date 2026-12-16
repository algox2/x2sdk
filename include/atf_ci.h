// Copyright (C) 2024-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2023 Astra
// Copyright (C) 2017-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: atf_ci (exe) -- Normalization tests (see citest table)
// Exceptions: yes
// Header: include/atf_ci.h
//

#include "include/algo.h"
#include "include/gen/atf_ci_gen.h"
#include "include/gen/atf_ci_gen.inl.h"

#include "include/lib_ctype.h"

namespace atf_ci { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/atf_ci/comp-0.cpp
    //

    // Run the comptests tagged cijob:comp-0 (see RunCompShard for how the suite is cut).
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_atf_comp_0(); // atfdb.citest:atf_comp_0

    // -------------------------------------------------------------------
    // cpp/atf_ci/comp-1.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_atf_amc(); // atfdb.citest:atf_amc

    // Indent any .json files under ts/.
    // void citest_check_json(); // atfdb.citest:check_json
    // void citest_atf_unit(); // atfdb.citest:atf_unit

    // Run the comptests whose cijob field names CIJOB, one share of the component
    // tests, capturing their output when the run captures.
    // The comptests take over forty minutes in one job, so each comptest's cijob
    // field names one of five jobs that run side by side, comp-0 to comp-4.  comp-1
    // also runs the unit, amc and editor citests, and comp-3 runs the tutorials.  The
    // tests are assigned by measured runtime, those citests counted, longest first
    // onto the job with the least, about eleven minutes of tests per job.  Each
    // comptest runs with the C++ programs and with every impl that passes it.
    void RunCompShard(strptr cijob);

    // Run the comptests tagged cijob:comp-1 (see RunCompShard for how the suite is cut).
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_atf_comp_1(); // atfdb.citest:atf_comp_1

    // Move a numbered stream through every shape an ams lane can take, then through the
    // same shapes past a reader too slow to keep up.
    // Three independent choices make a lane's shape: where a message goes (one lane every
    // reader shares, or a lane per reader), how it travels (inline, or as a reference to a
    // chunk of the writer's message board), and how a waiting party is woken (the poll
    // loop finds the data, or a signal delivers it).  ams_sendtest checks each arrival
    // against its position, so a wrong reference, reused chunk or wrapped ring shows as a
    // payload mismatch.
    // A reader pausing 200 microseconds per message falls behind, and its lane is an order
    // smaller than the stream.  A non-blocking send is refused, and the run must count and
    // retry the refusals and still deliver every message to every reader; a blocking send
    // waits for room and is never refused.  Both end on the message count.
    // Then a shm channel per reader on the lane shapes: a flow inside the lane whose limit
    // follows its reader's read count, so each reader paces the writer.
    // The last pass checks the writer's wake.  Earlier passes send from a recurring timer,
    // which hides a missing wake; in park mode the writer sleeps when refused, and a
    // missing wake stops the run.
    // void citest_ams_sendtest(); // atfdb.citest:ams_sendtest

    // Runs in sandbox
    // void citest_acr_ed_ssimfile(); // atfdb.citest:acr_ed_ssimfile

    // Runs in sandbox
    // void citest_acr_ed_ssimdb(); // atfdb.citest:acr_ed_ssimdb

    // Runs in sandbox
    // void citest_acr_ed_unittest(); // atfdb.citest:acr_ed_unittest

    // Runs in sandbox
    // void citest_acr_ed_target(); // atfdb.citest:acr_ed_target

    // Runs in sandbox
    //
    // A table created now is listed by its namespace's page with no regeneration,
    // because the list comes from dmmeta.ssimfile when the page is asked for.
    // void citest_doc_after_ssimfile_is_added(); // atfdb.citest:doc_after_ssimfile_is_added

    // Check that each citest function lives in the file matching its cijob.
    // Expected: citest:xyz with cijob:zzz → function citest_xyz in cpp/atf_ci/zzz.cpp
    // TODO: make this table-driven, with table describing all function contraints
    // void citest_check_citest(); // atfdb.citest:check_citest

    // -------------------------------------------------------------------
    // cpp/atf_ci/comp-2.cpp
    //

    // Run the comptests tagged cijob:comp-2 (see RunCompShard for how the suite is cut).
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_atf_comp_2(); // atfdb.citest:atf_comp_2

    // -------------------------------------------------------------------
    // cpp/atf_ci/comp-3.cpp
    //

    // Run the comptests tagged cijob:comp-3 (see RunCompShard for how the suite is cut).
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_atf_comp_3(); // atfdb.citest:atf_comp_3

    // Evaluate the tutorials' inline commands, which the readme citest of the
    // normalize job leaves alone: they rebuild a sample program with acr_ed -write
    // and take most of a whole-tree abt_md pass.  A tutorial whose output moved
    // leaves the file modified, and the job fails on it.
    // void citest_readme_tut(); // atfdb.citest:readme_tut

    // -------------------------------------------------------------------
    // cpp/atf_ci/comp-4.cpp
    //

    // Run the comptests tagged cijob:comp-4 (see RunCompShard for how the suite is cut).
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_atf_comp_4(); // atfdb.citest:atf_comp_4

    // -------------------------------------------------------------------
    // cpp/atf_ci/coverage-0.cpp
    //

    // Build every target with the coverage cfg, as the first citest of a coverage
    // job.  atf_ci is the one place that builds the coverage binaries.  No -install,
    // so bin/ keeps pointing at the release build; the citests reach the instrumented
    // binaries through -bindir:build/coverage.
    void BuildCoverage();

    // Directory that holds the line counts of coverage job CIJOB: what its last
    // citest writes, what CI uploads, and what covfinal merges.
    tempstr CovJobDir(strptr cijob);

    // Turn the profile data of the running citest's job into line counts, as the last
    // citest of a coverage job.  atf_cov runs gcov over each temp/cov/<citest>.d, adds
    // the counts up, and writes one .cov.ssim per source into CovJobDir, beside the
    // commit the counts measure, which covfinal compares with its own checkout.  The
    // floors are not checked here, because one job measures a part of the suite.
    void RunCovGcov();

    // First citest of the coverage-0 job: build the coverage binaries.
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_cov_prep_0(); // atfdb.citest:cov_prep_0

    // Run the C++ unit-test suite against the coverage build so unit-tested
    // library functions are credited.  atf_unit spawns no children, so naming
    // the instrumented binary directly is enough; GCC_PROFILE_DIR routes its
    // gcda.  perf_secs:0 skips the timing benchmarks.
    // void citest_atf_unit_cov(); // atfdb.citest:atf_unit_cov

    // Run the comptests whose comptest.coverage names CIJOB against the coverage
    // build: cfg:coverage makes atf_comp's $bindir = build/coverage, and the gcda
    // land in the covdir RunCiTest exported via GCC_PROFILE_DIR.
    // comptest.coverage splits the suite, which takes about 27 minutes in one job,
    // over coverage-0 (beside the unit tests), coverage-2 and coverage-3, by measured
    // runtime, longest first onto the job with the least.
    void RunCompCov(strptr cijob);

    // Run the comptests tagged coverage:coverage-0 against the coverage build.
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_atf_comp_cov(); // atfdb.citest:atf_comp_cov

    // Last citest of the coverage-0 job: its line counts, for covfinal.
    // void citest_cov_gcov_0(); // atfdb.citest:cov_gcov_0

    // -------------------------------------------------------------------
    // cpp/atf_ci/coverage-1.cpp
    //

    // First citest of the coverage-1 job: build the coverage binaries.
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_cov_prep_1(); // atfdb.citest:cov_prep_1

    // Last citest of the coverage-1 job: its line counts, for covfinal.
    // void citest_cov_gcov_1(); // atfdb.citest:cov_gcov_1

    // -------------------------------------------------------------------
    // cpp/atf_ci/coverage-2.cpp
    //

    // First citest of the coverage-2 job: build the coverage binaries.
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_cov_prep_2(); // atfdb.citest:cov_prep_2

    // Run the comptests tagged coverage:coverage-2 against the coverage build
    // (see RunCompCov for how the suite is cut).
    // void citest_atf_comp_cov_2(); // atfdb.citest:atf_comp_cov_2

    // Last citest of the coverage-2 job: its line counts, for covfinal.
    // void citest_cov_gcov_2(); // atfdb.citest:cov_gcov_2

    // -------------------------------------------------------------------
    // cpp/atf_ci/coverage-3.cpp
    //

    // First citest of the coverage-3 job: build the coverage binaries.
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_cov_prep_3(); // atfdb.citest:cov_prep_3

    // Run the comptests tagged coverage:coverage-3 against the coverage build
    // (see RunCompCov for how the suite is cut).
    // void citest_atf_comp_cov_3(); // atfdb.citest:atf_comp_cov_3

    // Last citest of the coverage-3 job: its line counts, for covfinal.
    // void citest_cov_gcov_3(); // atfdb.citest:cov_gcov_3

    // -------------------------------------------------------------------
    // cpp/atf_ci/covfinal.cpp
    //

    // Merge the line counts of every coverage job into one measurement, write the
    // reports, and check each target against dev.tgtcov (or, with -capture,
    // rebaseline dev.tgtcov + dev.uncovfunc).  A coverage job is a cijob with a
    // citest marked gcov, and its counts are in CovJobDir.
    // In CI the counts arrive as the artifacts of the pipeline's coverage jobs.  A
    // local run finds whatever an earlier run left in temp/cov, possibly another
    // commit's, so each job stamps the commit it measured, and a directory whose stamp
    // is missing or names another commit fails the run before anything is merged.
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_cov_finalize(); // atfdb.citest:cov_finalize

    // -------------------------------------------------------------------
    // cpp/atf_ci/main.cpp
    //
    bool CaptureQ();

    // Compare the current `git ls-files -m` snapshot with the previous one in
    // atf_ci::_db.modfiles, report the newly modified files, and update modfiles to
    // the current snapshot, so a test is charged only for its own dirt.  Return TRUE
    // if no new modifications.  On drift, also set exit_code (like CheckNoDir) so a
    // caller that discards the return, such as a sandboxed citest, still fails the run.
    bool CheckCleanDirs();

    // Check that DIR is not generated by the test
    void CheckNoDir(strptr dir);
    algo::UnTime FileAtime(algo::strptr fname);

    // Return max. access time of all files in directory DIRNAME, as recursively
    // calculated. This is different from the directory access time.
    algo::UnTime DirAtime(algo::strptr dirname);

    // Compare contents of file `outfname` with the reference file.
    // Any difference = error
    void CompareOutput(strptr outfname);

    // Two modes: -cleanup removes the credentials this checkout installed, and
    // anything else runs the selected citests.
    // The scrub skips the citest prologue, -check_clean included: a run refuses a
    // dirty tree, and a job that modified the tree, as most do, would otherwise leave
    // its credential on the runner.  The scrub reads its record under temp/ and
    // writes nothing to the tree.  Both modes take the lockfile, so a scrub cannot
    // land while a run that installed a credential still uses it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:atf_ci

    // -------------------------------------------------------------------
    // cpp/atf_ci/memcheck-0.cpp
    //

    // First citest of the memcheck-0 job: build every target with the memcheck cfg.
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_mem_prep_0(); // atfdb.citest:mem_prep_0

    // Run the comptests tagged memcheck:memcheck-0 under valgrind (see
    // RunMemcheckShard for how the suite is cut).
    // void citest_atf_comp_mem_0(); // atfdb.citest:atf_comp_mem_0

    // -------------------------------------------------------------------
    // cpp/atf_ci/memcheck-1.cpp
    //

    // First citest of the memcheck-1 job: build every target with the memcheck cfg.
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_mem_prep_1(); // atfdb.citest:mem_prep_1

    // Run the comptests tagged memcheck:memcheck-1 under valgrind (see
    // RunMemcheckShard for how the suite is cut).
    // void citest_atf_comp_mem_1(); // atfdb.citest:atf_comp_mem_1

    // -------------------------------------------------------------------
    // cpp/atf_ci/memcheck-2.cpp
    //

    // First citest of the memcheck-2 job: build every target with the memcheck cfg.
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_mem_prep_2(); // atfdb.citest:mem_prep_2

    // Run the comptests tagged memcheck:memcheck-2 under valgrind (see
    // RunMemcheckShard for how the suite is cut).
    // void citest_atf_comp_mem_2(); // atfdb.citest:atf_comp_mem_2

    // -------------------------------------------------------------------
    // cpp/atf_ci/memcheck.cpp
    //

    // First memcheck citest: build every target with the memcheck cfg, which is
    // release with valgrind's client requests compiled in.  The requests let a checker
    // account for the records inside an amc pool, and cost a dozen instructions on
    // every allocation and free, so the shipped configuration omits them.  The
    // optimization stays identical to release, so the binary a checker examines is
    // generated as the shipped one is.
    // No -install, so bin/ keeps pointing at the release build; the run reaches the
    // annotated binaries through atf_comp's -cfg:memcheck.  Each shard's first citest
    // calls this, and the build cache makes that a few seconds on a warm runner.
    void BuildMemcheck();

    // Run one shard of the comptests under valgrind memcheck against the annotated
    // build that BuildMemcheck produced.  CIJOB names the shard: atf_comp runs the
    // comptests whose memcheck field carries it.
    // One job running every comptest under valgrind took 47 minutes while every other
    // job finished inside 20, so the suite is cut by target into three jobs of about
    // 15 minutes.
    void RunMemcheckShard(strptr cijob);

    // -------------------------------------------------------------------
    // cpp/atf_ci/normalize.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_checkclean(); // atfdb.citest:checkclean

    // Delete files that haven't been accessed in the last couple days
    // void citest_cleantemp(); // atfdb.citest:cleantemp

    // Regenerate dev.gitfile from the git index, then check each tracked file against
    // the filesystem and the dev.gitpath patterns.  The patterns state where each kind
    // of file lives (cpp/%.cpp, include/%.h, bin/%), so a script committed as
    // cpp/ctxledger/run.sh matches none, is reported, and fails the citest.  A pattern
    // may match no file, because the openacr package carries every pattern into a tree
    // that holds part of this one.
    // A deny pattern refuses the files it matches, whatever else matches them.  A
    // pattern has no negation, so test/%.sh with deny:Y states "no .sh" among test/%.
    // A tracked source under cpp/ needs a dev.targsrc row: a .cpp no target compiles, such as
    // the file of a dmmeta.cppsplit row without its row, fails the link of its users.
    // void citest_gitfile(); // atfdb.citest:gitfile
    // void citest_scanreadme(); // atfdb.citest:scanreadme
    // void citest_quickreadme(); // atfdb.citest:quickreadme
    // void citest_ssimfile(); // atfdb.citest:ssimfile

    // Check that data/dev/gitinfo.ssim holds no row, and fail naming the row when it
    // does.  apm -build writes the release commit into a release tree's gitinfo.ssim,
    // and abt takes that row over git.  A row that merges would stamp that one commit
    // into every checkout's binaries.  A checkout names its commit through git, so a
    // row in its file is a leak from a release tree.
    // void citest_gitinfo(); // atfdb.citest:gitinfo

    // Fail when a defined term spells the name of a table.  A table name is a key: its rows and
    // its ctype's comment define it, so a dev.term row with that spelling is a second definition
    // of the word, which the glossary forbids.  A table name joins a term's words with `_` or
    // with nothing, so both sides are compared with spaces and `_` removed: `step band` spells
    // `amcdb.stepband` and `group epoch` spells `group_epoch`.
    // void citest_term(); // atfdb.citest:term
    // void citest_normalize_acr(); // atfdb.citest:normalize_acr

    // Rewrite each dev.tuplefile in normal form, one line at a time.  lib_ctype reads
    // a row by the ctype that its type tag names and prints back the attributes that
    // are fields of that ctype, in field order, so a file follows the schema as it
    // changes.  An attribute of a removed or computed field drops with an
    // atf_ci.tuplefile_dropattr line naming it.  A row of a removed table, a line with
    // a misspelled tag, and a line of loose words drop with an atf_ci.tuplefile_drop
    // line.  Blank and comment lines stay, and rows keep their order, which a loader
    // such as amc's reads as dependency order.  A row keeps its ending comment.  A line
    // with an unterminated quote stays as written and fails the citest with
    // atf_ci.tuplefile_badline, since only its author knows what it should say.  The
    // file is written only when it changes, and the checkclean gate then reports it.
    // void citest_tuplefile(); // atfdb.citest:tuplefile

    // Run every src_ed check (acr dev.srccheck) over the files of every origin; each check
    // covers the origins its dev.srccheck.origin names.
    // void citest_src_ed(); // atfdb.citest:src_ed

    // Run amc -fixpad and amc.
    // void citest_amc(); // atfdb.citest:amc

    // Create a bootstrap file for each build dir
    // void citest_bootstrap(); // atfdb.citest:bootstrap

    // Rewrite the header of every hand-written file and fill every update-hdr section.
    // void citest_file_header(); // atfdb.citest:file_header

    // Fail when a script or a hand-written source carries no copyright notice.
    // The check does not add a year: a holder's year stands for a change the
    // holder made, and a run of normalize changes nothing.
    // void citest_non_copyrighted(); // atfdb.citest:non_copyrighted
    // void citest_stray_gen(); // atfdb.citest:stray_gen
    // void citest_tempcode(); // atfdb.citest:tempcode
    // void citest_lineendings(); // atfdb.citest:lineendings

    // indent all script files modified in the last commit
    // void citest_indent_script(); // atfdb.citest:indent_script

    // Run static code analyzer
    // Check Linux only
    // void citest_cppcheck(); // atfdb.citest:cppcheck

    // indent any source files modified in the last commit
    // indentation under CYGWIN is broken -- and we don't have a cross-platform
    // solution. so only try it on Linux
    // void citest_indent_srcfile(); // atfdb.citest:indent_srcfile

    // Give the current copyright holder this year on every hand-written source and
    // script the last commit changed.  Every source and script carries the holder's
    // notice, stamped once for the tree and added to a new file by acr_ed or this
    // test.  The year records a change the holder made, so it goes on at the moment
    // of the change, to the files the commit touched.  A change that only reindents
    // the file or rewrites its license header adds no year.
    // A file that the commit adds with a notice arrives whole, such as a moved file or
    // the whole tree when apm publishes into a fresh repository, so its notice stays.
    // A file added with no notice, such as a source written by hand, is the holder's
    // new work and gets the holder's notice.
    // void citest_copyright_srcfile(); // atfdb.citest:copyright_srcfile
    // void citest_readme(); // atfdb.citest:readme
    // void citest_normalize_amc_vis(); // atfdb.citest:normalize_amc_vis
    // void citest_normalize_acr_my(); // atfdb.citest:normalize_acr_my

    // Run apm -check over every package, so a key that matches nothing, a record
    // that references what its package does not carry, proprietary or copyleft
    // content in an open-source package, a file split between two packages, a sync
    // pair that disagrees, or a word a package must not carry fails the normalize job.
    // void citest_apm_check(); // atfdb.citest:apm_check

    // Write the notice file of every package that names one (apm -notice), so a
    // notice that the tree's copyright headers have moved past shows as a diff.
    // void citest_apm_notice(); // atfdb.citest:apm_notice

    // Regenerate bin/<package>-prereq for each open-source package, with ainst
    // -prereq.  The script is checked in, because a developer who clones the package
    // runs it and has no ainst.  A moved pin, a newly linked library, or a row added to
    // dev.pkgextpkg changes what the script must say, so regenerating it here lets
    // the checkclean gate report a stale script.  The test runs before file_header,
    // which gives the script its copyright header.
    // void citest_prereq_gen(); // atfdb.citest:prereq_gen

    // Check that each installation function is alone in the file named after its row,
    // so a reader who knows the installation knows which file to open.  amc binds a
    // row to a function by name wherever it is written, so the compiler does not hold
    // the pairing.  The script ainst writes for every package, and its library form,
    // must also parse: a step is shell text inside C++ strings, so a stray quote
    // compiles and breaks the script of every package.
    // void citest_check_ainst(); // atfdb.citest:check_ainst

    // Refuse a generated install script that cannot say what it installs.  ainst
    // -script is inlined into the image builds, where it runs as root, so whoever
    // answers for the endpoint it reads from chooses what lands in the image.  Four
    // defects make that unanswerable: piping a fetch into a shell, turning the
    // certificate check off, naming latest in a url, and cloning a repository without
    // moving it to a named revision.
    // A clone is carried until a checkout or a reset moves it, so a script that clones
    // twice has to move each, and a clone moved on its own line is satisfied.  A clone
    // is carried no further than its installation: the next one's stage function is
    // where an unmoved clone is reported.  A comment line is skipped whatever its
    // indent.  An installation reaches the network through the generated fetch step
    // only, so one program is the whole text the four checks cover.
    // void citest_install_script(); // atfdb.citest:install_script

    // Check the command line of each recipe with acr_compl -check_batch, one process for
    // all recipes, and report each failure naming the recipe.  acr_compl checks the tool
    // and option names and leaves option values unchecked, so $ns and a placeholder pass
    // as values; a command outside the schema (git, grep) passes unchecked.
    // 1. Read the stages of each recipe (algo::GetShellStages), the commands it runs, each
    // <placeholder> first replaced by a word (algo::SubstPlaceholder), since a shell reads
    // a word that starts with < as a redirect.
    // 2. Report as unread each stage whose first word opens with $, since its tool is
    // unknown.  Write an acr_compl.checkreq row, its id the recipe's row index,
    // for each command whose first word names an executable namespace.
    // 3. Check that acr_compl prints no acr_compl.checkerr, which names an unknown tool
    // or an unknown option, and that it exits 0.
    // void citest_llrecipe(); // atfdb.citest:llrecipe

    // -------------------------------------------------------------------
    // cpp/atf_ci/reap.cpp
    //

    // Return a CI runner to a known state (see the file header): read the process
    // table, list each leftover with its job, end the leftovers with SIGTERM and after
    // ten seconds SIGKILL, unlink the CI user's shm segments, and print one
    // atf_ci.reap_done line.  Under -dry_run only the list is printed.  Outside a CI
    // job, without -dry_run, print atf_ci.reap_skip and do nothing.  The exit code is
    // 1 when a process outlived its SIGKILL.
    void Reap();

    // -------------------------------------------------------------------
    // cpp/atf_ci/secscan.cpp
    //

    // Scan every tracked lockfile and pom with osv-scanner, naming each file so the
    // scan covers what version control holds and not what a build installed.  The
    // report is temp/secscan/osv.json.  The citest fails on an advisory whose
    // dev.vulnsev band fails and that no dev.vulnaccept row accepts, and when
    // osv-scanner cannot run.
    //     (user-implemented function, prototype is in amc-generated header)
    // void citest_osv_lockfile(); // atfdb.citest:osv_lockfile

    // Look up the release of each dev.vendorlib row in the NVD and print one
    // atf_ci.vuln line per CVE that the NVD marks as vulnerable in that release.  The
    // NVD answers an unknown CPE name with no CVE, which would read as a clean
    // library, so the CPE dictionary is asked first, and a release missing from it
    // fails the citest, as does an answer with no CVE list.  A CVE whose dev.vulnsev
    // band fails also fails the citest, unless an unlapsed dev.vulnaccept row accepts it.
    // void citest_nvd_vendorlib(); // atfdb.citest:nvd_vendorlib

    // Scan every file under the root of the tree for secrets with gitleaks under
    // .gitleaks.toml, and fail on a finding in a file that git tracks.  gitleaks reads
    // the directory as it is on disk and ignores .gitignore, so the citest keeps only
    // the findings whose file is a dev.gitfile row.  The report,
    // temp/gitleaks/report.json, holds those findings, and an empty array when there
    // are none.  The citest also fails when gitleaks cannot run.
    // void citest_gitleaks(); // atfdb.citest:gitleaks
}
