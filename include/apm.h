// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Header: include/apm.h
//

#include "include/gen/apm_gen.h"
#include "include/gen/apm_gen.inl.h"

namespace apm { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/apm/annotate.cpp
    //
    void Main_Annotate();

    // -------------------------------------------------------------------
    // cpp/apm/check.cpp
    //
    void Main_Check();

    // True when this tree evaluates PACKAGE as the tree that defines it does.  An extended
    // package holds its keys' records less the extender's, so a distribution without the
    // extender would report on records the package never ships.  Evaluate it when it is not
    // extended, an extender is present, or no package of this tree builds on it.  A package
    // this tree installs (FPackage.installed) is never evaluated here: its origin checks it.
    bool EvaluatedHereQ(apm::FPackage &package);

    // Report every extended package not named in dev.package.extended, and drop every
    // selected package this tree does not evaluate (EvaluatedHereQ) from the selection;
    // return the number reported.  -check is the one action, so the reduced selection ends
    // with it.
    int CheckExtended();

    // Report every record of each selected open-source package whose license forbids it
    // there; return how many.  A package this tree does not evaluate (EvaluatedHereQ) is the
    // defining tree's to check.  An open package may carry no proprietary, empty or copyleft
    // license (GPL), because the license would bind every program linked against it; this
    // includes a system library a target links.  Each finding names package, record and
    // license.
    // A file's own header can state a license: report apm.proprietary_header and
    // apm.copyleft_header whatever the owner's license says.
    int CheckLicense();

    // Report each code file of an open package whose owning target or script the package does
    // not carry; return how many.  A file whose dev.ext row marks it code must be a
    // dev.targsrc source or dev.scriptfile script of a carried owner (OwnedQ), else nothing
    // states its license.  A generated file (lib_git::FindGendir) and extern/ are exempt.
    // The check reads the file extension, so an extensionless script passes.
    int CheckOwner();

    // Report every record of each selected package that references a record the package does
    // not carry; return how many.  An empty repository holds the package and its builds-on
    // only, so acr -check and amc would fail on such a reference.
    int CheckDangling();

    // Report every source file defining user functions for records a selected package
    // carries and for records it does not; return how many.  apm publishes a file whole, so
    // the fix is to split it, one owner per file.  Only a package that builds the file's
    // target is asked.  Each finding names the file, one record on each side and the counts.
    int CheckMixedFile();

    // Return how many files the projection of this tree at LOCALREF and the origin ORIGIN
    // at BASEREF disagree on, for PACKAGE's destination PKGUPSTREAM.  A file only one side
    // holds means the sync pair does not correspond; contents and data/ are not compared.
    // With REPORT, name each such file as apm.syncdrift; -check lists them, and -reset only
    // under -v, since an origin that is a whole tree differs from the projection in
    // thousands of files.
    int CountSyncDrift(apm::FPackage &package, algo::strptr pkgupstream, algo::strptr origin, algo::strptr baseref, algo::strptr localref, bool report);

    // Report every file on which a selected package's recorded sync pair (localref and
    // baseref) disagrees; return the count.  A row with either half empty is skipped.
    int CheckSyncPair();

    // Report every table that has rows, none of which a package holds; return the count.
    // An empty table, a derived one (DerivedTableQ) and one a package excludes whole are not
    // reported, because a key names one table and a later-added table would reach no distribution.
    int CheckUnclaimed();

    // -------------------------------------------------------------------
    // cpp/apm/diff.cpp
    //

    // Show local modifications to package contents against baseref.  With -origin all
    // packages are evaluated against that URL in one diff; without it, request one package.
    void Main_Diff();

    // -------------------------------------------------------------------
    // cpp/apm/install.cpp
    //

    // Install the package named by -package, -origin and -ref, as an update that 3-way merges
    // with the current directory as base.
    void Main_Install();

    // -------------------------------------------------------------------
    // cpp/apm/keyword.cpp
    //

