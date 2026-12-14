// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Source: cpp/apm/update.cpp
//

#include "include/algo.h"
#include "include/lib_git.h"
#include "include/apm.h"

// Record FILE as side SIDE of MERGEFILE, where SIDE is 0 for this tree, 1 for
// the base and 2 for the incoming version, together with the file's mode, which
// is zero when FILE does not exist.
void apm::SetMergeSide(apm::FMergefile &mergefile, int side, algo::strptr file) {
    int &mode = side == 0 ? mergefile.ours_mode : side == 1 ? mergefile.base_mode : mergefile.theirs_mode;
    cstring &path = side == 0 ? mergefile.ours_file : side == 1 ? mergefile.base_file : mergefile.theirs_file;
    path = file;
    mode = GetFileMode(path);
}

// -----------------------------------------------------------------------------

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
bool apm::CreateMergeFiles(algo::strptr ours_regx, algo::strptr regx_package, algo::strptr base_dir, algo::strptr theirs_dir) {
    bool ok=true;
    tempstr dirs[3];
    dirs[0]="";//ours
    dirs[1]=base_dir;
    dirs[2]=theirs_dir;
    int n = 1 + (base_dir!="") + (base_dir!="" && theirs_dir!="");
    for (int i=0; i<n; i++) {
        command::apm_proc apm;
        apm.path=GetApmPath(dirs[i]);
        if (_db.cmdline.l) { // use local package definitions
            apm.cmd.pkgdata = DirFileJoin(algo::GetCurDir(),_db.pkgdata_recfile);
        }
        bool push = dirs[i] != "";
        if (push) {
            algo_lib::PushDir(dirs[i]);
        }
        apm.cmd.package.expr = i == 0 ? ours_regx : regx_package;
        apm.cmd.showfile=true;
        // a version's dependencies decide its set; this tree's side lists the closed set
        // the caller names, since its own dependency rows may differ from the origin's
        apm.cmd.t = i > 0;
        apm.proc.fstdout = "|";
        apm_Start(apm);
        if (push) {
            algo_lib::PopDir();
        }
        ind_beg(algo::FileLine_curs,line,apm.proc.from_stdout) {
            //verblog("mergefiles: "<<dirs[i]<<": "<<line);
            dev::Gitfile gitfile;
            bool read = Gitfile_ReadStrptrMaybe(gitfile,line);
            // A path that a mapping fills holds, in the origin, a file of this tree from another
            // path, so it never pairs with this tree's own file at that path.
            bool mapped = i > 0 && ind_pkgdest_Find(gitfile.gitfile);
            if (read && !mapped) {
                SetMergeSide(ind_mergefile_GetOrCreate(gitfile.gitfile), i, DirFileJoin(dirs[i],gitfile.gitfile));
            }
        }ind_end;
        algo_lib::ProcWait(apm.proc);
        if (i > 0) {
            MapOriginCopy(i, dirs[i]);
        }
        if (apm.proc.status!=0) {
            ok=false;
            prerr("apm.pkgfile_read"
                  <<Keyval("dir",dirs[i])
                  <<Keyval("status",algo::DescribeWaitStatus(apm.proc.status))
                  <<Keyval("comment","package file list could not be read from the directory"));
        }
    }
    ind_beg(_db_mergefile_curs,mergefile,_db) {
        verblog(mergefile);
    }ind_end;
    return ok;
}

// Return what one side of a merge holds at PATH, whose file mode is MODE: a
// symbolic link's target, a regular file's content, or nothing when the side
// has no file.  The kind leads the value, so a link and a file with the same
// text still differ.
static tempstr GetSideValue(int mode, algo::strptr path) {
    tempstr ret;
    if (S_ISLNK(mode)) {
        ret << "link:" << algo::ReadLink(path);
    } else if (mode != 0) {
        ret << "file:" << FileToBytes(path);
    }
    return ret;
}

