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
// local package definition.  Return success.
// Each list comes from a child whose output this function reads, so a failed
// child contributes no file, and the merge leaves such a file at its version.
// The failure is reported per directory.  The table is keyed by the path in this
// tree.  An origin file at a path that a mapping fills (table pkgdest) is the
// origin's copy of the mapping's source, so it is entered under the source's path
// (MapOriginCopy).
bool apm::CreateMergeFiles(algo::strptr regx_package, algo::strptr base_dir, algo::strptr theirs_dir) {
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
        apm.cmd.package.expr=regx_package;
        apm.cmd.showfile=true;
        apm.cmd.t=true;// include dependencies
        apm.fstdout = "|";
        apm_Start(apm);
        if (push) {
            algo_lib::PopDir();
        }
        ind_beg(algo::FileLine_curs,line,apm.from_stdout) {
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
        apm_Wait(apm);
        if (i > 0) {
            MapOriginCopy(i, dirs[i]);
        }
        if (apm.status!=0) {
            ok=false;
            prerr("apm.pkgfile_read"
                  <<Keyval("dir",dirs[i])
                  <<Keyval("status",algo::DescribeWaitStatus(apm.status))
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
        ret << "file:" << FileToString(path);
    }
    return ret;
}

// Merge MERGEFILE when one of its sides is a symbolic link.  A link holds no
// lines to merge, so compare each side's value whole; the side that differs from
// the base wins.  When both sides changed it to different values, the merge is a
// conflict that keeps ours.  BASE_FILE and THEIRS_FILE are the copies in the
// two sandboxes.
static void MergeLink(apm::FMergefile &mergefile, algo::strptr base_file, algo::strptr theirs_file) {
    tempstr ours(GetSideValue(mergefile.ours_mode, mergefile.mergefile));
    tempstr base(GetSideValue(mergefile.base_mode, base_file));
    tempstr theirs(GetSideValue(mergefile.theirs_mode, theirs_file));
    bool same_ours = ours == base;
    bool same_theirs = theirs == base;
    if (same_ours && !same_theirs) {
        apm::_db.script << "rm -f "<<strptr_ToBash(mergefile.mergefile) << eol;
        apm::_db.script << "cp -p -P "<<strptr_ToBash(theirs_file)<<" "<<strptr_ToBash(mergefile.mergefile) << eol;
        apm::_db.script << "git add -f "<<strptr_ToBash(mergefile.mergefile) << eol;
    } else if (!same_ours && !same_theirs && ours != theirs) {
        prerr("apm.linkconflict"
              <<Keyval("file",mergefile.mergefile)
              <<Keyval("ours",S_ISLNK(mergefile.ours_mode) ? algo::ReadLink(mergefile.mergefile) : tempstr())
              <<Keyval("theirs",S_ISLNK(mergefile.theirs_mode) ? algo::ReadLink(theirs_file) : tempstr())
              <<Keyval("comment","both sides changed this file, a link on one side; ours is kept"));
    }
}

// -----------------------------------------------------------------------------

// Scan mergefile table and perform per-file 3-way non-history-aware merge
// each file may be existent or non-existent; each file has a mode
// BASE        OURS       THEIRS      RESULT
// exist       exist      exist      3-way merge
// exist       exist      non-exist  delete
// exist       non-exist  exist      no action
// exist       non-exit   non-exist  delete
// non-exist   exist      exist      3-way merge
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
        bool link = S_ISLNK(mergefile.ours_mode) || S_ISLNK(mergefile.theirs_mode) || S_ISLNK(mergefile.base_mode);
        if (link && mergefile.ours_mode != 0 && mergefile.theirs_mode != 0) {
            MergeLink(mergefile, base_file, theirs_file);
        } else if (mergefile.ours_mode != 0 && mergefile.theirs_mode != 0) {
            // git merge-file exits with the conflict count (capped at 127), 255 on error.  A
            // conflict is for the user, so go on and name the file; only an error stops the script.
            _db.script << "git merge-file --no-diff3"
                       <<" -L "<<strptr_ToBash(mergefile.mergefile)
                       <<" -L base"
                       <<" -L package"
                       <<" "<<strptr_ToBash(mergefile.mergefile)
                       <<" "<<(mergefile.base_mode == 0 ? tempstr("/dev/null") : strptr_ToBash(base_file))
                       <<" "<<strptr_ToBash(theirs_file)
                       <<" || { rc=$?; echo \"apm.conflict  file:"<<strptr_ToBash(mergefile.mergefile)<<"  nconflict:$rc\" >&2; [ $rc -lt 128 ]; }"<<eol;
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
    if (!_db.cmdline.dry_run && _db.cmdline.checkclean) {
        lib_git::CheckGitCleanX(".","Please make sure the working directory is clean or use -dry_run");
    }
    tempstr merged_recfile = tempstr() << "temp/apm.merged.ssim";
    tempstr acrtxn_recfile = tempstr() << "temp/apm.acrtxn.ssim";
    bool has_conflict=false;
    tempstr acrtxn;// final acr transaction
    bool ok=true;
    ind_beg(_db_zd_sel_package_curs,package,_db) {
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
            // create file with current package records
            ok = apm::CollectPkgrecToFile(package,_db.ours_recfile);
        }
        if (ok) {
            // create sandbox with new package records
            ok = CreatePackageSandbox(_db.theirs_sandbox,new_package_gitref)==0;
        }
        if (ok) {
            ok = apm::CollectPkgrecFromDir(package.package,_db.theirs_recfile,algo_lib::SandboxDir(_db.theirs_sandbox));
        }
        if (ok) {
            // merge records
            command::acr_dm_proc acr_dm;
            arg_Alloc(acr_dm.cmd)=_db.base_recfile;
            arg_Alloc(acr_dm.cmd)=_db.ours_recfile;
            arg_Alloc(acr_dm.cmd)=_db.theirs_recfile;
            acr_dm.fstdout << ">"<<merged_recfile;
            int status = acr_dm_Exec(acr_dm);
            ok = status==0;
            if (!ok) {
                prerr("apm.recmerge"
                      <<Keyval("recfile",merged_recfile)
                      <<Keyval("status",algo::DescribeWaitStatus(status))
                      <<Keyval("comment","package records could not be merged"));
            }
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
            ok = CreateMergeFiles(package.package,algo_lib::SandboxDir(_db.base_sandbox),algo_lib::SandboxDir(_db.theirs_sandbox));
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
        acr.fstdin << "<"<<acrtxn_recfile;
        if (has_conflict) {
            _db.script << "echo "<<algo::strptr_ToBash("apm: NOTICE: Conflicts found when updating package.") << eol;
            _db.script << "echo "<<algo::strptr_ToBash(tempstr()<<"apm: Please edit file "<<acrtxn_recfile<<" and call") << eol;
            _db.script << "echo "<<algo::strptr_ToBash(tempstr()<<"    "<<acr_ToCmdline(acr)) << eol;
        } else {
            // run the insert command TWICE
            // because on the first run, the meta-data for new tuples is missing
            _db.script << acr_ToCmdline(acr) << eol;
            _db.script << acr_ToCmdline(acr) << eol;
        }
        // re-generate code after updating package
        _db.script << "acr ssimfile -cmd 'mkdir -p data/$ns; touch data/$ns/$name.ssim' | bash"<<eol;
        _db.script << "amc -report:N" << eol;
        // create empty ssimfiles since they are required
        _db.script << "git add data"<<eol;// add new ssimfiles
        _db.script << "update-gitfile" << eol;
    } else {
        algo_lib::_db.exit_code++;
    }
}