    // Report every selected package that carries a word it must not contain, in a record, a
    // file name or a published line; return the count.  Each package's identifying words
    // are its dev.pkgkeyword rows, so openacr carries none of an extender's words, and
    // forbid:Y rows hold for what it carries.  Check the package's evaluation and any mapped
    // path.  Print only the first ten findings (-v prints all) and report the total beside
    // the shown count.
    int CheckKeyword();

    // Report every link in a selected package's published markdown to a tracked file the
    // package does not carry; return the count.  The carrier set is the package and those it
    // carries, and every package is checked, so a link that would dangle fails the commit
    // that writes it.
    int CheckLink();

    // -------------------------------------------------------------------
    // cpp/apm/main.cpp
    //

    // Initialize zd_sel_package from the command line regex, and with -installed also each
    // package this tree installs (MarkInstalled); -t, which -push turns on, also selects
    // parents.  Soft dependencies are not followed: they order file ownership but are not
    // installed.
    void Main_SelectPackage();

    // Check out the pristine package (BASEREF) into SANDBOX_NAME; an empty BASEREF copies the
    // current directory, local changes included.  Return the wait status, zero on success.
    // A failed checkout is reported naming the sandbox and ref, and the caller acts on it.
    int CreatePackageSandbox(algo::strptr sandbox_name, algo::strptr baseref);

    // Return the commit REV names, or empty when it names nothing here.  Rev-parse is quiet,
    // so an unknown name gives an empty answer and no stderr message.
    tempstr RevParseMaybe(algo::strptr rev);

    // Return the destination of PACKAGE this run acts on, or NULL for a package in this tree.
    // -dest names the dev.pkgupstream row; without it the only row is used, and several rows
    // refuse, since picking one would act on an origin nobody named.
    apm::FPkgupstream *GetPkgupstream(apm::FPackage &package);

    // Return the namespace under refs/apm/ that receives PACKAGE's origin: <package>/<dest>
    // with a destination, so two origins never overwrite each other's refs, else the package.
    tempstr GetRefns(apm::FPackage &package);

    // Return the start of a git command line that talks to an origin.  When APM_TOKEN holds
    // a destination's token, git gets a credential helper that answers with it, so the token
    // never appears on a command line, URL, config or log.
    tempstr GitCmd();

    // Bring ORIGIN into this repo under refs/apm/REFNAME and return the commit REF resolves
    // to, or empty when the origin is unreachable or REF names nothing in it.  A baseref is a
    // commit id, and `git fetch <origin> <commit>` fails because servers match refspecs by
    // advertised name.  So fetch the origin's heads into REFNAME and resolve REF locally; a
    // commit id, branch name and HEAD then resolve alike.  Consult the namespace before the
    // repo, since a local branch of the same spelling is another commit.
    tempstr FetchPackageOrigin(algo::strptr refname, algo::strptr origin, algo::strptr ref);

    // Execute the commands accumulated in _DB.SCRIPT, or print them under -dry_run; the
    // script is reset after the run.
    void Main_Transaction();

    // Return the apm binary that evaluates a package in directory DIR: the tree's own apm
    // (compiled against its schema, which our binary may fail to read) when DIR has one, else
    // ours, for a directory with package files but no tooling and for a run under -l.  BINPATH
    // names the binaries' subdirectory.
    tempstr GetApmPath(algo::strptr dir);

    // Return the absolute path of this tree's apm, in the subdirectory BINPATH names.
    tempstr GetOurApmPath();

    // Return the mode bits of FILENAME, zero when it does not exist.  A symlink reports its
    // own mode, because git tracks the link even when its target is unbuilt.
    int GetFileMode(algo::strptr filename);

    // Retrun regx of selected packages
    tempstr SelPackageRegx();

    // Topologicaly sort packages by dependency into zd_topo_package list
    void SortPackages();

    // Open selected package definitions for editing
    void Main_Edit();

    // Definte fake packages based on 'ns' regx
    void DefPackages();