// Compile the genpath of citest amc, the files amc writes, as this tree's atfdb.citest
// holds it.  Ask acr at run time and load no table: a table apm loads joins the records
// of every package that carries apm, so the row citest:amc would move between packages
// in the record stream, and acr_dm refuses such a move as acr_dm.moveconflict when the
// tree being updated still holds the row where it was.  A tree with no such row compiles
// an empty pattern, and every file merges.  A failed acr stops the run, since an empty
// pattern would line-merge every generated file into conflict markers.
static void CompileGenpath() {
    command::acr acr;
    acr.in = apm::_db.cmdline.in;
    acr.query = "atfdb.citest:amc";
    field_Alloc(acr) = "genpath";
    acr.report = false;
    int status = 0;
    tempstr cmd(command::acr_ToCmdline(acr));
    tempstr genpath(algo::Trimmed(algo::SysEval(cmd, algo::FailokQ(true), 1<<16, false, &status)));
    vrfy(status == 0, tempstr()<<"apm.genpath"
         <<Keyval("cmd",cmd)
         <<Keyval("comment","acr could not read the genpath of citest amc; check that acr is built and the data loads"));
    Regx_ReadSql(apm::_db.regx_amcgen, genpath, true);
}

// Return whether PATH is a file the -update plan regenerates: one that the genpath of
// citest amc names, since the plan runs amc.  The generator states its outputs, so no
// second list of them drifts from it.  A file another generator writes (a UI
// catalog) merges like a source, because nothing in the plan rewrites it.
static bool GeneratedQ(algo::strptr path) {
    return ch_N(path) > 0 && Regx_Match(apm::_db.regx_amcgen, path);
}

// Return the key by which acr_dm matches the record line LINE: its tuple head and first
// attribute, empty for a line that is no record (a comment, a blank line).
static tempstr GetRowKey(algo::strptr line) {
    algo::Tuple tuple;
    tempstr ret;
    bool record = ch_N(line) > 0 && line[0] != '#';
    if (record && algo::Tuple_ReadStrptrMaybe(tuple,line) && attrs_N(tuple) > 0) {
        ret << tuple.head.value << " " << attrs_qFind(tuple,0).name << ":" << attrs_qFind(tuple,0).value;
    }
    return ret;
}

// Return the acr.rowid of the record line LINE, empty when it has none.
static tempstr GetLineRowid(algo::strptr line) {
    algo::Tuple tuple;
    tempstr ret;
    if (algo::Tuple_ReadStrptrMaybe(tuple,line)) {
        algo::Attr *attr = attr_Find(tuple, "acr.rowid");
        ret = attr ? strptr(attr->value) : strptr();
    }
    return ret;
}

// Return the record line LINE with its acr.rowid set to ROWID, LINE itself when it has none.
static tempstr SetLineRowid(algo::strptr line, algo::strptr rowid) {
    algo::Tuple tuple;
    tempstr ret(line);
    algo::Attr *attr = algo::Tuple_ReadStrptrMaybe(tuple,line) ? attr_Find(tuple, "acr.rowid") : NULL;
    if (attr) {
        attr->value = rowid;
        ret = "";
        algo::Tuple_Print(tuple, ret);
    }
    return ret;
}

