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
// Source: cpp/apm/main.cpp
//

#include "include/algo.h"
#include "include/lib_git.h"
#include "include/apm.h"

// Mark each package this tree installs (FPackage.installed): one that a dev.pkgupstream row
// with install:Y takes from its origin, and each package it needs (a pkgdep that is not
// soft), since the origin ships those too.  The tree generates and checks none of their files.
static void MarkInstalled() {
    ind_beg(apm::_db_package_curs,package,apm::_db) {
        ind_beg(apm::package_c_pkgupstream_curs,pkgupstream,package) {
            package.installed = package.installed || pkgupstream.install;
        }ind_end;
    }ind_end;
    // a pass marks the parents of the packages marked so far; a chain of N packages takes N passes
    bool more = true;
    while (more) {
        more = false;
        ind_beg(apm::_db_package_curs,package,apm::_db) if (package.installed) {
            ind_beg(apm::package_c_pkgdep_curs,pkgdep,package) if (!pkgdep.soft && !pkgdep.p_parent->installed) {
                pkgdep.p_parent->installed = true;
                more = true;
            }ind_end;
        }ind_end;
    }
}

// Initialize zd_sel_package from the command line regex, and with -installed also each
// package this tree installs (MarkInstalled); -t, which -push turns on, also selects
// parents.  Soft dependencies are not followed: they order file ownership but are not
// installed.
void apm::Main_SelectPackage() {
    MarkInstalled();
    ind_beg(_db_package_curs,package,_db) {
        if (Regx_Match(_db.cmdline.package,package.package) || (_db.cmdline.installed && package.installed)) {
            zd_sel_package_Insert(package);
        }
    }ind_end;
    // transitively extend selection
    int n_select=zd_sel_package_N();
    // local pkgdep rows are irrelevant to an update, since the remote side decides the
    // dependencies, and an install has none because the package record is new
    if (_db.cmdline.t) {
        ind_beg(_db_zd_sel_package_curs,package,_db) {
            ind_beg(package_c_pkgdep_curs,pkgdep,package) if (!pkgdep.soft) {
                // newly selected package will be visited by enclosing iteration
                zd_sel_package_Insert(*pkgdep.p_parent);
            }ind_end;
        }ind_end;
    }
    if (zd_sel_package_N()>n_select) {
        algo::ListSep ls;
        tempstr out;
        ind_beg(_db_zd_sel_package_curs,package,_db) {
            out<<ls<<package.package;
        }ind_end;
        verblog("apm: selected packages: "<<out);
    }
}

// -----------------------------------------------------------------------------

// Check out the pristine package (BASEREF) into SANDBOX_NAME; an empty BASEREF copies the
// current directory, local changes included.  Return the wait status, zero on success.
// A failed checkout is reported naming the sandbox and ref, and the caller acts on it.
int apm::CreatePackageSandbox(algo::strptr sandbox_name, algo::strptr baseref) {
    int rc=0;
    command::sandbox_proc sandbox;
    sandbox.cmd.create=true;
    sandbox.cmd.q=true;
    sandbox.cmd.name.expr=sandbox_name;
    if (baseref == "") {
        sandbox.cmd.reset=true;
    } else {
        // the sandbox shares the repo's object store, so baseref resolves without a fetch
        cmd_Alloc(sandbox.cmd) << "git";
        cmd_Alloc(sandbox.cmd) << "reset";
        cmd_Alloc(sandbox.cmd) << "-q";
        cmd_Alloc(sandbox.cmd) << "--hard";
        cmd_Alloc(sandbox.cmd) << baseref;
    }
    rc= sandbox_Exec(sandbox);
    if (rc!=0) {
        prerr("apm.sandbox_create"
              <<Keyval("sandbox",sandbox_name)
              <<Keyval("baseref",baseref)
              <<Keyval("status",algo::DescribeWaitStatus(rc))
              <<Keyval("comment","package sandbox could not be checked out"));
    }
    return rc;
}

// -----------------------------------------------------------------------------