    // Give every package the key naming its own dev.package row, so the package carries its
    // definition and a receiving repository can produce it again.  The key is derived, and
    // the row survives the dev.package:% exclusion because the key names it outright.
    void DefOwnKey();
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:apm

    // -------------------------------------------------------------------
    // cpp/apm/pkgfile.cpp
    //

    // Fill table pkgdest with the paths the carriers' mappings fill, each with its winning
    // mapping; return the conflict count.  The projection has one file per path, so a
    // mapping of a package the action is for (NAMED, else -package) outranks one of a merely
    // carried package, and named packages resolve first.  Two mappings naming one file agree;
    // different files at equal rank are reported as apm.pkgfile_conflict.
    int ResolvePkgfile(apm::FPackage *named);

    // Make each path of table pkgdest a projection file whose content the push takes from the
    // mapping's source, replacing any carried file at that path.  A source missing from this
    // tree stops the push with apm.pkgfile_nosrc, since the push would delete the path.
    void ShipPkgdest();

    // Make the origin's copy of each mapped file side SIDE (1 base, 2 incoming) of the source's
    // merge entry; DIR is that version's checkout.  This tree's own file at the mapped path
    // stays out of the merge.  The origin may hold the file twice (mapped path and source
    // path), equal in the base: the incoming side takes the mapped copy if it changed, else
    // the source-path copy; both changed differently merges the mapped one and reports the
    // other as apm.pkgfile_diverge.
    void MapOriginCopy(int side, algo::strptr dir);

    // Report every mapping of a selected package a push cannot carry out; return the count:
    // colliding mappings (apm.pkgfile_conflict), a mapping without a source in this tree
    // (apm.pkgfile_nosrc), and a mapped path the package also carries whole from its own keys
    // (apm.pkgfile_ambiguous).
    int CheckPkgfile();

    // -------------------------------------------------------------------
    // cpp/apm/publish.cpp
    //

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
    void Main_Publish();

    // Build each selected package from nothing in an empty repository under
    // temp/apm-build/<package>, with the stages of -publish.  The source is this tree as it
    // stands, or with -ref the commit it names, checked out under temp/apm-src
    // (CloneSourceMaybe), whatever this tree's HEAD and changes.  Either way the tools stage
    // builds the source's own generators first, and on a built tree finds nothing to do.  The
    // CI job sdk runs it for every package leaving this tree.  A failure sets the exit code
    // and the others still build; a selection matching no package fails; -dry_run prints the
    // plan.
    void Main_Build();

    // -------------------------------------------------------------------
    // cpp/apm/push.cpp
    //

    // Make origin BASE_DIR equal the projection of the selected packages: the base is the
    // whole origin, so every file and record it holds that the projection does not is deleted.
    void PushDiff(algo::strptr base_dir);

    // Push local differences between ORIGIN and the current directory to ORIGIN's directory.
    // The directory must start clean and -origin must be given.
    void Main_Push();

    // -------------------------------------------------------------------
    // cpp/apm/rec.cpp
    //

    // Return the package whose definition the ssim row LINE belongs to, or an empty
    // string.  A definition is the package's dev.package row and the dev.pkgkey,
    // dev.pkgdep and dev.pkgfile rows keyed under it.  An exclusion key is no part
    // of it, because it names what this tree withholds and may match nothing in a
    // tree without those records.  The exception is the exclusion of a path the
    // package's own mapping fills (MappedExclusionQ).  Keywords stay out, since
    // dev.pkgkeyword lists the words a package must not contain.
    tempstr GetDefinedPackage(algo::strptr line);

    // Make PACKAGE and the packages whose content it carries the carriers that
    // CarriedQ asks about.  With PACKAGE NULL there is no carrier.
    void SetCarrier(apm::FPackage *package);

    // Make the selected packages the carriers that CarriedQ asks about: the set a
    // push or a comparison with the origin sends together.
    void SetCarrierSelected();

    // Return true if a carrier set by SetCarrier holds REC.
    bool CarriedQ(apm::FRec &rec);