// Rewrite the ours record stream OURS_RECFILE in the order of the base stream
// BASE_RECFILE, and return success.  This tree lists its records in another order than
// the -showrec -t that lists the base and theirs (its package table and its file order),
// and acr_dm reads a position that differs from the base as a move, so a reorder on the
// incoming side next to such a row is refused as acr_dm.moveconflict.  A row the base
// holds takes the base's position and, for the merge, its acr.rowid: the base numbers rows in
// the origin's files, so a row this tree numbers after a row the package leaves out reads as
// unchanged; RestoreOursRowid gives this tree's number back after the merge.  A row only this
// tree holds stays after the row it followed here; the lines above a row move with it.  This
// tree's own order of the package's rows is lost; apm writes the merged rows back by key.
// FDb.baserow keeps each row's two numbers for RestoreOursRowid.
static bool OrderOursByBase(algo::strptr base_recfile, algo::strptr ours_recfile) {
    apm::baserow_RemoveAll();
    apm::oursrow_RemoveAll();
    int idx = 0;
    ind_beg(algo::FileLine_curs,line,base_recfile) {
        tempstr key(GetRowKey(line));
        if (ch_N(key) > 0 && !apm::ind_baserow_Find(key)) {
            apm::FBaserow &baserow = apm::baserow_Alloc();
            baserow.key = key;
            baserow.idx = idx;
            baserow.rowid = GetLineRowid(line);
            (void)apm::baserow_XrefMaybe(baserow);
        }
        idx += ch_N(key) > 0 ? 1 : 0;
    }ind_end;
    u64 pos = 0;
    u64 seq = 0;
    tempstr pend;
    ind_beg(algo::FileLine_curs,line,ours_recfile) {
        tempstr key(GetRowKey(line));
        if (ch_N(key) == 0) {
            pend << line << eol;
        } else {
            apm::FBaserow *baserow = apm::ind_baserow_Find(key);
            pos = baserow ? u64(baserow->idx) + 1 : pos;
            if (baserow) {
                baserow->ours_rowid = GetLineRowid(line);
            }
            apm::FOursrow &oursrow = apm::oursrow_Alloc();
            oursrow.sortkey = (pos << 32) | seq;
            oursrow.text << pend << (baserow && baserow->rowid != "" ? SetLineRowid(line, baserow->rowid) : tempstr(line)) << eol;
            (void)apm::oursrow_XrefMaybe(oursrow);
            pend = "";
            seq++;
        }
    }ind_end;
    tempstr out;
    for (apm::FOursrow *oursrow = apm::bh_oursrow_RemoveFirst(); oursrow; oursrow = apm::bh_oursrow_RemoveFirst()) {
        out << oursrow->text;
    }
    out << pend;
    apm::oursrow_RemoveAll();
    return algo::SaveFile(out,ours_recfile,"apm.recfile_write","package records could not be written; the records they select were not acted on");
}

// Give each row of the merged record stream MERGED_RECFILE whose acr.rowid is still the base's
// (the incoming side kept it) this tree's own acr.rowid (OrderOursByBase), so the merge moves
// no row the incoming side left in place; empty FDb.baserow.  Return success.
static bool RestoreOursRowid(algo::strptr merged_recfile) {
    tempstr out;
    ind_beg(algo::FileLine_curs,line,merged_recfile) {
        apm::FBaserow *baserow = apm::ind_baserow_Find(GetRowKey(line));
        bool restore = baserow && baserow->ours_rowid != "" && baserow->rowid != ""
            && GetLineRowid(line) == baserow->rowid;
        out << (restore ? SetLineRowid(line, baserow->ours_rowid) : tempstr(line)) << eol;
    }ind_end;
    apm::baserow_RemoveAll();
    return algo::SaveFile(out,merged_recfile,"apm.recfile_write","merged records could not be written; the records they select were not acted on");
}

