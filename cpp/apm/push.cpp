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
// Source: cpp/apm/push.cpp
//

#include "include/algo.h"
#include "include/apm.h"

// Add ARG to command line COMMAND, which starts with PREFIX; flush COMMAND to OUT and
// restart from PREFIX when it grows too large
static void Xargs(cstring &command, algo::strptr prefix, algo::strptr arg, algo::cstring &out) {
    if (command=="") {
        command<<prefix;
    }
    command << " " << strptr_ToBash(arg);
    if (ch_N(command) > 1000) {
        out << command << eol;
        command = "";
    }
}

// -----------------------------------------------------------------------------

// True when a selected package excludes every row of SSIMFILE (e.g. dev.pkgkey:%).  The
// table is repo-local, so the push neither sends our rows nor deletes the origin's.
static bool LocalTableQ(algo::strptr ssimfile) {
    bool ret = false;
    ind_beg(apm::_db_zd_sel_package_curs, package, apm::_db) {
        ind_beg(apm::package_zd_pkgkey_curs, pkgkey, package) if (pkgkey.exclude) {
            algo::strptr rec = algo::Pathcomp(pkgkey.pkgkey, "/LR");
            ret = ret || (algo::Pathcomp(rec, ":LR") == "%" && algo::Pathcomp(rec, ":LL") == ssimfile);
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when ssim row LINE belongs to the definition of a package the push sends
// (GetDefinedPackage).
static bool SentDefinitionQ(algo::strptr line) {
    apm::FPackage *package = apm::ind_package_Find(apm::GetDefinedPackage(line));
    return package && apm::zd_sel_package_InLlistQ(*package);
}

// -----------------------------------------------------------------------------

// Write the records of origin BASE_DIR to the base record file; the origin is the last
// sync's projection, so the push deletes records the new projection no longer holds.  Leave
// out repo-local rows (LocalTableQ), except the definition of a package the push sends.
// Return success.
static bool CollectOriginRecs(algo::strptr base_dir) {
    tempstr full_recfile = DirFileJoin(algo::GetCurDir(), apm::_db.base_recfile);
    bool ok = true;
    if (apm::EmptyOriginQ(base_dir)) {
        StringToFile("", full_recfile);
    } else {
        command::acr_proc acr;
        acr.cmd.in = DirFileJoin(base_dir, "data");
        acr.cmd.query = "%";
        acr.cmd.loose = true;
        acr.cmd.report = false;
        acr.proc.fstdout = "|";
        acr_Start(acr);
        cstring base;
        ind_beg(algo::FileLine_curs, line, acr.proc.from_stdout) {
            if (!LocalTableQ(algo::Pathcomp(line, " LL")) || SentDefinitionQ(line)) {
                base << line << eol;
            }
        }ind_end;
        algo_lib::ProcWait(acr.proc);
        ok = acr.proc.status == 0;
        if (!ok) {
            prerr("apm.pkgrec_read"
                  <<Keyval("dir",base_dir)
                  <<Keyval("comment","the origin's records could not be read"));
        } else {
            ok = SafeStringToFile(base, full_recfile);
        }
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Add every file git tracks in origin BASE_DIR to the merge table as the base side, so
// the push deletes a file the new projection does not name.  Skip data/ (carried as
// records) and, when no package carries it, the origin's README.md.
static void AddOriginFiles(algo::strptr base_dir) {
    if (!apm::EmptyOriginQ(base_dir)) {
        tempstr out(SysEval(tempstr() << "git -C " << strptr_ToBash(base_dir) << " ls-files", FailokQ(false), 1024*1024*64));
        ind_beg(algo::Line_curs, path, out) {
            bool regenerated = path == apm::GetFrontPagePath() && !apm::ind_mergefile_Find(path);
            if (ch_N(path) > 0 && !algo::StartsWithQ(path, "data/") && !regenerated) {
                apm::SetMergeSide(apm::ind_mergefile_GetOrCreate(path), 1, DirFileJoin(base_dir, path));
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// True when every selected package carrying file PATH carries it as a stub; a push of
// several packages sends the file whole when any carries it whole.
static bool StubFileQ(algo::strptr path) {
    apm::FRec *rec = apm::ind_rec_Find(tempstr() << "dev.gitfile:" << path);
    bool carried = false;
    bool whole = false;
    if (rec) {
        ind_beg(apm::rec_zd_rec_pkgrec_curs, pkgrec, *rec) if (apm::zd_sel_package_InLlistQ(*pkgrec.p_package)) {
            carried = true;
            whole = whole || !pkgrec.stub;
        }ind_end;
    }
    return carried && !whole;
}

// -----------------------------------------------------------------------------

// Mark, in the selected records, the package the push names as current and every package
// it carries as not, so abt_md copies the current package's readmefile to README.md.  The
// origin holds the flag, and an update reads it back as a field the merge leaves to this
// tree.
static void MarkCurrentPackage() {
    ind_beg(apm::_db_zd_selrec_curs,rec,apm::_db) if (rec.p_ssimfile->ssimfile == dmmeta_Ssimfile_ssimfile_dev_package) {
        dev::Package row;
        if (dev::Package_ReadStrptrMaybe(row, tempstr() << rec.tuple)) {
            row.current = Regx_Match(apm::_db.cmdline.package, row.package);
            rec.tuple = algo::Tuple();
            (void)Tuple_ReadStrptrMaybe(rec.tuple, tempstr() << row);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Make origin BASE_DIR equal the projection of the selected packages: the base is the
// whole origin, so every file and record it holds that the projection does not is deleted.
void apm::PushDiff(algo::strptr base_dir) {
    // collect package records in the local dir and the sandbox, then diff them
    zd_selrec_RemoveAll();
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        SelectPkgRecs(package);
    }ind_end;
    MarkCurrentPackage();
    vrfy(SaveSelrecToFile(_db.ours_recfile), "failed to collect package records");
    // Create every ssimfile the package's records live in, so the records land in an origin that
    // never held them.  Directories go first; hold a long touch line until the mkdir lines are out.
    cstring cmd_touch;
    cstring script_touch;
    ind_beg(_db_zd_selrec_curs,rec,_db) if (rec.p_ssimfile->ssimfile == "dmmeta.ssimfile") {
        tempstr ssimfile(Pathcomp(rec.rec,":LR"));
        tempstr path(DirFileJoin(base_dir,tempstr()<<"data/"<<Pathcomp(ssimfile,".LL")<<"/"<<Pathcomp(ssimfile,".LR")<<".ssim"));
        ind_mkdir_GetOrCreate(GetDirName(path));
        Xargs(cmd_touch, "touch", path, script_touch);
    }ind_end;
    cstring cmd_mkdirdata;
    ind_beg(_db_mkdir_curs,mkdir,_db) {
        Xargs(cmd_mkdirdata, "mkdir -p", mkdir.mkdir, _db.script);
    }ind_end;
    _db.script << cmd_mkdirdata << eol;
    _db.script << script_touch << cmd_touch << eol;
    mkdir_RemoveAll();
    zd_selrec_RemoveAll();

    tempstr regx_package=SelPackageRegx();
    vrfy(CollectOriginRecs(base_dir), "failed to collect the origin's records");

    // delete any base records first
    {
        command::acr_proc acr;
        acr.cmd.in = algo::DirFileJoin(base_dir,"data");
        acr.cmd.query = "%";
        acr.cmd.in = _db.base_recfile;
        acr.cmd.del=true;
        acr.proc.fstdout << ">"<<_db.merged_recfile;
        _db.script << acr_ToCmdline(acr) << eol;
    }
    // add merged records
    {
        command::acr_dm_proc acr_dm;
        arg_Alloc(acr_dm.cmd)=_db.base_recfile;
        arg_Alloc(acr_dm.cmd)=_db.ours_recfile;
        acr_dm.cmd.rowid=true;
        acr_dm.proc.fstdout << ">>"<<_db.merged_recfile;
        _db.script << acr_dm_ToCmdline(acr_dm) << eol;
    }
    // apply acr transaction in sandbox directory
    {
        command::acr_proc acr;
        acr.cmd.in = algo::DirFileJoin(base_dir,"data");
        acr.cmd.replace=true;
        acr.cmd.write=true;
        acr.cmd.print=false;
        acr.cmd.report=false;
        acr.proc.fstdin << "<"<<_db.merged_recfile;
        _db.script << acr_ToCmdline(acr) << eol;
    }

    mergefile_RemoveAll();
    // the packages this push sends map files to paths of the projection
    SetCarrierSelected();
    int nconflict = ResolvePkgfile(NULL);
    SetCarrier(NULL);
    vrfy(nconflict == 0, "apm.pkgfile_conflict  comment:'two packages of the push map different files to one path'");
    vrfy(CreateMergeFiles(regx_package,regx_package,"",""),// ours: the packages -t selected
         "failed to collect the package file list");
    AddOriginFiles(base_dir);
    ShipPkgdest();
    if (algo_lib::_db.cmdline.verbose>1) {
        _db.script << "set -x"<<eol;
    }
    // collect directories to be created
    mkdir_RemoveAll();
    ind_beg(_db_mergefile_curs,mergefile,_db) if (mergefile.ours_mode != 0) {
        ind_mkdir_GetOrCreate(GetDirName(DirFileJoin(base_dir,mergefile.mergefile)));
    }ind_end;
    cstring cmd_mkdir;
    ind_beg(_db_mkdir_curs,mkdir,_db) {
        Xargs(cmd_mkdir, "mkdir -p", mkdir.mkdir, _db.script);
    }ind_end;
    _db.script << cmd_mkdir << eol;// flush the rest
    // a stub file is written under temp/apm.stub and the script copies that; a mapped path is
    // copied from its source
    ind_beg(_db_mergefile_curs,mergefile,_db) {
        if (mergefile.ours_mode != 0) {
            tempstr src(mergefile.ours_file);
            if (StubFileQ(mergefile.mergefile)) {
                src = DirFileJoin("temp/apm.stub", mergefile.mergefile);
                CreateDirRecurse(GetDirName(src));
                StringToFile(GetStubText(mergefile.mergefile), src);
            }
            // -P preserves soft links, -p mode/permissions
            _db.script << "cp -P -p " << strptr_ToBash(src)
                       << " " << strptr_ToBash(DirFileJoin(base_dir,mergefile.mergefile))<< eol;
        }
    }ind_end;
    _db.script << "pushd "<<strptr_ToBash(base_dir)<<eol;
    cstring git_add;
    cstring git_rm;
    ind_beg(_db_mergefile_curs,mergefile,_db) {
        if (mergefile.ours_mode==0) {
            Xargs(git_rm, "git rm -f", mergefile.mergefile, _db.script);
        } else {
            Xargs(git_add, "git add -f -N", mergefile.mergefile, _db.script);
        }
    }ind_end;
    _db.script <<git_add<<eol;// flush the rest
    _db.script <<git_rm<<eol;
    _db.script <<"popd"<<eol;
}

// -----------------------------------------------------------------------------

// Refuse a push onto an origin that has moved past the last sync: the push replaces the
// projection at the package's baseref, so another HEAD holds unmerged changes it would
// delete (apm -update merges them first).  Check only the packages the command names,
// since carried packages have baserefs of their own origins.
static void CheckOriginAtBaseref(algo::strptr base_dir) {
    if (!apm::EmptyOriginQ(base_dir)) {
        ind_beg(apm::_db_zd_sel_package_curs, package, apm::_db) {
            apm::FPkgupstream *pkgupstream = Regx_Match(apm::_db.cmdline.package, package.package) ? apm::GetPkgupstream(package) : NULL;
            if (pkgupstream) {
                algo_lib::PushDir(base_dir);
                tempstr base(apm::RevParseMaybe(pkgupstream->baseref));
                tempstr head(apm::RevParseMaybe("HEAD"));
                algo_lib::PopDir();
                vrfy(base != "" && base == head, tempstr() << "apm.origin_moved"
                     << Keyval("package", package.package)
                     << Keyval("baseref", pkgupstream->baseref)
                     << Keyval("head", head)
                     << Keyval("comment", "the origin is not at the last sync; run apm -update first"));
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Push local differences between ORIGIN and the current directory to ORIGIN's directory.
// The directory must start clean and -origin must be given.
void apm::Main_Push() {
    vrfy(zd_sel_package_N()>0, "no package selected");
    tempstr base_dir(_db.cmdline.origin);
    vrfy(DirectoryQ(base_dir),"-push only works with a directory name. please make sure -origin is a valid directory");
    vrfy(base_dir!="", "-push requires -origin");

    // check that origin directory is clean
    vrfy(Trimmed(algo::SysEval(tempstr()<<"cd "<<base_dir<<" && git ls-files -m",FailokQ(false)))==""
         , "origin directory not clean");

    vrfy(CheckLicense()==0, "apm.license  comment:'an open-source package holds proprietary or copyleft content'");
    CheckOriginAtBaseref(base_dir);
    PushDiff(base_dir);

    // the origin's tools may not be built, so the steps below run this tree's acr, which reads
    // the schema from the data it is given
    tempstr bindir(DirFileJoin(algo::GetCurDir(),_db.cmdline.binpath));
    _db.script << "pushd "<<strptr_ToBash(base_dir)<<eol;
    _db.script << strptr_ToBash(DirFileJoin(bindir,"acr"))<<" ssimfile -cmd 'mkdir -p data/$ns; touch data/$ns/$name.ssim' | bash"<<eol;
    // an ssimfile whose table the projection no longer has leaves the origin
    _db.script << "comm -23 <(git ls-files 'data/*.ssim' | sort) <("<<strptr_ToBash(DirFileJoin(bindir,"acr"))
               <<" ssimfile -cmd 'echo data/$ns/$name.ssim' | bash | sort) | xargs -r git rm -q -f"<<eol;
    _db.script << "git add -N data"<<eol;// add new ssimfiles
    _db.script << "PATH="<<strptr_ToBash(bindir)<<":\"$PATH\" "<<strptr_ToBash(DirFileJoin(bindir,"update-gitfile"))<<eol;// rebuild gitfile table
    _db.script << "popd" << eol;
    _db.script << "echo "<<algo::strptr_ToBash(tempstr()<<"changes pushed to "<<base_dir) << eol;
}