// Return the commit REV names, or empty when it names nothing here.  Rev-parse is quiet,
// so an unknown name gives an empty answer and no stderr message.
tempstr apm::RevParseMaybe(algo::strptr rev) {
    tempstr cmd(tempstr()<<"git rev-parse -q --verify "<<strptr_ToBash(tempstr()<<rev<<"^{commit}"));
    tempstr out(SysEval(cmd,FailokQ(true)));
    return tempstr(Trimmed(out));
}

// -----------------------------------------------------------------------------

// Return the destination of PACKAGE this run acts on, or NULL for a package in this tree.
// -dest names the dev.pkgupstream row; without it the only row is used, and several rows
// refuse, since picking one would act on an origin nobody named.
apm::FPkgupstream *apm::GetPkgupstream(apm::FPackage &package) {
    apm::FPkgupstream *ret = NULL;
    int nmatch = 0;
    ind_beg(apm::package_c_pkgupstream_curs, pkgupstream, package) {
        if (_db.cmdline.dest == "" || dest_Get(pkgupstream) == _db.cmdline.dest) {
            ret = &pkgupstream;
            nmatch++;
        }
    }ind_end;
    vrfy(nmatch <= 1, tempstr() << "apm.ambiguous_dest"
         << Keyval("package", package.package)
         << Keyval("ndest", nmatch)
         << Keyval("comment", "the package has several destinations; name one with -dest"));
    return ret;
}

// Return the namespace under refs/apm/ that receives PACKAGE's origin: <package>/<dest>
// with a destination, so two origins never overwrite each other's refs, else the package.
tempstr apm::GetRefns(apm::FPackage &package) {
    apm::FPkgupstream *pkgupstream = GetPkgupstream(package);
    return tempstr() << (pkgupstream ? algo::strptr(pkgupstream->pkgupstream) : algo::strptr(package.package));
}

// -----------------------------------------------------------------------------