// Merge MERGEFILE, which this tree and the incoming version both hold.  Compare
// each side's value whole; the side that differs from the base wins, so a file
// that one side changed, or both changed alike, takes no line merge, and a binary
// file that only one side changed merges like any other.  When both sides changed
// it to different values, git merge-file merges the lines of two regular files
// (and refuses a binary file, which stops the plan), and a link on any side is a
// conflict that keeps ours.  The executable bit, the one mode bit git keeps,
// merges on its own the same way, so this tree's chmod survives a content change
// from the incoming version; with no base, ours wins.  BASE_FILE and THEIRS_FILE
// are the copies in the two sandboxes.  A generated file (GeneratedQ) that the
// incoming version changed takes that version whole, since the regeneration at the
// end of the plan rewrites it, and a line merge would only report false conflicts.
static void MergeBoth(apm::FMergefile &mergefile, algo::strptr base_file, algo::strptr theirs_file) {
    tempstr ours(GetSideValue(mergefile.ours_mode, mergefile.mergefile));
    tempstr base(GetSideValue(mergefile.base_mode, base_file));
    tempstr theirs(GetSideValue(mergefile.theirs_mode, theirs_file));
    bool same_ours = ours == base;
    bool same_theirs = theirs == base;
    bool both = !same_ours && !same_theirs && ours != theirs;
    bool link = S_ISLNK(mergefile.ours_mode) || S_ISLNK(mergefile.theirs_mode) || S_ISLNK(mergefile.base_mode);
    bool ours_x = (mergefile.ours_mode & S_IXUSR) != 0;
    bool theirs_x = (mergefile.theirs_mode & S_IXUSR) != 0;
    bool base_x = S_ISREG(mergefile.base_mode) ? (mergefile.base_mode & S_IXUSR) != 0 : theirs_x;
    bool merged_x = ours_x == base_x ? theirs_x : ours_x;
    // the executable bit the file has once its content is in place: theirs after the copy,
    // ours otherwise
    bool take_theirs = !same_theirs && (same_ours || GeneratedQ(mergefile.mergefile));
    bool chmod = !link && (take_theirs ? theirs_x : ours_x) != merged_x;
    tempstr chmod_cmd;
    if (chmod) {
        chmod_cmd << "chmod "<<(merged_x ? "+x " : "-x ")<<strptr_ToBash(mergefile.mergefile);
    }
    if (take_theirs) {
        apm::_db.script << "rm -f "<<strptr_ToBash(mergefile.mergefile) << eol;
        apm::_db.script << "cp -p -P "<<strptr_ToBash(theirs_file)<<" "<<strptr_ToBash(mergefile.mergefile) << eol;
        if (chmod) {
            apm::_db.script << chmod_cmd << eol;
        }
        apm::_db.script << "git add -f "<<strptr_ToBash(mergefile.mergefile) << eol;
    } else if (both && link) {
        prerr("apm.linkconflict"
              <<Keyval("file",mergefile.mergefile)
              <<Keyval("ours",S_ISLNK(mergefile.ours_mode) ? algo::ReadLink(mergefile.mergefile) : tempstr())
              <<Keyval("theirs",S_ISLNK(mergefile.theirs_mode) ? algo::ReadLink(theirs_file) : tempstr())
              <<Keyval("comment","both sides changed this file, a link on one side; ours is kept"));
    } else if (both) {
        // git merge-file exits with the conflict count (capped at 127), 255 on error; a conflict
        // names the file in one quoted word, counts it (apm_nconflict), lists it
        // (apm_conflict_files) and goes on, and an error exits the script with its code, since
        // set -e reaches no command of a || list.
        tempstr conflict;
        conflict << "apm.conflict" << Keyval("file",mergefile.mergefile) << "  nconflict:";
        apm::_db.script << "git merge-file --no-diff3"
                        <<" -L "<<strptr_ToBash(mergefile.mergefile)
                        <<" -L base"
                        <<" -L package"
                        <<" "<<strptr_ToBash(mergefile.mergefile)
                        <<" "<<(mergefile.base_mode == 0 ? tempstr("/dev/null") : strptr_ToBash(base_file))
                        <<" "<<strptr_ToBash(theirs_file)
                        <<" || { rc=$?; echo "<<strptr_ToBash(conflict)<<"\"$rc\" >&2; [ $rc -lt 128 ] || exit $rc; apm_nconflict=$((apm_nconflict+1)); apm_conflict_files+=("<<strptr_ToBash(mergefile.mergefile)<<"); }"<<eol;
    }
    if (chmod && !take_theirs) {
        apm::_db.script << chmod_cmd << eol;
    }
}