    // Return the text a package carries in place of the file PATH when it carries
    // the file as a stub: the page's title and anchor, so links still land, and one
    // sentence saying the rest stays with the source tree.  A file that is not
    // markdown is carried empty.
    tempstr GetStubText(algo::strptr path);

    // Return the text a package publishes for the file PATH: the stub text when
    // STUB, else the file itself.
    tempstr GetPublishText(algo::strptr path, bool stub);

    // Return true when PACKAGE carries REC as a stub.
    bool StubQ(apm::FRec &rec, apm::FPackage &package);

    // Load all records (FRec) from dataset _db.cmdline.data_in, set up their
    // p_ssimfile, pkey and tuple, and index them in zd_rec and c_ssimfile_rec.
    // Fill c_child and c_left_child with the records that refer to each record.
    // Evaluate the ssimreq rules and add each match to its key.  For each match
    // between FPkgkey and FRec, create an FPkgrec and group it by FRec
    // (zd_rec_pkgrec) and by FPackage (zd_rec), which allows full analysis of
    // package composition.
    void LoadRecs();

    // True when PKGKEY names REC outright, not by a pattern.  Both are spelled
    // `<ssimfile>:<pkey>`, so the strings must agree and the key holds no pattern.
    // Reaching a record through the closure of a literal key does not count.
    bool NamesRecQ(apm::FPkgkey &pkgkey, apm::FRec &rec);

    // Remove from PACKAGE every pkgrec whose record is currently in zd_selrec.
    // With KEEP_LITERAL, a record the package names outright is kept.
    // Naming a record outright is how a package says the record is its own despite
    // a blanket exclusion such as `dev.package:%` or the subtraction of an extender.
    // A record whose requirement the package lacks goes whatever named it, so
    // DropUnmet passes KEEP_LITERAL false.
    // The walk costs the size of the selection.  The inner walk is by hand because
    // it deletes the rows it visits, and a cursor may not outlive its node's removal.
    void DropSelectedPkgrec(apm::FPackage &package, bool keep_literal = false);

    // Select records belonging to package PACKAGE by adding them to zd_selrec.
    // These are all the records that the package references via zd_pkgrec.
    void SelectPkgRecs(apm::FPackage &package);

    // -------------------------------------------------------------------
    // cpp/apm/reset.cpp
    //

    // Set the selected package's origin and baseref from the command line, and
    // record this tree's HEAD as localref when the origin's commit is the
    // projection of HEAD: -reset with -ref closes the sync loop after a push.
    // When the two disagree on a file, localref stays empty and apm reports each
    // such file as apm.syncdrift and the row as apm.unpaired.
    // The values form the dev.pkgupstream row of the destination -dest names, which
    // the reset creates when missing; the destination defaults to the package's only
    // one, or to "origin".  A -ref is resolved against the origin and stored as a
    // commit id, so a branch that moves later does not change the record.
    void Main_Reset();

    // -------------------------------------------------------------------
    // cpp/apm/show.cpp
    //

    // Topologically sort selected records and save them to file RECFILE.  Return
    // success.  A failed write leaves RECFILE absent and every later reader sees an
    // empty record set, so this reports the failure with the file and the errno; the
    // caller decides what it means for the run.
    bool SaveSelrecToFile(algo::strptr recfile);

    // Save local package definitions to file
    void SavePackageDefs(algo::strptr filename);

    // Return true if DIR is a repository no package has reached yet: it has no data
    // directory, as in a fresh checkout that a first push populates.  An empty DIR
    // names the current directory, which is never empty.
    bool EmptyOriginQ(algo::strptr dir);

    // Collect the records of the packages REGX_PACKAGE matches, and of every package
    // they depend on, from directory DIR into RECFILE: the base or theirs side of an
    // update's record merge, the set whose files CreateMergeFiles lists.  Return success.
    // The child runs inside DIR so results are predictable.  Its stdout redirect
    // truncates RECFILE, so a failed child leaves an empty file that reads like a
    // package with no records, and a merge would conclude every record was deleted.
    // The wait status tells the two apart, so this reports it.  The child is waited
    // for after the current directory is restored.
    bool CollectPkgrecFromDir(algo::strptr regx_package, algo::strptr recfile, algo::strptr dir);

