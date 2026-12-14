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
// Source: cpp/apm/show.cpp
//

#include "include/algo.h"
#include "include/apm.h"
#include "include/lib_git.h"
#include "include/sha.h"

// -----------------------------------------------------------------------------

// Topologically sort selected records and save them to file RECFILE.  Return
// success.  A failed write leaves RECFILE absent and every later reader sees an
// empty record set, so this reports the failure with the file and the errno; the
// caller decides what it means for the run.
bool apm::SaveSelrecToFile(algo::strptr recfile) {
    tempstr recs;
    DeleteFile(recfile);
    ind_beg(_db_zd_selrec_curs,rec,_db) {
        recs << rec.tuple << eol;
    }ind_end;
    return algo::SaveFile(recs,recfile,"apm.recfile_write","package records could not be written; the records they select were not acted on");
}

// -----------------------------------------------------------------------------

// Save local package definitions to file
void apm::SavePackageDefs(algo::strptr filename) {
    cstring str;
    ind_beg(_db_package_curs,package,_db) {
        dev::Package out;
        package_CopyOut(package,out);
        str << out << eol;
    }ind_end;
    ind_beg(_db_pkgdep_curs,pkgdep,_db) {
        dev::Pkgdep out;
        pkgdep_CopyOut(pkgdep,out);
        str << out << eol;
    }ind_end;
    ind_beg(_db_pkgkey_curs,pkgkey,_db) {
        dev::Pkgkey out;
        pkgkey_CopyOut(pkgkey,out);
        str << out << eol;
    }ind_end;
    ind_beg(_db_pkgfile_curs,pkgfile,_db) {
        dev::Pkgfile out;
        pkgfile_CopyOut(pkgfile,out);
        str << out << eol;
    }ind_end;
    StringToFile(str,filename);
}

// -----------------------------------------------------------------------------

// Return true if DIR is a repository no package has reached yet: it has no data
// directory, as in a fresh checkout that a first push populates.  An empty DIR
// names the current directory, which is never empty.
bool apm::EmptyOriginQ(algo::strptr dir) {
    return dir != "" && !DirectoryQ(DirFileJoin(dir,"data"));
}

// -----------------------------------------------------------------------------

// Collect the records of the packages REGX_PACKAGE matches, and of every package
// they depend on, from directory DIR into RECFILE: the base or theirs side of an
// update's record merge, the set whose files CreateMergeFiles lists.  Return success.
// The child runs inside DIR so results are predictable.  Its stdout redirect
// truncates RECFILE, so a failed child leaves an empty file that reads like a
// package with no records, and a merge would conclude every record was deleted.
// The wait status tells the two apart, so this reports it.  The child is waited
// for after the current directory is restored.
bool apm::CollectPkgrecFromDir(algo::strptr regx_package, algo::strptr recfile, algo::strptr dir) {
    tempstr full_recfile=DirFileJoin(algo::GetCurDir(),recfile);
    bool ok = true;
    command::apm_proc apm;
    apm.path = GetApmPath(dir);
    if (_db.cmdline.l) { // use local package definitions
        apm.cmd.pkgdata = DirFileJoin(algo::GetCurDir(),_db.pkgdata_recfile);
    }
    algo_lib::PushDir(dir);
    apm.cmd.package.expr=regx_package;
    apm.cmd.showrec=true;
    apm.cmd.t=true;// include dependencies
    // make filename absolute because we're now in a different directory
    apm.proc.fstdout << ">"<<full_recfile;
    apm_Start(apm);
    algo_lib::PopDir();
    algo_lib::ProcWait(apm.proc);
    ok = apm.proc.status==0;
    if (!ok) {
        prerr("apm.pkgrec_read"
              <<Keyval("dir",dir)
              <<Keyval("recfile",recfile)
              <<Keyval("status",algo::DescribeWaitStatus(apm.proc.status))
              <<Keyval("comment","package records could not be read from the directory"));
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Append NAME to regx OUT of style sql so that it matches NAME alone, escaping every
// character the style reads as an operator.
static void AppendSqlLiteral(cstring &out, algo::strptr name) {
    frep_(i,ch_N(name)) {
        if (strchr("\\%_()[]|", name[i])) {
            out << '\\';
        }
        out << name[i];
    }
}

// -----------------------------------------------------------------------------

// Return a regx of style sql that matches PACKAGE and each package of this tree whose
// dev.package row THEIRS_RECFILE holds, each by its whole name: the packages whose
// records and files this tree contributes to an update's merge.  The incoming version
// decides which packages the merge covers, so a dependency it adds on a package this
// tree holds merges this tree's copy with no base, and a package whose dependency it drops
// leaves the merge with its records and files as they are here, since a row or file
// on the base side alone is neither deleted nor merged.  The set is closed under the
// incoming version's dependencies, so the ours side reads it with no walk of its own.
tempstr apm::OriginPackageRegx(apm::FPackage &package, algo::strptr theirs_recfile) {
    tempstr ret("(");
    AppendSqlLiteral(ret,package.package);
    ind_beg(algo::FileLine_curs,line,theirs_recfile) {
        dev::Package row;
        if (StartsWithQ(line,"dev.package ") && dev::Package_ReadStrptrMaybe(row,line)
            && ind_package_Find(row.package) && row.package != package.package) {
            ret << "|";
            AppendSqlLiteral(ret,row.package);
        }
    }ind_end;
    ret << ")";
    return ret;
}

// -----------------------------------------------------------------------------

// Select all package records, save them into a temporary file and print them.
void apm::Main_Showrec() {
    _db.script <<" set -x"<<eol;
    zd_selrec_RemoveAll();
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        SelectPkgRecs(package);
    }ind_end;
    algo_lib::FTempfile tempfile;
    TempfileInitX(tempfile, "apm.recs");
    vrfy(SaveSelrecToFile(tempfile.filename), "error creating records file");
    zd_selrec_RemoveAll();
    prlog(FileToString(tempfile.filename));
}

// -----------------------------------------------------------------------------

// Show selected package's files
// Throw exception on error
void apm::Main_Showfile() {
    _db.script <<" set -x"<<eol;
    zd_selrec_RemoveAll();
    // select package records
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        SelectPkgRecs(package);
    }ind_end;
    // ssimfiles are excluded from the list of package files
    // they are merged separately with acr_dm
    algo_lib::Regx regx_exclude;
    Regx_ReadAcr(regx_exclude,"dev.gitfile:data/%/%.ssim",true);
    // extract just gitfile records and print them
    apm::FSsimfile *gitfile=ind_ssimfile_Find("dev.gitfile");
    for (apm::FRec *rec=zd_selrec_First(); rec;) {
        apm::FRec *next=zd_selrec_Next(*rec);
        if (rec->p_ssimfile == gitfile && !Regx_Match(regx_exclude,rec->rec)) {
            prlog(rec->tuple);
        } else {
            zd_selrec_Remove(*rec);
        }
        rec=next;
    }
    zd_selrec_RemoveAll();
}