// Return the start of a git command line that talks to an origin.  When APM_TOKEN holds
// a destination's token, git gets a credential helper that answers with it, so the token
// never appears on a command line, URL, config or log.
tempstr apm::GitCmd() {
    const char *token = getenv("APM_TOKEN");
    tempstr ret("git");
    if (token && *token) {
        ret << " -c credential.helper= -c "
            << algo::strptr_ToBash("credential.helper=!f() { test \"$1\" = get && echo username=apm && echo \"password=$APM_TOKEN\"; }; f");
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Bring ORIGIN into this repo under refs/apm/REFNAME and return the commit REF resolves
// to, or empty when the origin is unreachable or REF names nothing in it.  A baseref is a
// commit id, and `git fetch <origin> <commit>` fails because servers match refspecs by
// advertised name.  So fetch the origin's heads into REFNAME and resolve REF locally; a
// commit id, branch name and HEAD then resolve alike.  Consult the namespace before the
// repo, since a local branch of the same spelling is another commit.
tempstr apm::FetchPackageOrigin(algo::strptr refname, algo::strptr origin, algo::strptr ref) {
    tempstr gitref;
    if (origin == ".") {
        if (ref == "HEAD") {
            gitref=ref;
        } else {
            gitref=Trimmed(SysEval(tempstr()<<"git rev-parse "<<ref,FailokQ(true)));
        }
    } else {
        tempstr refns(tempstr()<<"refs/apm/"<<refname);
        tempstr fetch(tempstr()<<GitCmd()<<" fetch -q --prune "<<strptr_ToBash(origin));
        fetch << " " << strptr_ToBash(tempstr()<<"+refs/heads/*:"<<refns<<"/*");
        fetch << " " << strptr_ToBash(tempstr()<<"+HEAD:"<<refns<<"/HEAD");
        int rc=SysCmd(fetch);
        if (rc==0) {
            gitref=RevParseMaybe(tempstr()<<refns<<"/"<<ref);
            if (gitref=="") {
                gitref=RevParseMaybe(ref);
            }
        }
    }
    verblog("apm.fetch_package_origin"
            <<Keyval("origin",origin)
            <<Keyval("ref",ref)
            <<Keyval("result",gitref));
    return gitref;
}

// Execute the commands accumulated in _DB.SCRIPT, or print them under -dry_run; the
// script is reset after the run.
void apm::Main_Transaction() {
    int rc=0;
    if (_db.cmdline.dry_run) {
        // A dry run prints the plan and writes no script, but the plan comes from a three-way
        // merge, so it fetches the package and leaves record files under temp/.
        prlog(_db.script);
    } else {
        // bash runs the file, so an unwritten script would run a previous transaction's leftover
        // while reporting success; skip the run instead
        bool saved = algo::SaveFile(_db.script,_db.scriptfile,"apm.script_write","transaction script could not be written; the transaction was not run",0755);
        if (!saved) {
            algo_lib::_db.exit_code++;
        } else {
            command::bash_proc bash;
            bash.cmd.c=_db.scriptfile;
            rc=bash_Exec(bash);
        }
    }
    _db.script="";
    if (rc!=0) {
        // bash_Exec returns a raw wait status; ExportWaitStatus decodes it to the script's code or
        // 128 plus the signal.  Comptest apm.TransactionExit pins the table.
        algo_lib::ExportWaitStatus(rc);
    }
}

// Return the apm binary that evaluates a package in directory DIR: the tree's own apm
// (compiled against its schema, which our binary may fail to read) when DIR has one, else
// ours, for a directory with package files but no tooling and for a run under -l.  BINPATH
// names the binaries' subdirectory.
tempstr apm::GetApmPath(algo::strptr dir) {
    tempstr ours(GetOurApmPath());
    tempstr theirs(DirFileJoin(algo::GetCurDir(),DirFileJoin(dir,DirFileJoin(_db.cmdline.binpath,"apm"))));
    return (_db.cmdline.l || !FileQ(theirs)) ? ours : theirs;
}

// Return the absolute path of this tree's apm, in the subdirectory BINPATH names.
tempstr apm::GetOurApmPath() {
    return DirFileJoin(algo::GetCurDir(),DirFileJoin(_db.cmdline.binpath,"apm"));
}

// -----------------------------------------------------------------------------

// Return the mode bits of FILENAME, zero when it does not exist.  A symlink reports its
// own mode, because git tracks the link even when its target is unbuilt.
int apm::GetFileMode(algo::strptr filename) {
    struct stat struct_stat;
    algo::ZeroBytes(struct_stat);
    int rc=lstat(Zeroterm(tempstr()<<filename),&struct_stat);
    (void)rc;
    return struct_stat.st_mode;
}

// Insert the package's parents, then the package, into zd_topo_package
static bool VisitPackage(apm::FPackage &package) {
    bool ret=true;
    if (package.visited) {
        ret=false;
        prerr("apm.error"
              <<Keyval("package",package.package)
              <<Keyval("comment","circular dependency in package definition"));
    }
    if (ret) {
        package.visited=true;
        ind_beg(apm::package_c_pkgdep_curs,pkgdep,package) {
            ret = ret && VisitPackage(*pkgdep.p_parent);
            if (!ret) {
                prerr("    included from "<<package.package);
                break;
            }
        }ind_end;
        zd_topo_package_Insert(package);
        package.visited=false;
    }
    return ret;
}

// Retrun regx of selected packages
tempstr apm::SelPackageRegx() {
    tempstr regx_package("(");
    algo::ListSep ls("|");
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        regx_package<<ls<<package.package;
    }ind_end;
    regx_package<<")";
    return regx_package;
}

// Topologicaly sort packages by dependency into zd_topo_package list
void apm::SortPackages() {
    ind_beg(_db_package_curs,package,_db) {
        vrfy(VisitPackage(package),"package dependency check failed");
    }ind_end;
}

// Open selected package definitions for editing
void apm::Main_Edit() {
    vrfy(zd_sel_package_N()>0, "no packages selected");

    command::acr_proc acr;
    acr.cmd.query <<"dev.package:"<<SelPackageRegx();
    acr.cmd.t=true;
    acr.cmd.e=true;
    _db.script << acr_ToCmdline(acr);
}

// Definte fake packages based on 'ns' regx
void apm::DefPackages() {
    if (_db.cmdline.ns.expr != "") {
        ind_beg(apm::_db_ns_curs,ns,_db) {
            if (Regx_Match(_db.cmdline.ns,ns.ns)) {
                dev::Package package;
                package.package=ns.ns;
                package.comment.value=tempstr()<<"package for namespace "<<ns.ns;
                if (package_InsertMaybe(package)) {
                    dev::Pkgdep pkgdep;
                    pkgdep.pkgdep=dev::Pkgdep_Concat_package_parent(ns.ns,"openacr");
                    pkgdep.soft=true;
                    pkgdep_InsertMaybe(pkgdep);

                    // a namespace record names only itself, and its files and ctypes are reached by following
                    // references, so every hand-written pkgkey sets down
                    dev::Pkgkey pkgkey;
                    pkgkey.down=true;
                    pkgkey.pkgkey=tempstr()<<package.package<<"/dev.package:"<<package.package;
                    pkgkey_InsertMaybe(pkgkey);
                    pkgkey.pkgkey=tempstr()<<package.package<<"/dmmeta.ns:"<<package.package;
                    pkgkey_InsertMaybe(pkgkey);
                }
            }
        }ind_end;
        Regx_ReadSql(_db.cmdline.package,_db.cmdline.ns.expr,true);
    }
}

// Give every package the key naming its own dev.package row, so the package carries its
// definition and a receiving repository can produce it again.  The key is derived, and
// the row survives the dev.package:% exclusion because the key names it outright.
void apm::DefOwnKey() {
    ind_beg(_db_package_curs, package, _db) {
        dev::Pkgkey pkgkey;
        pkgkey.pkgkey = dev::Pkgkey_Concat_package_key(package.package, tempstr() << dmmeta_Ssimfile_ssimfile_dev_package << ":" << package.package);
        pkgkey.comment.value = "the package's own definition";
        (void)pkgkey_InsertMaybe(pkgkey);
    }ind_end;
}

void apm::Main() {
    // load additional file (with package definitions presumably)
    if (_db.cmdline.pkgdata != "") {
        pkgdep_RemoveAll();
        pkgkey_RemoveAll();
        pkgfile_RemoveAll();
        package_RemoveAll();
        bool ok = apm::LoadTuplesFile(_db.cmdline.pkgdata,true);
        vrfy(ok, tempstr()<<"apm.load_error"
             <<Keyval("pkgdata",_db.cmdline.pkgdata)
             <<Keyval("comment",algo_lib::DetachBadTags()));
    }
    // if a namespace was specified, force use of local package definition
    if (_db.cmdline.ns.expr != "") {
        _db.cmdline.l=true;
    }
    // convert -ns to a package definition
    DefPackages();
    // every package carries its own definition
    DefOwnKey();
    // topologically sort packages
    SortPackages();
    // a push makes the origin one projection: the package and those it builds on, records
    // and files alike
    if (_db.cmdline.push) {
        _db.cmdline.t=true;
    }
    Main_SelectPackage();
    ind_beg(_db_ssimreq_curs,ssimreq,_db) {
        Regx_ReadAcr(ssimreq.regx_value,value_Get(ssimreq),true);
    }ind_end;
    _db.scriptfile << "temp/apm.script.sh";
    _db.ours_recfile << "temp/apm.ours.ssim";
    _db.base_recfile << "temp/apm.base.ssim";
    _db.theirs_recfile << "temp/apm.theirs.ssim";
    _db.merged_recfile << "temp/apm.merged.ssim";
    _db.pkgdata_recfile << "temp/apm.pkgdata.ssim";// output
    _db.base_sandbox="apm-base";
    _db.theirs_sandbox="apm-theirs";
    if (_db.cmdline.l) {
        SavePackageDefs(_db.pkgdata_recfile);
    }
    ind_beg(_db_ssimreq_curs,ssimreq,_db) {
        ssimreq.exclude=StartsWithQ(ssimreq.ssimreq,"dev.gitfile:data/");
    }ind_end;
    // -check takes unevaluated packages out of the selection, so an action after it would
    // see fewer packages than the command names
    vrfy(_db.cmdline.install + _db.cmdline.check + _db.cmdline.update + _db.cmdline.push + _db.cmdline.diff
         + _db.cmdline.showrec + _db.cmdline.showfile + _db.cmdline.notice + _db.cmdline.generate + _db.cmdline.e + _db.cmdline.reset
         + _db.cmdline.build + _db.cmdline.publish <= 1,
         "more than one action selected");
    if (_db.cmdline.annotate != "" || _db.cmdline.check || _db.cmdline.diff || _db.cmdline.showrec || _db.cmdline.push
        || _db.cmdline.showfile || _db.cmdline.notice || _db.cmdline.generate || _db.cmdline.update || _db.cmdline.install) {
        LoadRecs();
    }
    bool needlock=_db.cmdline.update || _db.cmdline.install;
    algo_lib::FLockfile lockfile;
    if (needlock) {
        LockFileInit(lockfile, "temp/apm.lock");
    }
    // An update deletes every base record and re-inserts the merged ones, so stop the script at the
    // first failing command (set -e), or apm reports an updated package whose rows are gone.
    _db.script << "set -e" << eol;
    // the count of files the line merge left with conflict markers (MergeBoth)
    _db.script << "apm_nconflict=0" << eol;
    _db.script << "apm_conflict_files=()" << eol;
    if (algo_lib::_db.cmdline.verbose) {
        _db.script << "set -x" << eol;
    }
    // A -dest naming no row would make the package look local and merge against this tree, so every
    // named package needs the destination unless -reset or -install creates it.
    if (_db.cmdline.dest != "" && !_db.cmdline.reset && !_db.cmdline.install) {
        ind_beg(_db_zd_sel_package_curs,package,_db) if (Regx_Match(_db.cmdline.package,package.package)) {
            vrfy(GetPkgupstream(package), tempstr() << "apm.nodest"
                 << Keyval("package",package.package)
                 << Keyval("dest",_db.cmdline.dest)
                 << Keyval("comment","the package has no such destination; -reset creates one"));
        }ind_end;
    }
    int actions=0;
    if (_db.cmdline.install) {
        // after install no other operation works on the package without re-initializing the tool
        Main_Install();
        actions++;
    }
    if (_db.cmdline.annotate != "") {
        Main_Annotate();
        actions++;
    }
    if (_db.cmdline.list) {
        Main_List();
        actions++;
    }
    if (_db.cmdline.check) {
        Main_Check();
        actions++;
    }
    if (_db.cmdline.update) {
        Main_Update();
        actions++;
    } else if (_db.cmdline.push) {
        Main_Push();
        actions++;
    } else if (_db.cmdline.diff) {
        Main_Diff();
        actions++;
    } else if (_db.cmdline.showrec) {
        Main_Showrec();
        actions++;
    } else if (_db.cmdline.showfile) {
        Main_Showfile();
        actions++;
    } else if (_db.cmdline.notice) {
        Main_Notice();
        actions++;
    } else if (_db.cmdline.generate) {
        Main_Generate();
        actions++;
    } else if (_db.cmdline.e) {
        Main_Edit();
        actions++;
    } else if (_db.cmdline.reset) {
        Main_Reset();
        actions++;
    } else if (_db.cmdline.build) {
        Main_Build();
        actions++;
    } else if (_db.cmdline.publish) {
        Main_Publish();
        actions++;
    }
    if (actions==0 && _db.cmdline.package.expr != "" && zd_sel_package_N()==0) {
        prlog("apm.nomatch"<<Keyval("comment","No packages matched selection. See list of installed packages below"));
        Main_List();
        algo_lib::_db.exit_code=1;
    }
    if (algo_lib::_db.exit_code==0) {
        Main_Transaction();
    }
}