    // Return a regx of style sql that matches PACKAGE and each package of this tree whose
    // dev.package row THEIRS_RECFILE holds, each by its whole name: the packages whose
    // records and files this tree contributes to an update's merge.  The incoming version
    // decides which packages the merge covers, so a dependency it adds on a package this
    // tree holds merges this tree's copy with no base, and a package whose dependency it drops
    // leaves the merge with its records and files as they are here, since a row or file
    // on the base side alone is neither deleted nor merged.  The set is closed under the
    // incoming version's dependencies, so the ours side reads it with no walk of its own.
    tempstr OriginPackageRegx(apm::FPackage &package, algo::strptr theirs_recfile);

    // Select all package records, save them into a temporary file and print them.
    void Main_Showrec();

    // Show selected package's files
    // Throw exception on error
    void Main_Showfile();

    // Write the notice file of each selected package that names one in
    // dev.package.notice, as the NOTICE an Apache package carries at its top.
    // The file opens with the package's comment, then gives a copyright line for each
    // holder of dev.copyright that the header of a file the package carries names,
    // the default holder first.  The files are the package's own and those of the
    // packages its projection holds beside it (SetCarrier), so the notice of a
    // projection is the notice of the files that the projection holds.  Code under
    // extern/ is a third party's and keeps the license its own files state, so the
    // notice ends with each such directory the package carries.
    // A file whose text is already the notice is left as it is (SaveFile), so
    // normalize shows a stale notice as a diff.
    void Main_Notice();

    // Print the records of every selected package to stdout, in sorted order, with a
    // sha1 note above each hand-written file the package carries.  The records are a
    // view of the package, computed when asked for and kept out of git.
    void Main_Generate();

    // List packages in topological order
    void Main_List();

    // Collect this tree's records of the packages OURS_REGX matches (OriginPackageRegx),
    // as this process loaded them, into file RECFILE: the ours side of an update, whose
    // package definitions (-pkgdata, exclusions) are this process's.  Return success.
    bool CollectPkgrecToFile(algo::strptr ours_regx, algo::strptr recfile);

    // -------------------------------------------------------------------
    // cpp/apm/src.cpp
    //

    // Give every hand-written C++ file in the database a reference to each record
    // whose generated symbol its code names or whose user function it defines.
    // Take cpp/amc/ctype.cpp, which uses dmmeta_Reftype_reftype_Val.  The constant
    // exists because dmmeta.reftype has a row for it, so a package that carries the
    // file and not the row ships code that does not compile.  amc writes the
    // symbol-to-record map to gendb.cppsym, so reading the file draws the edge.
    // A user function is the same edge in the other direction: a file defining
    // atf_comp::comptest_apm_SrcScan needs atfdb.comptest:apm.SrcScan, or amc
    // generates no prototype for it.  The record requires the file in turn, in a
    // package that builds the target compiling the driver, because only that
    // target's generated code calls the function.  The edge from the file is also an
    // ordinary reference, and apm -check reports it as dangling when a package
    // leaves it behind.
    void ScanSources();

    // -------------------------------------------------------------------
    // cpp/apm/update.cpp
    //

    // Record FILE as side SIDE of MERGEFILE, where SIDE is 0 for this tree, 1 for
    // the base and 2 for the incoming version, together with the file's mode, which
    // is zero when FILE does not exist.
    void SetMergeSide(apm::FMergefile &mergefile, int side, algo::strptr file);

