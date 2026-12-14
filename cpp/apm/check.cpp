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
// Source: cpp/apm/check.cpp
//

#include "include/algo.h"
#include "include/apm.h"
#include "include/lib_git.h"

void apm::Main_Check() {
    if (CheckExtended() > 0) {
        algo_lib::_db.exit_code=1;
    }
    if (CheckLicense() > 0) {
        algo_lib::_db.exit_code=1;
    }
    if (CheckOwner() > 0) {
        algo_lib::_db.exit_code=1;
    }
    if (CheckDangling() > 0) {
        algo_lib::_db.exit_code=1;
    }
    if (CheckMixedFile() > 0) {
        algo_lib::_db.exit_code=1;
    }
    if (CheckSyncPair() > 0) {
        algo_lib::_db.exit_code=1;
    }
    if (CheckUnclaimed() > 0) {
        algo_lib::_db.exit_code=1;
    }
    if (CheckKeyword() > 0) {
        algo_lib::_db.exit_code=1;
    }
    if (CheckLink() > 0) {
        algo_lib::_db.exit_code=1;
    }
    if (CheckPkgfile() > 0) {
        algo_lib::_db.exit_code=1;
    }
    // Each pkgkey must match at least one record, judged before closure, exclusion or subtraction,
    // since an exclusion or extender-claimed key keeps no pkgrec yet names real records.
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        ind_beg(package_zd_pkgkey_curs,pkgkey,package) {
            if (pkgkey.n_explicit==0) {
                prlog("apm.emptykey"
                      <<Keyval("pkgkey",pkgkey.pkgkey)
                      <<Keyval("comment","this key doesn't match any records"));
                dev::Pkgkey out;
                pkgkey_CopyOut(pkgkey,out);
                prlog("acr.delete  "<<out);
                algo_lib::_db.exit_code=1;
            }
        }ind_end;
    }ind_end;

    // each namespace must belong to a package

    // ssimfiles under data/ are not named in a pkgkey, since the namespace picks up its
    // records
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        ind_beg(package_zd_pkgkey_curs,pkgkey,package) {
            if (StartsWithQ(key_Get(pkgkey),"dmmeta.ssimfile:data/")) {
                prlog("apm.badkey"
                      <<Keyval("pkgkey",pkgkey.pkgkey)
                      <<Keyval("comment","ssimfiles should not be included in package definition directly"));
                dev::Pkgkey out;
                pkgkey_CopyOut(pkgkey,out);
                prlog("acr.delete  "<<out);
                algo_lib::_db.exit_code=1;
            }
        }ind_end;
    }ind_end;

    // A stub key says how a file the package carries leaves and selects nothing, so a
    // closure or an exclusion on it would be a second meaning the key drops.
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        ind_beg(package_zd_pkgkey_curs,pkgkey,package) {
            if (pkgkey.stub && (pkgkey.up || pkgkey.down || pkgkey.ref || pkgkey.exclude)) {
                prlog("apm.badkey"
                      <<Keyval("pkgkey",pkgkey.pkgkey)
                      <<Keyval("comment","a stub key takes no closure and excludes nothing; set up, down, ref and exclude to N"));
                algo_lib::_db.exit_code=1;
            }
        }ind_end;
    }ind_end;

    // any pkgkey that's dominated by another pkgkey can be eliminated

    // a record in more than one package needs a package dependency between the later and the
    // earlier package

    // A package and the packages extending it must not claim one namespace, or the extender's
    // capture silently removes every record of it from the distribution.  Report per namespace.
    ind_beg(_db_pkgdep_curs,pkgdep,_db) if (pkgdep.pkgdeptype == dev_pkgdeptype_extend) {
        ind_beg(package_zd_pkgkey_curs,pkgkey,*pkgdep.p_package) if (!pkgkey.exclude) {
            tempstr ns(Pathcomp(key_Get(pkgkey),":LR"));
            tempstr parent_key(dev::Pkgkey_Concat_package_key(pkgdep.p_parent->package,tempstr()<<"dmmeta.ns:"<<ns));
            apm::FPkgkey *found = StartsWithQ(key_Get(pkgkey),"dmmeta.ns:") ? ind_pkgkey_Find(parent_key) : NULL;
            if (found && !found->exclude) {
                prlog("apm.doubleclaim"
                      <<Keyval("ns",ns)
                      <<Keyval("package",pkgdep.p_package->package)
                      <<Keyval("parent",pkgdep.p_parent->package)
                      <<Keyval("comment","both claim this namespace; the extender's claim removes the parent's records"));
                algo_lib::_db.exit_code=1;
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the record that carries the license REC falls under: its own license field
// (namespace, script file, system library), else the target's namespace for a source file
// however selected, else the library a target links.  NULL for a link to no known library.
static apm::FRec *GetLicenseOwner(apm::FRec &rec) {
    apm::FRec *ret = &rec;
    if (rec.p_ssimfile->ssimfile == "dev.targsrc") {
        ret = apm::ind_rec_Find(tempstr()<<"dmmeta.ns:"<<Pathcomp(attrs_Find(rec.tuple,0)->value,"/LL"));
    } else if (rec.p_target) {
        ret = apm::ind_rec_Find(tempstr()<<"dmmeta.ns:"<<Pathcomp(rec.p_target->rec,":LR"));
    } else if (rec.p_ssimfile->ssimfile == "dev.targsyslib") {
        ret = NULL;
        ind_beg(apm::rec_c_parent_curs, parentrec, rec) {
            if (parentrec.p_ssimfile->ssimfile == "dev.syslib") {
                ret = &parentrec;
            }
        }ind_end;
    }
    return ret;
}

// Return the dev.license record REC falls under, or NULL.  OWNER is REC's license owner
// (GetLicenseOwner); a row with no license of its own takes its table's namespace's.
static apm::FRec *GetLicenseRec(apm::FRec &rec, apm::FRec *owner) {
    apm::FRec *ret = NULL;
    if (owner) {
        ind_beg(apm::rec_c_parent_curs, parentrec, *owner) {
            if (parentrec.p_ssimfile->ssimfile == "dev.license") {
                ret = &parentrec;
            }
        }ind_end;
    }
    apm::FRec *tablens = ret ? NULL : apm::ind_rec_Find(tempstr() << "dmmeta.ns:" << Pathcomp(rec.p_ssimfile->ssimfile,".LL"));
    if (tablens && tablens != owner) {
        ind_beg(apm::rec_c_parent_curs, parentrec, *tablens) {
            if (parentrec.p_ssimfile->ssimfile == "dev.license") {
                ret = &parentrec;
            }
        }ind_end;
    }
    return ret;
}

// True when this tree evaluates PACKAGE as the tree that defines it does.  An extended
// package holds its keys' records less the extender's, so a distribution without the
// extender would report on records the package never ships.  Evaluate it when it is not
// extended, an extender is present, or no package of this tree builds on it.  A package
// this tree installs (FPackage.installed) is never evaluated here: its origin checks it.
bool apm::EvaluatedHereQ(apm::FPackage &package) {
    bool extender = false;
    bool builder = false;
    ind_beg(apm::package_c_pkgdep_parent_curs, pkgdep, package) {
        extender = extender || pkgdep.pkgdeptype == apm::dev_pkgdeptype_extend;
        builder = builder || !(pkgdep.pkgdeptype == apm::dev_pkgdeptype_contain);
    }ind_end;
    return !package.installed && (!package.extended || extender || !builder);
}

// -----------------------------------------------------------------------------

// Report every extended package not named in dev.package.extended, and drop every
// selected package this tree does not evaluate (EvaluatedHereQ) from the selection;
// return the number reported.  -check is the one action, so the reduced selection ends
// with it.
int apm::CheckExtended() {
    int ret = 0;
    ind_beg(_db_pkgdep_curs, pkgdep, _db) if (pkgdep.pkgdeptype == dev_pkgdeptype_extend && !pkgdep.p_parent->extended) {
        prerr("apm.extended"
              <<Keyval("package",pkgdep.p_parent->package)
              <<Keyval("extender",pkgdep.p_package->package)
              <<Keyval("comment","a package that another extends sets extended:Y"));
        ret++;
    }ind_end;
    ind_beg(_db_package_curs, package, _db) if (zd_sel_package_InLlistQ(package) && !EvaluatedHereQ(package)) {
        prlog("apm.check_skip"
              <<Keyval("package",package.package)
              <<Keyval("comment",package.installed
                       ? "this tree installs the package, and its origin checks it"
                       : "an extender reduces this package, and a package here builds on it without the extender"));
        zd_sel_package_Remove(package);
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Report every record of each selected open-source package whose license forbids it
// there; return how many.  A package this tree does not evaluate (EvaluatedHereQ) is the
// defining tree's to check.  An open package may carry no proprietary, empty or copyleft
// license (GPL), because the license would bind every program linked against it; this
// includes a system library a target links.  Each finding names package, record and
// license.
// A file's own header can state a license: report apm.proprietary_header and
// apm.copyleft_header whatever the owner's license says.
int apm::CheckLicense() {
    int ret = 0;
    ind_beg(_db_zd_sel_package_curs,package,_db) if (package.opensource && EvaluatedHereQ(package)) {
        zd_selrec_RemoveAll();
        SelectPkgRecs(package);
        ind_beg(_db_zd_selrec_curs,rec,_db) {
            apm::FRec *owner = GetLicenseOwner(rec);
            apm::FRec *license = GetLicenseRec(rec, owner);
            algo::Attr *field = owner ? attr_Find(owner->tuple,"license") : NULL;
            bool unlicensed = field && field->value == "";
            bool proprietary = !unlicensed && license && attr_GetString(license->tuple,"proprietary") == "Y";
            bool copyleft = !unlicensed && license
                && attr_GetString(license->tuple,"copyleft") == "Y";
            tempstr header(rec.p_ssimfile->ssimfile == "dev.gitfile" ? algo::GetHeaderLicense(attrs_Find(rec.tuple,0)->value) : tempstr());
            apm::FRec *header_license = ch_N(header) ? apm::ind_rec_Find(tempstr()<<"dev.license:"<<header) : NULL;
            bool header_proprietary = !proprietary && header_license && attr_GetString(header_license->tuple,"proprietary") == "Y";
            bool header_copyleft = !copyleft && header_license && attr_GetString(header_license->tuple,"copyleft") == "Y";
            bool header_bad = header_proprietary || header_copyleft;
            if (proprietary || copyleft || unlicensed || header_bad) {
                prerr((unlicensed ? "apm.unlicensed" : proprietary ? "apm.proprietary" : copyleft ? "apm.copyleft"
                       : header_proprietary ? "apm.proprietary_header" : "apm.copyleft_header")
                      <<Keyval("package",package.package)
                      <<Keyval("rec",rec.rec)
                      <<Keyval("license",unlicensed ? algo::strptr("") : header_bad ? algo::strptr(header_license->rec) : algo::strptr(license->rec)));
                ret++;
            }
        }ind_end;
        zd_selrec_RemoveAll();
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when the carrier set (SetCarrier) holds an owner of REC, a dev.gitfile record: the
// target whose dev.targsrc row lists it, or the dev.scriptfile row naming it.  An owner
// counts only when the package carries it, else the license rows are missing.
static bool OwnedQ(apm::FRec &rec) {
    bool ret = rec.p_target && apm::CarriedQ(*rec.p_target);
    ind_beg(apm::rec_c_child_curs, child, rec) {
        ret = ret || (child.p_ssimfile->ssimfile == "dev.scriptfile" && apm::CarriedQ(child));
    }ind_end;
    return ret;
}

// Report each code file of an open package whose owning target or script the package does
// not carry; return how many.  A file whose dev.ext row marks it code must be a
// dev.targsrc source or dev.scriptfile script of a carried owner (OwnedQ), else nothing
// states its license.  A generated file (lib_git::FindGendir) and extern/ are exempt.
// The check reads the file extension, so an extensionless script passes.
int apm::CheckOwner() {
    int ret = 0;
    ind_beg(_db_zd_sel_package_curs,package,_db) if (package.opensource && EvaluatedHereQ(package)) {
        SetCarrier(&package);
        zd_selrec_RemoveAll();
        SelectPkgRecs(package);
        ind_beg(_db_zd_selrec_curs,rec,_db) if (rec.p_ssimfile->ssimfile == "dev.gitfile") {
            algo::strptr path = attrs_Find(rec.tuple,0)->value;
            apm::FRec *ext = apm::ind_rec_Find(tempstr()<<"dev.ext:"<<Pathcomp(path,"/RR.LR.RR"));
            bool code = ext && attr_GetString(ext->tuple,"code") == "Y";
            bool exempt = lib_git::FindGendir(path) || StartsWithQ(path,"extern/");
            if (code && !exempt && !OwnedQ(rec)) {
                prerr("apm.unowned"
                      <<Keyval("package",package.package)
                      <<Keyval("gitfile",path)
                      <<Keyval("comment","code file whose owner the package lacks; add a dev.targsrc row, or carry the target that lists it"));
                ret++;
            }
        }ind_end;
        zd_selrec_RemoveAll();
    }ind_end;
    SetCarrier(NULL);
    return ret;
}

// -----------------------------------------------------------------------------

// Report every record of each selected package that references a record the package does
// not carry; return how many.  An empty repository holds the package and its builds-on
// only, so acr -check and amc would fail on such a reference.
int apm::CheckDangling() {
    int ret = 0;
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        SetCarrier(&package);
        zd_selrec_RemoveAll();
        SelectPkgRecs(package);
        ind_beg(_db_zd_selrec_curs,rec,_db) {
            ind_beg(rec_c_parent_curs,parentrec,rec) {
                if (!CarriedQ(parentrec)) {
                    prerr("apm.dangling"
                          <<Keyval("package",package.package)
                          <<Keyval("rec",rec.rec)
                          <<Keyval("references",parentrec.rec));
                    ret++;
                }
            }ind_end;
        }ind_end;
        zd_selrec_RemoveAll();
    }ind_end;
    SetCarrier(NULL);
    return ret;
}

// -----------------------------------------------------------------------------

// Report every source file defining user functions for records a selected package
// carries and for records it does not; return how many.  apm publishes a file whole, so
// the fix is to split it, one owner per file.  Only a package that builds the file's
// target is asked.  Each finding names the file, one record on each side and the counts.
int apm::CheckMixedFile() {
    int ret = 0;
    apm::FSsimfile *targsrc_ssimfile = ind_ssimfile_Find("dev.targsrc");
    ind_beg(_db_zd_sel_package_curs,package,_db) if (targsrc_ssimfile) {
        SetCarrier(&package);
        ind_beg(ssimfile_c_ssimfile_rec_curs,targsrc,*targsrc_ssimfile) {
            algo::strptr key = attrs_Find(targsrc.tuple,0)->value;
            apm::FRec *file = ind_rec_Find(tempstr() << "dev.gitfile:" << Pathcomp(key,"/LR"));
            apm::FRec *ns = ind_rec_Find(tempstr() << "dmmeta.ns:" << Pathcomp(key,"/LL"));
            apm::FRec *carried = NULL;
            apm::FRec *missing = NULL;
            int ncarried = 0;
            int nmissing = 0;
            if (file && ns && CarriedQ(*ns)) {
                ind_beg(rec_c_extrn_curs,target,*file) {
                    if (CarriedQ(target)) {
                        carried = &target;
                        ncarried++;
                    } else {
                        missing = &target;
                        nmissing++;
                    }
                }ind_end;
            }
            if (carried && missing) {
                prerr("apm.mixedfile"
                      <<Keyval("package",package.package)
                      <<Keyval("file",file->rec)
                      <<Keyval("carried",carried->rec)
                      <<Keyval("missing",missing->rec)
                      <<Keyval("ncarried",ncarried)
                      <<Keyval("nmissing",nmissing)
                      <<Keyval("comment","the file defines functions for records on both sides; split it, one owner per file"));
                ret++;
            }
        }ind_end;
    }ind_end;
    SetCarrier(NULL);
    return ret;
}

// -----------------------------------------------------------------------------

// Return how many files the projection of this tree at LOCALREF and the origin ORIGIN
// at BASEREF disagree on, for PACKAGE's destination PKGUPSTREAM.  A file only one side
// holds means the sync pair does not correspond; contents and data/ are not compared.
// With REPORT, name each such file as apm.syncdrift; -check lists them, and -reset only
// under -v, since an origin that is a whole tree differs from the projection in
// thousands of files.
int apm::CountSyncDrift(apm::FPackage &package, algo::strptr pkgupstream, algo::strptr origin, algo::strptr baseref, algo::strptr localref, bool report) {
    int ret = 0;
    tempstr base = FetchPackageOrigin(pkgupstream,origin,baseref);
    vrfy(base != "", tempstr() << "apm.syncpair  comment:'the baseref could not be fetched'" << Keyval("baseref",baseref));
    vrfy(CreatePackageSandbox(_db.base_sandbox,localref)==0, "apm.syncpair  comment:'the localref could not be checked out'");
    mergefile_RemoveAll();
    // the push publishes the package with the packages it contains and builds on, which are
    // exactly the carrier set
    SetCarrier(&package);
    algo::ListSep ls("|");
    tempstr expr;
    ind_beg(_db_package_curs,carrier,_db) if (carrier.visited) {
        expr << ls << carrier.package;
    }ind_end;
    (void)ResolvePkgfile(&package);
    SetCarrier(NULL);
    command::apm_proc apm;
    apm.path = GetOurApmPath();
    apm.cmd.package.expr = tempstr() << "(" << expr << ")";
    apm.cmd.showfile = true;
    apm.proc.fstdout = "|";
    algo_lib::PushDir(algo_lib::SandboxDir(_db.base_sandbox));
    apm_Start(apm);
    algo_lib::PopDir();
    ind_beg(algo::FileLine_curs,line,apm.proc.from_stdout) {
        dev::Gitfile gitfile;
        if (Gitfile_ReadStrptrMaybe(gitfile,line) && !StartsWithQ(gitfile.gitfile,"data/")) {
            ind_mergefile_GetOrCreate(gitfile.gitfile).ours_mode = 1;
        }
    }ind_end;
    algo_lib::ProcWait(apm.proc);
    vrfy(apm.proc.status == 0, "apm.syncpair  comment:'the projection at localref could not be evaluated'");
    ind_beg(_db_pkgdest_curs,pkgdest,_db) {
        ind_mergefile_GetOrCreate(pkgdest.pkgdest).ours_mode = 1;
    }ind_end;
    // the regenerate stage writes the front page in every projection
    ind_mergefile_GetOrCreate(GetFrontPagePath()).ours_mode = 1;
    tempstr tree(SysEval(tempstr() << "git ls-tree -r --name-only " << strptr_ToBash(base), FailokQ(false), 1024*1024*64));
    ind_beg(algo::Line_curs,path,tree) if (ch_N(path) > 0 && !StartsWithQ(path,"data/")) {
        ind_mergefile_GetOrCreate(path).base_mode = 1;
    }ind_end;
    ind_beg(_db_mergefile_curs,mergefile,_db) if ((mergefile.ours_mode != 0) != (mergefile.base_mode != 0)) {
        if (report) {
            prerr("apm.syncdrift"
                  <<Keyval("pkgupstream",pkgupstream)
                  <<Keyval("file",mergefile.mergefile)
                  <<Keyval("only_in",mergefile.ours_mode ? "projection" : "origin")
                  <<Keyval("comment","the origin at baseref is not the projection of localref"));
        }
        ret++;
    }ind_end;
    mergefile_RemoveAll();
    return ret;
}

// -----------------------------------------------------------------------------

// Report every file on which a selected package's recorded sync pair (localref and
// baseref) disagrees; return the count.  A row with either half empty is skipped.
int apm::CheckSyncPair() {
    int ret = 0;
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        ind_beg(package_c_pkgupstream_curs,pkgupstream,package) if (pkgupstream.localref != "" && pkgupstream.baseref != "") {
            ret += CountSyncDrift(package,pkgupstream.pkgupstream,pkgupstream.origin,pkgupstream.baseref,pkgupstream.localref,true);
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when a package excludes every row of table SSIMFILE with `<package>/<ssimfile>:%`,
// which keeps the rows in this tree alone.
static bool ExcludedWholeQ(apm::FSsimfile &ssimfile) {
    bool ret = false;
    ind_beg(apm::_db_package_curs, package, apm::_db) {
        apm::FPkgkey *pkgkey = apm::ind_pkgkey_Find(dev::Pkgkey_Concat_package_key(package.package, tempstr() << ssimfile.ssimfile << ":%"));
        ret = ret || (pkgkey && pkgkey->exclude);
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when every tree's build writes the rows of SSIMFILE: amc derives each gendb
// table, and apm -build stamps dev.gitinfo with the source commit.
static bool DerivedTableQ(apm::FSsimfile &ssimfile) {
    return apm::ns_Get(ssimfile) == dmmeta_Ns_ns_gendb || ssimfile.ssimfile == dmmeta_Ssimfile_ssimfile_dev_gitinfo;
}

// -----------------------------------------------------------------------------

// Report every table that has rows, none of which a package holds; return the count.
// An empty table, a derived one (DerivedTableQ) and one a package excludes whole are not
// reported, because a key names one table and a later-added table would reach no distribution.
int apm::CheckUnclaimed() {
    int ret = 0;
    ind_beg(_db_ssimfile_curs, ssimfile, _db) if (c_ssimfile_rec_N(ssimfile) > 0 && !DerivedTableQ(ssimfile) && !ExcludedWholeQ(ssimfile)) {
        bool held = false;
        ind_beg(ssimfile_c_ssimfile_rec_curs, rec, ssimfile) {
            if (zd_rec_pkgrec_N(rec) > 0) {
                held = true;
                break;
            }
        }ind_end;
        if (!held) {
            prlog("apm.unclaimed"
                  <<Keyval("ssimfile",ssimfile.ssimfile)
                  <<Keyval("nrow",c_ssimfile_rec_N(ssimfile))
                  <<Keyval("comment","no package holds a row of this table; add a key for it"));
            ret++;
        }
    }ind_end;
    return ret;
}