// -----------------------------------------------------------------------------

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
void apm::MergeFiles(apm::FPackage &package) {
    (void)package;
    ind_beg(_db_mergefile_curs,mergefile,_db) {
        // the copies in the two sandboxes; a mapped file's copy sits at another
        // path of the origin (MapOriginCopy)
        algo::strptr base_file=mergefile.base_file;
        algo::strptr theirs_file=mergefile.theirs_file;
        if (mergefile.base_mode == 0 && mergefile.ours_mode == 0 && mergefile.theirs_mode != 0) {
            // create parent directory if necessary
            tempstr dirname(GetDirName(mergefile.mergefile));
            if (dirname != "") {
                _db.script << "mkdir -p "<<strptr_ToBash(dirname) << eol;
            }
            // cp -p -P preserves mode, ownership, timestamps and symbolic links.
            _db.script << "cp -p -P "<<strptr_ToBash(mergefile.theirs_file)<<" "<<strptr_ToBash(mergefile.mergefile) << eol;
            _db.script << "git add -f "<<strptr_ToBash(mergefile.mergefile) << eol;
        }
        if (mergefile.ours_mode != 0 && mergefile.theirs_mode != 0) {
            MergeBoth(mergefile, base_file, theirs_file);
        }
        if (mergefile.ours_mode != 0 && mergefile.base_mode != 0 && mergefile.theirs_mode == 0) {
            // delete
            _db.script << "git rm -f -q "<<strptr_ToBash(mergefile.mergefile)<<eol;
        }
    }ind_end;
}