    // Populate table MERGEFILE with up to three lists of files: ours, base and
    // theirs (0,1,2), each with a path (OURS_FILE, BASE_FILE, THEIRS_FILE) and a mode
    // (OURS_MODE, BASE_MODE, THEIRS_MODE).  A missing file has mode 0 and a set name.
    // BASE_DIR and THEIRS_DIR name where package contents are evaluated; both can be
    // empty, but THEIRS_DIR requires BASE_DIR.  A directory without apm uses the
    // local package definition.  OURS_REGX names every package listed from this tree, a
    // set the caller closed under dependencies; REGX_PACKAGE selects the packages listed
    // from the two directories, each with the dependencies that directory names.
    // Return success.
    // Each list comes from a child whose output this function reads, so a failed
    // child contributes no file, and the merge leaves such a file at its version.
    // The failure is reported per directory.  The table is keyed by the path in this
    // tree.  An origin file at a path that a mapping fills (table pkgdest) is the
    // origin's copy of the mapping's source, so it is entered under the source's path
    // (MapOriginCopy).
    bool CreateMergeFiles(algo::strptr ours_regx, algo::strptr regx_package, algo::strptr base_dir, algo::strptr theirs_dir);

    // Scan mergefile table and perform per-file 3-way non-history-aware merge
    // each file may be existent or non-existent; each file has a mode
    // BASE        OURS       THEIRS      RESULT
    // exist       exist      exist      the changed side; 3-way merge when both changed (MergeBoth)
    // exist       exist      non-exist  delete
    // exist       non-exist  exist      no action
    // exist       non-exit   non-exist  delete
    // non-exist   exist      exist      ours when equal, else 3-way merge (MergeBoth)
    // non-exist   exist      non-exist  no action
    // non-exist   non-exist  exist      create file
    // non-exist   non-exit   non-exist  <not possible>
    // there are 3 possible actions: copy over, delete, or merge
    void MergeFiles(apm::FPackage &package);

    // Update selected packages to the latest version, or to `-ref` if specified.
    // Abort when the directory is not clean.  An empty baseref means installation.
    // 1. Fetch the original version of the package into a sandbox (base).
    // 2. Fetch the new version into a sandbox (b).
    // 3. Perform a 3-way merge of the current files (a), the new files (b) and the
    // base, and add the merged files to the index.
    // Both merges cover the package and every package it depends on, the set a push sends.
    // The incoming version names that set (OriginPackageRegx), and this tree contributes
    // its copy of each package in it.  The base side holds what the base version depended on,
    // so a dependency the incoming version adds on a package this tree holds merges with no
    // base: a file or record the two sides hold differently is a conflict.  A dependency it
    // drops leaves its package as is.  An update selects one package (apm.update_one): the
    // plan runs after it is composed, from the two sandboxes, which one package's checkouts fill.
    // Records merge the same way: extract the records of base, b and a into
    // pkgrec.base, pkgrec.b and pkgrec.a, merge them with acr_dm into pkgrec.merge,
    // apply what can be applied to ssimfiles and insert conflicts in place.  The user
    // continues with `git add ...`, `git commit` or `git reset --hard`.
    // A failed step leaves its input empty, and an empty input is legitimate where it
    // is read: an empty "theirs" says the incoming version deleted every record of the
    // package.  So a failed step stops the update before the plan is composed, and
    // the nonzero exit keeps the transaction from running.  Comptest apm.UpdateFate
    // pins each step's failure.
    void Main_Update();

    // -------------------------------------------------------------------
    // include/apm.inl.h
    //

    // Return the origin of PACKAGE's destination: the URL it was installed from, or "." for a
    // package that has no dev.pkgupstream row and so lives in this tree.
    inline algo::strptr GetOrigin(apm::FPackage &package);

    // Return the baseref of PACKAGE's destination: the commit of its origin this tree last merged
    // or published, or HEAD for a package that lives in this tree.
    inline algo::strptr GetBaseref(apm::FPackage &package);

    // Return the path of the file at the top of every projection, README.md.  abt_md
    // writes it in the regenerate stage as a copy of the projected package's
    // readmefile, so it belongs to the projection without any package carrying it.
    inline algo::strptr GetFrontPagePath();
}

#include "include/apm.inl.h"