// -----------------------------------------------------------------------------

// Return one line "<holder>\t<years>" for each copyright that the header of the
// file at PATH states, in the form src_ed -hdr writes: "// Copyright (C) 2023-2024 AlgoRND".
// The header is the file's first twenty lines.  A line with a letter, a digit or
// an underscore before "Copyright (C) " is prose about a copyright, so it states none.
static tempstr GetHeaderCopyright(algo::strptr path) {
    tempstr ret;
    algo::FileLine_curs curs;
    algo::FileLine_curs_Reset(curs, path);
    for (int nline = 0; nline < 20 && algo::FileLine_curs_ValidQ(curs); nline++) {
        algo::strptr line = algo::FileLine_curs_Access(curs);
        int pos = algo::FindStr(line, "Copyright (C) ");
        bool header = pos >= 0;
        for (int i = 0; header && i < pos; i++) {
            header = !algo_lib::IdentCharQ(line[i]);
        }
        if (header) {
            algo::strptr rest = algo::ch_RestFrom(line, pos + 14);
            ret << algo::Trimmed(algo::Pathcomp(rest, " LR")) << "\t" << algo::Pathcomp(rest, " LL") << eol;
        }
        algo::FileLine_curs_Next(curs);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the "Copyright <years> <holder>" line of HOLDER, a dev.copyright row,
// from LINES, the "<holder>\t<years>" lines of GetHeaderCopyright.  The years run
// from the first year any of those lines gives to the last.  Return the empty
// string when no line names HOLDER.
static tempstr GetNoticeCopyright(algo::strptr holder, algo::strptr lines) {
    u32 first = 0;
    u32 last = 0;
    ind_beg(algo::Line_curs, line, lines) if (algo::Pathcomp(line, "\tLL") == holder) {
        algo::strptr years = algo::Pathcomp(line, "\tLR");
        u32 from = 0;
        u32 to = 0;
        if (u32_ReadStrptrMaybe(from, algo::Pathcomp(years, "-LL")) && u32_ReadStrptrMaybe(to, algo::Pathcomp(years, "-RR"))) {
            first = first == 0 || from < first ? from : first;
            last = to > last ? to : last;
        }
    }ind_end;
    tempstr ret;
    if (first > 0) {
        ret << "Copyright " << first;
        if (last > first) {
            ret << "-" << last;
        }
        ret << " " << holder << eol;
    }
    return ret;
}

// -----------------------------------------------------------------------------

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
void apm::Main_Notice() {
    apm::FSsimfile *gitfile = ind_ssimfile_Find("dev.gitfile");
    apm::FSsimfile *copyright = ind_ssimfile_Find("dev.copyright");
    ind_beg(_db_zd_sel_package_curs, package, _db) if (ch_N(package.notice) > 0 && gitfile && copyright) {
        SetCarrier(&package);
        tempstr lines;
        tempstr thirdparty;
        tempstr lastdir;
        ind_beg(ssimfile_c_ssimfile_rec_curs, rec, *gitfile) if (CarriedQ(rec)) {
            algo::strptr path = attrs_Find(rec.tuple, 0)->value;
            algo::strptr below = algo::Pathcomp(path, "/LR");
            algo::strptr dir = algo::Pathcomp(below, "/LL");
            if (!StartsWithQ(path, "extern/")) {
                lines << GetHeaderCopyright(path);
            } else if (dir != lastdir && dir != below) {
                thirdparty << "  extern/" << dir << eol;
                lastdir = dir;
            }
        }ind_end;
        tempstr text;
        text << package.comment << eol;
        for (int pass = 0; pass < 2; pass++) {
            ind_beg(ssimfile_c_ssimfile_rec_curs, rec, *copyright) if ((attr_GetString(rec.tuple, "dflt") == "Y") == (pass == 0)) {
                text << GetNoticeCopyright(attr_GetString(rec.tuple, "copyright"), lines);
            }ind_end;
        }
        if (ch_N(thirdparty) > 0) {
            text << eol << "Third-party code that keeps the license its own files state:" << eol << thirdparty;
        }
        if (!algo::SaveFile(text, package.notice, "apm.notice_write", "the notice file could not be written")) {
            algo_lib::_db.exit_code = 1;
        }
        prlog("apm.notice"
              <<Keyval("package", package.package)
              <<Keyval("file", package.notice));
    }ind_end;
    SetCarrier(NULL);
}

// -----------------------------------------------------------------------------

static tempstr ComputeSha1(strptr gitfile) {
    Sha1Ctx sha1;
    tempstr content = algo::FileToString(gitfile);
    Update(sha1,algo::strptr_ToMemptr(content));
    Finish(sha1);
    algo::Signature sig = GetDigest(sha1);
    tempstr out;
    strptr_PrintBase64(algo::memptr_ToStrptr(signature_Getary(sig)), out);
    return out;
}

static tempstr ComputeSha1NoteMaybe(apm::FRec& rec) {
    tempstr ret;
    if (rec.p_ssimfile->ssimfile == dmmeta_Ssimfile_ssimfile_dev_gitfile) {
        algo::Attr* attr = algo::attr_Find(rec.tuple, "gitfile");
        if (attr && !lib_git::FindGendir(attr->value)) {
            tempstr sha1 = ComputeSha1(attr->value);
            ret << "# SHA1 = " << sha1 << eol;
        }
    }
    return ret;
}

// Print the records of every selected package to stdout, in sorted order, with a
// sha1 note above each hand-written file the package carries.  The records are a
// view of the package, computed when asked for and kept out of git.
void apm::Main_Generate() {
    ind_beg(apm::_db_package_curs, package, apm::_db) {
        if (Regx_Match(_db.cmdline.package, package.package)) {
            zd_selrec_RemoveAll();
            SelectPkgRecs(package);

            apm::c_rec_RemoveAll();
            ind_beg(apm::_db_zd_selrec_curs, rec, apm::_db) {
                apm::c_rec_Insert(rec);
            }ind_end;
            apm::c_rec_QuickSort();

            tempstr recs;
            ind_beg(apm::_db_c_rec_curs, rec, apm::_db) {
                // non-generated files get a comment with their SHA1 to track the changes
                recs << ComputeSha1NoteMaybe(rec);
                recs << rec.tuple << eol;
            }ind_end;

            prlog(recs);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// List packages in topological order
void apm::Main_List() {
    algo_lib::FTxttbl tbl;
    AddCol(tbl,"package");
    AddCol(tbl,"depends");
    AddCol(tbl,"comment");
    // show packages in topological order
    ind_beg(_db_zd_topo_package_curs,package,_db) {
        AddRow(tbl);
        AddCell(tbl)=package.package;
        {
            cstring dep;
            algo::ListSep ls;
            ind_beg(package_c_pkgdep_curs,pkgdep,package) {
                dep<<ls<<parent_Get(pkgdep);
            }ind_end;
            AddCell(tbl)=dep;
        }
        AddCell(tbl)=package.comment;
    }ind_end;
    cstring out;
    FTxttbl_Print(tbl,out);
    prlog(out);
}

// -----------------------------------------------------------------------------

// Collect this tree's records of the packages OURS_REGX matches (OriginPackageRegx),
// as this process loaded them, into file RECFILE: the ours side of an update, whose
// package definitions (-pkgdata, exclusions) are this process's.  Return success.
bool apm::CollectPkgrecToFile(algo::strptr ours_regx, algo::strptr recfile) {
    algo_lib::Regx regx;
    Regx_ReadSql(regx, ours_regx, true);
    zd_selrec_RemoveAll();
    ind_beg(_db_package_curs,package,_db) if (Regx_Match(regx,package.package)) {
        SelectPkgRecs(package);
    }ind_end;
    bool ok=SaveSelrecToFile(recfile);
    zd_selrec_RemoveAll();
    return ok;
}