// Update selected packages to the latest version, or to `-ref` if specified.
// Abort when the directory is not clean.  An empty baseref means installation.
// 1. Fetch the original version of the package into a sandbox (base).
// 2. Fetch the new version into a sandbox (b).
// 3. Perform a 3-way merge of the current files (a), the new files (b) and the
//    base, and add the merged files to the index.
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
void apm::Main_Update() {
    CompileGenpath();
    if (!_db.cmdline.dry_run && _db.cmdline.checkclean) {
        lib_git::CheckGitCleanX(".","Please make sure the working directory is clean or use -dry_run");
    }
    tempstr merged_recfile = tempstr() << "temp/apm.merged.ssim";
    tempstr acrtxn_recfile = tempstr() << "temp/apm.acrtxn.ssim";
    bool has_conflict=false;
    tempstr acrtxn;// final acr transaction
    bool ok = zd_sel_package_N() == 1;
    if (!ok) {
        algo::ListSep ls;
        tempstr selected;
        ind_beg(_db_zd_sel_package_curs,package,_db) {
            selected << ls << package.package;
        }ind_end;
        prerr("apm.update_one"
              <<Keyval("selected",selected)
              <<Keyval("comment","select one package; an update merges the packages it depends on"));
    }
    ind_beg(_db_zd_sel_package_curs,package,_db) if (ok) {
        // fetch updated version of package
        tempstr new_package_gitref = FetchPackageOrigin(GetRefns(package),GetOrigin(package),"HEAD");
        vrfy(new_package_gitref!="",tempstr()<<"failed to fetch "<<package.package);
        verblog("apm.update"
                <<Keyval("package",package.package)
                <<Keyval("new_baseref",new_package_gitref));
        // An empty baseref (left by -install) means the current directory, so the merge takes this
        // tree as its base; any other baseref names an origin commit and must resolve.
        tempstr base_gitref(GetBaseref(package));
        if (base_gitref != "") {
            base_gitref = FetchPackageOrigin(GetRefns(package),GetOrigin(package),GetBaseref(package));
            vrfy(base_gitref!="",tempstr()<<"failed to resolve base version "<<GetBaseref(package)<<" of package "<<package.package);
        }
        // create sandbox for original package version
        ok = CreatePackageSandbox(_db.base_sandbox,base_gitref)==0;
        if (ok) {
            // create file with original package records
            ok = apm::CollectPkgrecFromDir(package.package,_db.base_recfile,algo_lib::SandboxDir(_db.base_sandbox));
        }
        if (ok) {
            // create sandbox with new package records
            ok = CreatePackageSandbox(_db.theirs_sandbox,new_package_gitref)==0;
        }
        if (ok) {
            ok = apm::CollectPkgrecFromDir(package.package,_db.theirs_recfile,algo_lib::SandboxDir(_db.theirs_sandbox));
        }
        // the packages the incoming version names, which both merges read from this tree
        tempstr ours_regx;
        if (ok) {
            ours_regx = OriginPackageRegx(package,_db.theirs_recfile);
            verblog("apm.update"
                    <<Keyval("package",package.package)
                    <<Keyval("ours_regx",ours_regx));
            ok = apm::CollectPkgrecToFile(ours_regx,_db.ours_recfile);
        }
        if (ok) {
            ok = OrderOursByBase(_db.base_recfile,_db.ours_recfile);
        }
        if (ok) {
            // merge records
            command::acr_dm_proc acr_dm;
            arg_Alloc(acr_dm.cmd)=_db.base_recfile;
            arg_Alloc(acr_dm.cmd)=_db.ours_recfile;
            arg_Alloc(acr_dm.cmd)=_db.theirs_recfile;
            acr_dm.proc.fstdout << ">"<<merged_recfile;
            int status = acr_dm_Exec(acr_dm);
            // acr_dm exits 1 on a conflict, whose markers go into the transaction for the
            // user to edit (has_conflict), and 2 on a failed merge, which writes nothing usable.
            ok = status==0 || (WIFEXITED(status) && WEXITSTATUS(status)==1);
            if (!ok) {
                prerr("apm.recmerge"
                      <<Keyval("recfile",merged_recfile)
                      <<Keyval("status",algo::DescribeWaitStatus(status))
                      <<Keyval("comment","package records could not be merged"));
            }
        }
        if (ok) {
            ok = RestoreOursRowid(merged_recfile);
        }
        if (ok) {
            // Delete only the records the package holds here: after a push flips a key to
            // exclude:Y, deleting every base line would remove this tree's exclusion row.
            ind_beg(algo::FileLine_curs,line,_db.ours_recfile) {
                if (Trimmed(line)!="") {
                    acrtxn << "acr.delete "<<line << eol;
                }
            }ind_end;
            // insert updated package records
            ind_beg(algo::FileLine_curs,line,merged_recfile) {
                acrtxn << "acr.replace "<<line << eol;
                if (StartsWithQ(line,"<<<<<") || StartsWithQ(line,">>>>>") || StartsWithQ(line,"=====")) {
                    has_conflict=true;
                }
            }ind_end;
            // A package installed from an origin sits at the version just fetched, and a merge
            // leaves no matching commit, so clear localref until the next sync sets it.
            if (apm::FPkgupstream *row = GetPkgupstream(package)) {
                dev::Pkgupstream pkgupstream;
                pkgupstream_CopyOut(*row,pkgupstream);
                pkgupstream.baseref = new_package_gitref;
                pkgupstream.localref = "";
                acrtxn << "acr.replace "<<pkgupstream << eol;
            }

            // the origin holds each file the package maps at the mapped path
            SetCarrier(&package);
            ok = ResolvePkgfile(&package) == 0;
            SetCarrier(NULL);
        }
        if (ok) {
            ok = CreateMergeFiles(ours_regx,package.package,algo_lib::SandboxDir(_db.base_sandbox),algo_lib::SandboxDir(_db.theirs_sandbox));
        }
        if (ok) {
            // log the entries
            ind_beg(_db_mergefile_curs,mergefile,_db) {
                _db.script << "# "<<mergefile<<eol;
            }ind_end;
            MergeFiles(package);
            _db.script << "echo "<<strptr_ToBash(tempstr()<<"package "<<package.package<<" updated to "<<new_package_gitref)<<eol;
        }
        if (!ok) {
            break;
        }
    }ind_end;

    // Save acr transaction records to acrtxn_recfile.  On conflicts the user finishes; otherwise
    // apply the transaction (subject to -dry_run).
    if (ok) {
        if (_db.cmdline.dry_run) {
            prlog(acrtxn);
        }
        StringToFile(acrtxn,acrtxn_recfile);
        command::acr_proc acr;
        acr.cmd.replace=true;
        acr.cmd.write=true;
        acr.cmd.print=false;
        acr.cmd.report=false;
        acr.proc.fstdin << "<"<<acrtxn_recfile;
        // The steps that regenerate the tree from the merged sources.  update-hdr rebuilds each
        // update-hdr section of a header, which clears a conflict the line merge left inside
        // such a section before any compile.  bin/amc and bin/acr come from the tree before the
        // merge, so they are built from the merged source and generated files (MergeBoth takes
        // those whole) before they generate code.  Then the empty ssimfiles a new ssimfile row
        // needs, amc, and the gitfile rows of new files.
        command::abt abt;
        abt.target.expr = "(amc|acr)";
        abt.build = true;
        abt.install = true;
        tempstr regen;
        regen << "update-hdr" << eol;
        regen << abt_ToCmdline(abt) << eol;
        regen << "acr ssimfile -cmd 'mkdir -p data/$ns; touch data/$ns/$name.ssim' | bash" << eol;
        regen << "amc -report:N" << eol;
        regen << "git add data" << eol;
        regen << "update-gitfile" << eol;
        tempstr later;
        later << "echo " << algo::strptr_ToBash("apm: then regenerate the tree:") << eol;
        ind_beg(algo::Line_curs, line, regen) {
            later << "echo " << algo::strptr_ToBash(tempstr() << "    " << line) << eol;
        }ind_end;
        if (has_conflict) {
            // the records are not applied, so the merged sources may name rows that do not
            // exist yet: the user applies the records first, then regenerates
            _db.script << "echo "<<algo::strptr_ToBash("apm: NOTICE: Conflicts found when updating package.") << eol;
            _db.script << "echo "<<algo::strptr_ToBash(tempstr()<<"apm: Please edit file "<<acrtxn_recfile<<" and call") << eol;
            _db.script << "echo "<<algo::strptr_ToBash(tempstr()<<"    "<<acr_ToCmdline(acr)) << eol;
            _db.script << later;
        } else {
            // run the insert command TWICE
            // because on the first run, the meta-data for new tuples is missing
            _db.script << acr_ToCmdline(acr) << eol;
            _db.script << acr_ToCmdline(acr) << eol;
            // update-hdr rebuilds each update-hdr section of a header, so a conflict that lies
            // inside such sections clears; count the files that still hold markers
            _db.script << "if [ \"$apm_nconflict\" -ne 0 ]; then update-hdr || true; apm_nconflict=$(grep -l '^<<<<<<< ' \"${apm_conflict_files[@]}\" | wc -l); fi" << eol;
            // a file the line merge left with conflict markers fails to compile, so the tree
            // regenerates only when every file merged clean; a failed step names the rest
            _db.script << "if [ \"$apm_nconflict\" -eq 0 ]; then" << eol;
            // one && chain, since set -e does not reach the commands of a || list
            tempstr chain;
            ind_beg(algo::Line_curs, line, regen) {
                chain << (ch_N(chain) ? " && " : "") << line;
            }ind_end;
            _db.script << chain << " || { echo " << algo::strptr_ToBash("apm: NOTICE: the regeneration failed; fix the cause") << " >&2" << eol;
            _db.script << later << "exit 1; }" << eol;
            _db.script << "else" << eol;
            _db.script << "echo " << algo::strptr_ToBash("apm: NOTICE: Conflicts found in files; resolve their markers") << eol;
            _db.script << later;
            _db.script << "fi" << eol;
        }
    } else {
        algo_lib::_db.exit_code++;
    }
}
