// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2013 AlgoEngineering LLC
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
// Target: abt (exe) -- Algo Build Tool - build & link C++ targets
// Exceptions: NO
// Source: cpp/abt/main.cpp -- Algo Build Tool - Main file
//
// Select the targets, mark each with its passes, rebuild abt itself when it is older
// than its sources, and run the compile, archive, link and install of each build
// directory.  A target whose namespace has nstype:custom gets no command, since
// another toolchain builds it.
//
// TODO Create entries for object files and add them as input dependencies to link step.
// Currently, the out-of-date flag propagation is unconvincing

#ifndef WIN32
#include <sys/wait.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif
#include "include/abt.h"

// -----------------------------------------------------------------------------

bool abt::HeaderExtQ(strptr ext) {
    return ext == ".h" || ext == ".hpp";
}

// -----------------------------------------------------------------------------

// Access cached 'stat' results for FNAME
abt::FFilestat &abt::GetFilestat(strptr fname) {
    abt::FFilestat *filestat=abt::ind_filestat_Find(fname);
    if (!filestat) {
        filestat =&abt::filestat_Alloc();
        vrfy(filestat, "abt.filestat_out_of_mem");
        filestat->filename=fname;
        (void)filestat_XrefMaybe(*filestat);
        struct stat S;
        if (0==stat(Zeroterm(filestat->filename),&S)) {
            filestat->modtime = ToUnTime(algo::UnixTime(S.st_mtime));
            filestat->size = S.st_size;
            filestat->isdir = S_ISDIR(S.st_mode);
            filestat->exists = true;
        }
    }
    return *filestat;
}

// -----------------------------------------------------------------------------

// Return the dev.Syscmd heap key of CMD, nprereq then syscmd, which abt.FSyscmd
// inherits from dev.Syscmd.  abt orders its heap by abt.FSyscmd.schedkey and never calls it.
i64 abt::execkey_Get(abt::FSyscmd &cmd) {
    return (i64(cmd.nprereq) << 32) | (i64(cmd.syscmd) & 0xffffffff);
}

// -----------------------------------------------------------------------------

// True when TARGSRC is a file that the compiler takes: a C or C++ source or a
// Windows resource script.  A header reaches the compiler through an #include, and
// a source in another language is built by its own toolchain.
bool abt::SourceQ(abt::FTargsrc &targsrc) {
    algo::strptr ext = ext_Get(targsrc);
    return ext == "cpp" || ext == "c" || ext == "cc" || ext == "rc";
}

// -----------------------------------------------------------------------------

static void Main_ComputeAlldep(abt::FTarget &target, abt::FTarget &parent) {
    if (c_alldep_ScanInsertMaybe(target,parent)) {
        ind_beg(abt::target_c_targdep_curs, targdep, parent) {
            Main_ComputeAlldep(target,*targdep.p_parent);
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Return true when the abt that runs is older than a source or header that this
// tree builds abt from: a source of target SELF or of a target it depends on.
// Say a commit teaches abt a new rule for the rows of the same commit, and a
// checkout runs an abt built before it: that abt builds the tree with the old
// rule and emits broken commands.  A git checkout gives each file it writes the
// moment of the checkout, so the newest modification time finds every such
// commit.  Reads the timestamps of ComputeTimestamps and the c_alldep of SELF.
static bool SelfStaleQ(abt::FTarget &self) {
    algo::UnTime newest;
    ind_beg(abt::target_c_alldep_curs, dep, self) {
        ind_beg(abt::target_c_srcfile_curs, src, dep) {
            i64_UpdateMax(newest.value, src.cum_modtime.value);
        }ind_end;
    }ind_end;
    return UnTime_Lt(abt::GetFilestat(algo::GetExePath()).modtime, newest);
}

// -----------------------------------------------------------------------------

// Build and install abt and gcache from this tree with the abt that runs, then
// run this tree's bin/abt in place of this process, with the same arguments.
// Both processes inherit ABT_SELFBUILD and skip the stale check, so a source
// stamped in the future rebuilds abt once and never loops.  When either step
// fails, refuse the build and count it in n_err, since the old abt would build
// the tree with its old rules.  ai -clean builds abt from bin/bootstrap instead.
// The rebuild prints its notice under -v only: a command's output, a tutorial's
// among them, stays the same whether this abt was current or rebuilt itself.
static void Main_RebuildSelf() {
    tempstr exe(algo::GetExePath());
    verblog("abt.stale"
            <<Keyval("exe",exe)
            <<Keyval("comment","a source of abt is newer than the abt that runs, so abt builds itself from this tree first"));
    setenv(algo_lib::dev_envvar_ABT_SELFBUILD,"Y",1);
    command::abt_proc abt;
    abt.path = exe;
    abt.cmd.target.expr = "abt|gcache";
    abt.cmd.in = abt::_db.cmdline.in;
    abt.cmd.build = true;
    abt.cmd.install = true;
    abt.cmd.report = false;
    tempstr reason("the build of abt|gcache failed");
    if (abt_Exec(abt) == 0) {
        execv("bin/abt", algo_lib::_db.argv);
        reason = tempstr() << "exec of bin/abt failed: " << strerror(errno);
    }
    prerr("abt.stale_fail"
          <<Keyval("exe",exe)
          <<Keyval("reason",reason)
          <<Keyval("comment","an abt older than its own sources builds this tree with old rules, so abt refuses")
          <<Keyval("hint","ai -clean"));
    abt::_db.report.n_err++;
    algo_lib::_db.exit_code = 1;
}

// -----------------------------------------------------------------------------

static void Main_SelectTarget() {
    // Consider every target that matches the command line regex, and every target it
    // depends on.
    ind_beg(abt::_db_target_curs, target,abt::_db) {
        if (Regx_Match(abt::_db.cmdline.target, target.target)) {
            target.origsel=true;
            abt::zs_sel_target_Insert(target);
        }
    }ind_end;

    // recursively select target dependencies; the list zs_sel_target grows as this scanning proceeds.
    for(abt::FTarget *target = abt::zs_sel_target_First(); target; target=target->zs_sel_target_next) {
        ind_beg(abt::target_c_targdep_curs, dep,*target) {
            abt::zs_sel_target_Insert(*dep.p_parent);// modifies NEXT pointer possibly!
        }ind_end;
    }

    // Check if no match occured
    if (ch_N(abt::_db.cmdline.target.expr) && abt::zs_sel_target_N() == 0) {
        prerr("abt.nomatch"
              <<Keyval("target", abt::_db.cmdline.target)
              <<Keyval("comment","No target matches specified pattern"));
        algo_lib::_db.exit_code=1;
    }
}

// -----------------------------------------------------------------------------

// Return the first system library that TARGET needs, directly or through a dependency,
// and that the platform of BUILDDIR lacks; NULL when none.  Optional needs never count.
static abt::FTargsyslib *FindMissingSyslib(abt::FBuilddir &builddir, abt::FTarget &target) {
    abt::FTargsyslib *ret = NULL;
    ind_beg(abt::target_c_alldep_curs, dep, target) if (ret == NULL) {
        ind_beg(abt::target_c_targsyslib_curs, targsyslib, dep) if (ret == NULL && !targsyslib.optional && !abt::FindSyslibuname(builddir, targsyslib)) {
            ret = &targsyslib;
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Ask pkg-config once per package for the options and link directories of each system
// library; a row whose package is unknown, or any row without pkg-config, is marked missing.
static void Main_RunPkgconfig() {
    abt::FBuilddir *builddir = abt::_db.c_builddir;
    ind_beg(abt::_db_syslibuname_curs, syslibuname, abt::_db) {
        if (builddir && ch_N(syslibuname.pkgconfig) && uname_Get(syslibuname) == uname_Get(*builddir)) {
            int status = 0;
            tempstr pkgconfig;
            if (ch_N(syslibuname.pkgconfigdir)) {
                pkgconfig << "PKG_CONFIG_LIBDIR=" << strptr_ToBash(syslibuname.pkgconfigdir) << " ";
            }
            pkgconfig << "pkg-config";
            tempstr cmd;
            cmd << pkgconfig << " --cflags " << strptr_ToBash(syslibuname.pkgconfig) << " 2>/dev/null";
            tempstr out = algo::SysEval(cmd, algo::FailokQ(true), 4096, false, &status);
            tempstr libdir_cmd;
            libdir_cmd << pkgconfig << " --libs-only-L " << strptr_ToBash(syslibuname.pkgconfig) << " 2>/dev/null";
            tempstr libdir = algo::SysEval(libdir_cmd, algo::FailokQ(true), 4096);
            syslibuname.missing = status != 0;
            // bash exits 127 when it finds no pkg-config to run
            syslibuname.nopkgconfig = WIFEXITED(status) && WEXITSTATUS(status) == 127;
            syslibuname.cflags = Trimmed(out);
            syslibuname.libdir = Trimmed(libdir);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Drop every target whose system libraries (dev.targsyslib) the platform lacks, and every
// target that depends on one.  Report each dropped target named on the command line.
static void Main_DropUnavailable() {
    abt::FBuilddir *builddir = abt::_db.c_builddir;
    bool dropped = false;
    abt::FTarget *next = NULL;
    for (abt::FTarget *target = builddir ? abt::zs_sel_target_First() : NULL; target; target = next) {
        next = target->zs_sel_target_next;
        abt::FTargsyslib *missing = FindMissingSyslib(*builddir, *target);
        if (missing && target->origsel) {
            // A row that exists names a library that the platform provides and this host lacks.
            abt::FSyslibuname *row = abt::ind_syslibuname_Find(dev::Syslibuname_Concat_syslib_uname(syslib_Get(*missing), uname_Get(*builddir)));
            tempstr comment;
            if (row) {
                tempstr install;
                if (ch_N(row->install)) {
                    install << "run " << row->install;
                } else {
                    install << "install the library's development files";
                }
                tempstr where;
                if (ch_N(row->pkgconfigdir)) {
                    where << " in " << row->pkgconfigdir;
                }
                if (row->nopkgconfig) {
                    comment << "pkg-config is not on PATH, and it locates " << row->pkgconfig << "; install pkg-config";
                } else {
                    comment << "pkg-config knows no " << row->pkgconfig << where << "; " << install;
                }
            } else {
                comment << "the platform provides no such library; see dev.syslibuname";
            }
            tempstr line;
            line << "abt.unavailable"
                 <<Keyval("target", target->target)
                 <<Keyval("uname", uname_Get(*builddir))
                 <<Keyval("syslib", syslib_Get(*missing))
                 <<Keyval("comment", comment);
            // Under -printcmd stdout is a script, so print the line to stderr; -list keeps it
            // on stdout, where atf_comp reads it.
            if (abt::_db.cmdline.printcmd) {
                prerr(line);
            } else {
                prlog(line);
            }
            dropped = true;
        }
        if (missing) {
            abt::zs_sel_target_Remove(*target);
        }
    }
    if (dropped && abt::zs_sel_target_N() == 0) {
        algo_lib::_db.exit_code = 1;
    }
}

// -----------------------------------------------------------------------------

// Mark each selected target with sel_plain, sel_so or both, so a library that an executable
// and a shared object share builds in two passes.  Call after Main_ComputeAlldep.  ld
// refuses a position-dependent object inside a shared object, and -fPIC costs an
// executable 2-3% on a shared-memory fanout benchmark, so each pass compiles its own way.
static void Main_MarkPass() {
    ind_beg(abt::_db_zs_sel_target_curs, target, abt::_db) if (target.origsel) {
        bool so = target.p_ns->nstype == dmmeta_Nstype_so;
        ind_beg(abt::target_c_alldep_curs, dep, target) {
            dep.sel_so = dep.sel_so || so;
            dep.sel_plain = dep.sel_plain || !so;
        }ind_end;
    }ind_end;
}

// Return true when the pass BUILDDIR is running builds TARGET (Main_MarkPass).
bool abt::InPassQ(abt::FBuilddir &builddir, abt::FTarget &target) {
    return builddir.so ? target.sel_so : target.sel_plain;
}

// Return true when a selected target needs the so pass.
static bool SoPassQ() {
    bool ret = false;
    ind_beg(abt::_db_zs_sel_target_curs, target, abt::_db) {
        ret = ret || target.sel_so;
    }ind_end;
    return ret;
}

// Return the directory where the pass BUILDDIR is running writes its objects,
// archives and links: the build directory, or its so/ for the so pass.
tempstr abt::GetPassDir(abt::FBuilddir &builddir) {
    tempstr ret(builddir.path);
    if (builddir.so) {
        ret << "/so";
    }
    return ret;
}

// Start the pass SO of BUILDDIR: the so pass when SO, the plain pass otherwise.
// The output directory that the commands substitute follows the pass.
static void SetPass(abt::FBuilddir &builddir, bool so) {
    builddir.so = so;
    Set(builddir.R,"$out_dir",abt::GetPassDir(builddir));
    Set(builddir.R,"$buildpath",abt::GetPassDir(builddir));
}

// -----------------------------------------------------------------------------

// Compute the object key of SOURCE by replacing path separators with '.', so
// cpp/abt/main.cpp becomes cpp.abt.main.cpp.
tempstr abt::GetObjkey(strptr source) {
    tempstr ret(source);
    Translate(ret, "/", ".");
    return ret;
}

// -----------------------------------------------------------------------------

// Compute the object pathname from the path of BUILDDIR, the objkey of SRCFILE and
// the extension.
tempstr abt::GetObjpath(abt::FBuilddir &builddir, abt::FSrcfile &srcfile) {
    tempstr ret;
    // Replace extension
    strptr tgt_ext;
    strptr ext = GetFileExt(srcfile.srcfile);
    if (ext == ".cpp" || ext == ".c" || ext == ".cc") {
        tgt_ext = builddir.p_compiler->objext;
    } else if (ext == ".rc" && builddir.p_compiler->rc != "") {
        tgt_ext = ".res";
    }
    if (ch_N(tgt_ext)) {
        ret << abt::GetPassDir(builddir) << algo::MaybeDirSep;
        if (!abt::HeaderExtQ(ext)) {
            ret << StripExt(srcfile.objkey);
        } else {
            ret << srcfile.objkey;
        }
        ret << tgt_ext;
    }
    return ret;
}

// -----------------------------------------------------------------------------

void abt::DeleteFileV(strptr path) {
    verblog("rm -f "<<path);
    DeleteFile(path);
}

// -----------------------------------------------------------------------------

// Delete the output, the separate debug file and the object files of the selected targets
// from the pass BUILDDIR is running
static void Main_Clean(abt::FBuilddir &builddir) {
    ind_beg(abt::_db_zs_sel_target_curs, target,abt::_db) if (abt::InPassQ(builddir, target)) {
        abt::DeleteFileV(GetOutfile(builddir,target));
        abt::DeleteFileV(algo_lib::GetDebugfile(abt::GetOutfile(builddir,target)));
        ind_beg(abt::target_c_srcfile_curs, src,target) if (Regx_Match(abt::_db.cmdline.srcfile,src.srcfile)) {
            tempstr objpath = GetObjpath(builddir,src);
            if (ch_N(objpath)) {
                abt::DeleteFileV(objpath);
                if (cfg_Get(builddir) == dev_Cfg_cfg_coverage) {
                    // clean coverage files
                    tempstr gcdafile(ReplaceExt(objpath, ".gcda"));
                    tempstr gcnofile(ReplaceExt(objpath, ".gcno"));
                    abt::DeleteFileV(gcdafile);
                    abt::DeleteFileV(gcnofile);
                }
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Mark the selected targets and sources that -list prints, for the pass BUILDDIR is
// running.  Under -ood a row is marked when it is out of date in that pass, so one
// call per pass marks each row that any pass builds.
static void MarkList(abt::FBuilddir &builddir) {
    ind_beg(abt::_db_zs_sel_target_curs, target,abt::_db) if (abt::InPassQ(builddir, target)) {
        if (!abt::_db.cmdline.ood || target.ood) {
            target.wantprint=true;
        }
        ind_beg(abt::target_c_srcfile_curs, src,target) if (Regx_Match(abt::_db.cmdline.srcfile, src.srcfile)) {
            if (!abt::_db.cmdline.ood || src.ood) {
                src.wantprint=true;
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Print the targets and sources MarkList marked, each once.
static void PrintList() {
    ind_beg(abt::_db_zs_sel_target_curs, target,abt::_db) {
        if (target.wantprint) {
            dev::Target out;
            target_CopyOut(target,out);
            prlog(out);
        }
        ind_beg(abt::target_c_srcfile_curs, src,target) if (src.wantprint) {
            dev::Srcfile out;
            srcfile_CopyOut(src,out);
            prlog(out);
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

static void ListIncl(abt::FSrcfile &srcfile) {
    if (!srcfile.printed) {
        srcfile.printed=true;
        ind_beg(abt::srcfile_zd_include_curs,include,srcfile) if (algo_lib::Regx_Match(abt::_db.cmdline.srcfile,srcfile.srcfile)) {
            include.wantprint=true;
            ListIncl(*include.p_header);
        }ind_end;
    }
}

// Mark the includes reachable from the selected targets' sources in the pass
// BUILDDIR is running.  Under -ood only out-of-date sources count, as in MarkList.
static void MarkListIncl(abt::FBuilddir &builddir) {
    ind_beg(abt::_db_zs_sel_target_curs,target,abt::_db) if (abt::InPassQ(builddir, target)) {
        ind_beg(abt::target_c_targsrc_curs,targsrc,target) if (SourceQ(targsrc) && Regx_Match(abt::_db.cmdline.srcfile,src_Get(targsrc))) {
            if (abt::FSrcfile *srcfile=abt::ind_srcfile_Find(src_Get(targsrc))) {
                if (!abt::_db.cmdline.ood || srcfile->ood) {
                    ListIncl(*srcfile);
                }
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Print the includes MarkListIncl marked, each once.
static void PrintListIncl() {
    ind_beg(abt::_db_include_curs,include,abt::_db) if (include.wantprint && Regx_Match(abt::_db.cmdline.srcfile,srcfile_Get(include))) {
        dev::Include out;
        abt::include_CopyOut(include,out);
        prlog(out);
    }ind_end;
}

// -----------------------------------------------------------------------------

static void Main_Helpscreen() {
    tempstr all_tgts;
    int len_before=0;
    algo::ListSep ls;
    ind_beg(abt::_db_target_curs, target,abt::_db) {
        all_tgts << ls;
        if (ch_N(all_tgts) > len_before + 80) { all_tgts << "\n    "; len_before=ch_N(all_tgts); }
        all_tgts << target.target;
    }ind_end;
    prlog("all targets:" <<all_tgts);
}

// -----------------------------------------------------------------------------

// Add to JCDB the compile commands of the selected targets in the pass BUILDDIR is
// running, separated by LS.
static void Main_CreateJcdb(abt::FBuilddir &builddir, algo::ListSep &ls, cstring &jcdb) {
    ind_beg(abt::_db_zs_sel_target_curs,target,abt::_db) if (abt::InPassQ(builddir, target)) {
        tempstr outfile = GetOutfile(builddir,target);
        Set(builddir.R, "$target", target.target);
        Set(builddir.R, "$outfile", outfile);
        Set(builddir.R, "$outbase", StripExt(outfile));
        ind_beg(abt::target_c_srcfile_curs,srcfile,target) {
            Set(builddir.R,"$srcfile",srcfile.srcfile);
            Set(builddir.R,"$objpath",GetObjpath(builddir,srcfile));
            jcdb
                << ls
                << "{\"directory\":\"" << algo::GetCurDir() << "\""
                << ",\"command\":\"" << abt::EvalSrcfileCmdline(builddir,target,srcfile) << "\""
                << ",\"file\":\"" << srcfile.srcfile << "\"}" << eol;
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

static void line_n_Update(abt::FSrcfile *srcfile) {
    if (srcfile->line_n == 0) {
        algo_lib::MmapFile file;
        MmapFile_Load(file,srcfile->srcfile);
        ind_beg(Line_curs, curs, file.text) {
            (void)curs;
            srcfile->line_n++;
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Create the commands between START and END that build the selected targets in the pass
// BUILDDIR is running: start -> compile -> link -> end.
static void Main_CreateCmds(abt::FBuilddir &builddir, abt::FSyscmd *start, abt::FSyscmd *end) {
    algo_lib::Replscope &R = builddir.R;
    ind_beg(abt::_db_zs_sel_target_curs, target,abt::_db) if (target.p_ns->nstype != dmmeta_Nstype_custom && abt::InPassQ(builddir, target)) {
        target.syscmd_start           = abt::NewCmd(start,end);
        target.syscmd_compile         = abt::NewCmd(target.syscmd_start,end);
        target.syscmd_link            = abt::NewCmd(target.syscmd_compile,end);
        abt::FSyscmd *syscmd_insttarg = abt::NewCmd(target.syscmd_link,end);
        target.syscmd_end             = abt::NewCmd(syscmd_insttarg,end);
        tempstr outfile = GetOutfile(builddir,target);
        Set(R, "$target", target.target);
        Set(R, "$outfile", outfile);
        Set(R, "$outbase", StripExt(outfile));

        // build step
        ind_beg(abt::target_c_srcfile_curs, srcfile,target) if (Regx_Match(abt::_db.cmdline.srcfile,srcfile.srcfile)) {
            // preprocess source file
            Set(R,"$srcfile",srcfile.srcfile);
            tempstr objpath=GetObjpath(builddir,srcfile);
            if (abt::_db.cmdline.preproc) {
                Set(R,"$objpath",ReplaceExt(objpath, ".i"));
                abt::FSyscmd& cmd_preproc = *NewCmd(target.syscmd_start, target.syscmd_compile);
                cmd_preproc.command << abt::EvalSrcfileCmdline(builddir,target,srcfile) << " -E";
            }
            // compile source file or precompiled header
            if (abt::_db.cmdline.build && srcfile.ood) {
                Set(R,"$objpath",objpath);
                abt::FSyscmd& cmd_compile = *NewCmd(target.syscmd_start, target.syscmd_compile);
                cmd_compile.outfile = objpath;
                // For the coverage config remove the .gcda file: once .o and .gcno are recompiled,
                // the old .gcda is invalid and MUST be removed.
                if (cfg_Get(builddir) == dev_Cfg_cfg_coverage) {
                    cmd_compile.command << "rm -f "<<ReplaceExt(objpath, ".gcda")<<"; ";
                }
                cmd_compile.command << abt::EvalSrcfileCmdline(builddir,target,srcfile);
                line_n_Update(&srcfile);
                cmd_compile.line_n += srcfile.line_n;
            }
        }ind_end;

        // if a source file filter as specified, do not perform link step
        bool canlink = accepts_all_Get(abt::_db.cmdline.srcfile.flags);

        // link step
        if (abt::_db.cmdline.build && target.ood && canlink) {
            cstring objs,libs;
            DepsObjList(builddir,target,objs,libs);
            Set(R,"$objs",objs);
            Set(R,"$libs",libs);
            if (target.p_ns->nstype == dmmeta_Nstype_lib
                || target.p_ns->nstype == dmmeta_Nstype_exe
                || target.p_ns->nstype == dmmeta_Nstype_so) {
                tempstr tempfile = tempstr()<< outfile<<".tmp";
                Set(R, "$origoutfile", "$outfile");
                Set(R, "$outfile", tempfile);
                abt::FSyscmd& cmd = *NewCmd(target.syscmd_link, target.syscmd_end);
                cmd.outfile = tempfile;// file to clean on failure
                cmd.command << Subst(R,"rm -f $outfile");
                if (target.p_ns->nstype == dmmeta_Nstype_lib) {
                    // Recreate the lib from scratch, so stale archive members vanish.
                    if (compiler_Get(builddir) == dev_Compiler_compiler_cl) {
                        cmd.command << "\n"<<Subst(R,"$_ar /nologo $objs /out:$outfile");
                    } else {
                        cmd.command << "\n"<<Subst(R,"$_ar cr $outfile $objs && $ranlib $outfile");
                    }
                } else {
                    cmd.command << "\n"<<abt::EvalLinkCmdline(builddir,target);
                    // On Linux the DWARF sections of an executable or shared object move to
                    // $out_dir/.debug/<name>.debug, compressed (about a third the size), and the binary keeps its symbol table and a
                    // debuglink to that file, which gdb, addr2line, ASan and valgrind follow.  A
                    // binary ships without its debug info, and a crash report's build id and
                    // offsets (algo_lib.build) map to the file.  .debug/ beside the binary is a
                    // directory gdb searches for a debuglink, and a packager that ships the debug
                    // files or leaves them out reads the same path, so a change here changes it there.
                    if (strptr(uname_Get(builddir)) == "Linux") {
                        tempstr debugfile(algo_lib::GetDebugfile(abt::GetOutfile(builddir,target)));
                        Set(R, "$debugdir", Pathcomp(debugfile, "/RL"));
                        Set(R, "$debugfile", debugfile);
                        cmd.command << "\n" << Subst(R, "mkdir -p $debugdir"
                                                     " && objcopy --only-keep-debug --compress-debug-sections=zlib $outfile $debugfile"
                                                     " && objcopy --strip-debug --add-gnu-debuglink=$debugfile $outfile"
                                                     // a line ending in && continues to the mv, so a failed split fails the link
                                                     " &&");
                    }
                }
                cmd.command << Subst(R,"\nmv -f $outfile $origoutfile");
            }
        }

        // With -install, point bin/<target> at the executable and lib/<target><soext> at
        // the shared object.
        bool exe = target.p_ns->nstype == dmmeta_Nstype_exe;
        bool so = target.p_ns->nstype == dmmeta_Nstype_so;
        if (abt::_db.cmdline.install && (exe || so) && canlink) {
            abt::FSyscmd& cmd_inst = *NewCmd(syscmd_insttarg, target.syscmd_end);
            cmd_inst.redirect = false;
            Set(R, "$instname", Pathcomp(outfile, "/RR"));
            Set(R, "$instdir", exe ? "bin" : "lib");
            Ins(&R, cmd_inst.command, "ln -sf ../$out_dir/$instname $instdir/$instname");
        }
    }ind_end;

    // Create dependencies between build commands; a target's dependencies belong to
    // every pass the target is in.
    ind_beg(abt::_db_zs_sel_target_curs, target,abt::_db) if (target.p_ns->nstype != dmmeta_Nstype_custom && abt::InPassQ(builddir, target)) {
        ind_beg(abt::target_c_targdep_curs, dep,target) {
            // library or list of objects -- can compile in parallel with it, must wait for link step
            if (dep.p_parent->p_ns->nstype == dmmeta_Nstype_lib
                || dep.p_parent->p_ns->nstype == dmmeta_Nstype_objlist) {
                abt::syscmddep_InsertMaybe(dev::Syscmddep(target.syscmd_link->rowid, dep.p_parent->syscmd_end->rowid));
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Mark the builddirs that match the command line as selected.  CFG defaults to release;
// UNAME, COMPILER and ARCH default from the soft link build/$cfg, or from build/release, which
// the bootstrap makes, when build/$cfg is no link (a cfg never built, or a directory).
static void Main_GuessParams() {
    // pick a default config (release most of the time)
    if (!ch_N(abt::_db.cmdline.cfg.expr)) {
        Regx_ReadSql(abt::_db.cmdline.cfg, dev_Cfg_cfg_release, true);
    }
    ind_beg(abt::_db_cfg_curs,cfg,abt::_db) if (cfg.cfg!="" && Regx_Match(abt::_db.cmdline.cfg, cfg.cfg)) {
        // Fill in uname, compiler and arch from the defaults that bootstrap provides.  For
        // example build/release -> Linux-clang++.release-x86_64 yields Linux, clang++ and
        // x86_64 from cfg alone.
        tempstr dflt_builddir(algo::ReadLink(tempstr("build/")<<cfg.cfg));
        if (dflt_builddir == "") {
            dflt_builddir = algo::ReadLink(tempstr("build/")<<dev_Cfg_cfg_release);
        }
        tempstr uname(abt::_db.cmdline.uname);
        tempstr compiler(abt::_db.cmdline.compiler);
        tempstr arch(abt::_db.cmdline.arch);
        if (uname == "") {
            uname = dev::Builddir_uname_Get(dflt_builddir);
        }
        if (compiler == "") {
            compiler = dev::Builddir_compiler_Get(dflt_builddir);
        }
        if (arch == "") {
            arch = dev::Builddir_arch_Get(dflt_builddir);
        }
        tempstr key_builddir = dev::Builddir_Concat_uname_compiler_cfg_arch(uname,compiler,cfg.cfg,arch);
        abt::FBuilddir *builddir = abt::ind_builddir_Find(key_builddir);
        vrfy(builddir, tempstr()<<"abt.builddir"
             <<Keyval("builddir",key_builddir)
             <<Keyval("comment","unsupported configuration; add this key to dev.builddir table"));
        builddir->select = true;
        if (abt::_db.c_builddir == NULL) {
            abt::_db.c_builddir = builddir;
        }
        // Pick the soft link ($cfg) as the output directory when no other parameter was
        // customized on the command line and -shortlink is unset.  Then the soft links
        // that -install puts under bin keep symbolic names (amc -> ../build/release/amc).
        builddir->path << "build/" << (key_builddir == builddir->builddir && !abt::_db.cmdline.shortlink ? tempstr(cfg.cfg) : key_builddir);
        //initialize replacements
        Set(builddir->R,"$uname"   ,uname);
        Set(builddir->R,"$compiler",compiler);
        Set(builddir->R,"$cfg"     ,cfg.cfg);
        Set(builddir->R,"$arch"    ,arch);
        Set(builddir->R,"$out_dir" ,builddir->path);
        Set(builddir->R,"$_ar"     ,builddir->p_compiler->ar);// avoid substitution conflict with $arch
        Set(builddir->R,"$ranlib"  ,builddir->p_compiler->ranlib);
        Set(builddir->R,"$libext"  ,builddir->p_compiler->libext);
        Set(builddir->R,"$link"    ,builddir->p_compiler->link);
        Set(builddir->R,"$buildpath",builddir->path);
        Set(builddir->R,"$builddir","$uname-$compiler.$cfg-$arch");
    }ind_end;
}

// -----------------------------------------------------------------------------

static void CreateTmpdir() {
    algo_lib::GetTempDir();
    if (abt::_db.cmdline.printcmd) {
        prlog("mkdir -p temp " << algo_lib::_db.tempdir);
    }
    setenv(algo_lib::dev_envvar_TMPDIR,Zeroterm(algo_lib::_db.tempdir),1);
}

// -----------------------------------------------------------------------------

static void DetectCache() {
    // ignore in 'printcmd' (bootstrap) mode
    if (!abt::_db.cmdline.printcmd && abt::_db.cmdline.jcdb=="") {
        bool gcache_enabled = algo::DirectoryQ(".gcache/") && algo::FileQ("bin/gcache");
        bool ccache_enabled = algo::DirectoryQ(".ccache/");
        // use switch without default to ensure that all options are processed
        switch (cache_GetEnum(abt::_db.cmdline)) {
        case command_abt_cache_auto:
            abt::_db.gcache=gcache_enabled;
            abt::_db.ccache=ccache_enabled && !abt::_db.gcache;
            break;
        case command_abt_cache_none:
            break;
        case command_abt_cache_gcache:
        case command_abt_cache_gcache_force:
            abt::_db.gcache=gcache_enabled;
            if (!abt::_db.gcache) {
                prerr("abt.notice"<<Keyval("message","gcache disabled, first run gcache -install -enable"));
            }
            break;
        case command_abt_cache_ccache:
            abt::_db.ccache=ccache_enabled;
            if (!abt::_db.ccache) {
                prerr("abt.notice"<<Keyval("message","ccache disabled, first run ccashe-use"));
            }
        }
    }
}

// -----------------------------------------------------------------------------

static void CheckActed() {
    bool acted = false;
    acted |= abt::_db.cmdline.gitinfo;
    acted |= abt::_db.cmdline.list;
    acted |= abt::_db.cmdline.listincl;
    acted |= ch_N(abt::_db.cmdline.disas.expr)>0;
    acted |= abt::_db.cmdline.preproc;
    acted |= abt::_db.cmdline.build;
    acted |= abt::_db.cmdline.clean;
    acted |= abt::_db.cmdline.install;

    if (!acted) {
        prerr("abt.noaction"
              <<Keyval("comment","no action specified. use -help for more information"));
    }
    // display list of groups, and available targets.
    if (!acted) {
        Main_Helpscreen();
    }
}

// -----------------------------------------------------------------------------

static void RewriteOpts() {
    if (!abt::_db.cmdline.build
        && !abt::_db.cmdline.gitinfo
        && !abt::_db.cmdline.list
        && !abt::_db.cmdline.listincl
        && !abt::_db.cmdline.ood
        && !abt::_db.cmdline.clean
        && !abt::_db.cmdline.preproc
        && ch_N(abt::_db.cmdline.target.expr)) {
        abt::_db.cmdline.build=true; // pick a reasonable default
    }
    // A big machine has many users, so the default leaves most of its CPUs to them.
    if (abt::_db.cmdline.maxjobs == 0) {
        abt::_db.cmdline.maxjobs = algo::GetSharedJobs(algo::GetNcore());
    }
    abt::_db.cmdline.maxjobs = i32_Max(abt::_db.cmdline.maxjobs, 1);

    // implies
    if (abt::_db.cmdline.ood) {
        abt::_db.cmdline.list = true;
    }
    // install implies build
    if (abt::_db.cmdline.install) {
        abt::_db.cmdline.build = true;
    }
    if (abt::_db.cmdline.printcmd) {
        prlog("set -e");// exit on first error
        prlog("set -x");// show commands
        abt::_db.cmdline.maxjobs = 1;// deterministic output
        abt::_db.cmdline.force = true;// make everything out-of-date
    }
}

// -----------------------------------------------------------------------------

static void Main_Dry() {
    if (abt::_db.cmdline.dry_run) {
        ind_beg(abt::_db_syscmd_curs, syscmd,abt::_db) {
            dev::Syscmd temp;
            abt::syscmd_CopyOut(syscmd, temp);
            prlog(temp);
        }ind_end;
        ind_beg(abt::_db_syscmddep_curs, syscmddep,abt::_db) {
            dev::Syscmddep temp;
            abt::syscmddep_CopyOut(syscmddep, temp);
            prlog(temp);
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------

tempstr abt::GetOutfile(abt::FBuilddir &builddir, abt::FTarget &target) {
    tempstr ret;
    tempstr prefix = DirFileJoin(abt::GetPassDir(builddir), target.target);
    if (target.p_ns->nstype == dmmeta_Nstype_lib) {
        ret << prefix << "-" << arch_Get(builddir) << builddir.p_compiler->libext;
    } else if (target.p_ns->nstype == dmmeta_Nstype_exe) {
        ret << prefix << builddir.p_compiler->exeext;
    } else if (target.p_ns->nstype == dmmeta_Nstype_so) {
        ret << prefix << builddir.p_compiler->soext;
    }
    return ret;
}

// -----------------------------------------------------------------------------

static void Main_ShowReport() {
    abt::_db.report.n_target = abt::zs_sel_target_N();
    ind_beg(abt::_db_zs_sel_target_curs, target,abt::_db) {
        // After a failed scan Main_CreateCmds never ran, so syscmd_end is unset for a target that
        // was not installed; do not read its exit status.
        if (abt::_db.cmdline.install
            && target.p_ns->nstype != dmmeta_Nstype_custom
            && target.syscmd_end) {
            // this is inaccurate -- only shows last builddir
            abt::_db.report.n_install += target.syscmd_end->status ==0;
        }
    }ind_end;
    if (abt::_db.cmdline.report) {
        prlog(abt::_db.report);
    }
}

// -----------------------------------------------------------------------------

static void CreateDirRecurseV(strptr dir) {
    CreateDirRecurse(dir);
    if (abt::_db.cmdline.printcmd) {
        prlog("mkdir -p "<<dir<<" || true");
    }
}

// -----------------------------------------------------------------------------

void abt::Main() {
    algo::UnTime starttime = algo::CurrUnTime();
    algo::SetupExitSignals();

    _db.tty=isatty(1);
    RewriteOpts();
    Main_GuessParams();
    DetectCache();
    if (abt::_db.cmdline.build) {
        CreateTmpdir();
    }
    ind_beg(_db_tool_opt_curs,tool_opt,_db) {
        Regx_ReadSql(tool_opt.regx_opt,Pathcomp(tool_opt.tool_opt,"/LL"),true);
        Regx_ReadSql(tool_opt.regx_target,target_Get(tool_opt),true);
    }ind_end;
    Main_SelectTarget();

    ind_beg(abt::_db_zs_sel_target_curs, target,abt::_db) {
        Main_ComputeAlldep(target,target);
    }ind_end;
    Main_RunPkgconfig();
    Main_DropUnavailable();
    Main_MarkPass();

    // Stamp the build identity before the scan, because arg.cpp includes the file that
    // this writes.
    abt::WriteGitinfo();

    // scan source files and headers
    abt::ScanSrcfile();
    // the timestamps read sources and headers, and -clean deletes only outputs
    abt::ComputeTimestamps();

    // A build runs an abt no older than its own sources (SelfStaleQ).  This
    // happens before the lock, which the child build takes.  A tree with no
    // target abt, such as a test's input directory, has no abt sources to check.
    abt::FTarget *self = abt::ind_target_Find("abt");
    if (self) {
        Main_ComputeAlldep(*self,*self);
    }
    bool selfcheck = abt::_db.cmdline.build
        && !abt::_db.cmdline.dry_run
        && !abt::_db.cmdline.printcmd
        && abt::_db.cmdline.jcdb == ""
        && algo_lib::_db.exit_code == 0
        && ch_N(strptr(getenv(algo_lib::dev_envvar_ABT_SELFBUILD))) == 0
        && self;
    if (selfcheck && SelfStaleQ(*self)) {
        Main_RebuildSelf();
    }

    // create top-level build directory
    bool sopass = SoPassQ();
    if (abt::_db.cmdline.build && algo_lib::_db.exit_code == 0) {
        ind_beg(_db_builddir_curs,builddir,_db) if (builddir.select) {
            CreateDirRecurseV(DirFileJoin("build",cfg_Get(builddir)));
            CreateDirRecurseV(builddir.path);
            if (sopass) {
                CreateDirRecurseV(DirFileJoin(builddir.path, "so"));
            }
            LockFileInit(builddir.lockfile, DirFileJoin(builddir.path, "abt.lock"));
        }ind_end;
    }

    // Clean before any compiling or out-of-date determination.
    if (abt::_db.cmdline.clean) {
        ind_beg(_db_builddir_curs,builddir,_db) if (builddir.select) {
            for (int so = 0; so <= int(sopass); so++) {
                SetPass(builddir, so);
                Main_Clean(builddir);
            }
        }ind_end;
    }

    // Per pass of each selected build directory: compute out-of-date state, mark listing rows,
    // create commands.  The so pass runs only when a shared object is selected (Main_MarkPass).
    bool create_cmds = algo_lib::_db.exit_code==0 && abt::_db.cmdline.jcdb=="";
    abt::FSyscmd *start=NULL,*end=NULL;
    algo::ListSep jcdb_ls(",");
    cstring jcdb("[");
    ind_beg(_db_builddir_curs,builddir,_db) if (builddir.select) {
        for (int so = 0; so <= int(sopass); so++) {
            SetPass(builddir, so);
            abt::ComputeOod(builddir);
            if (abt::_db.cmdline.list) {
                MarkList(builddir);
            }
            if (abt::_db.cmdline.listincl) {
                MarkListIncl(builddir);
            }
            if (create_cmds) {
                Main_CreateCmds(builddir,start,end);
            }
            if (abt::_db.cmdline.jcdb!="") {
                Main_CreateJcdb(builddir, jcdb_ls, jcdb);
            }
        }
    }ind_end;
    if (abt::_db.cmdline.list) {
        PrintList();
    }
    if (abt::_db.cmdline.listincl) {
        PrintListIncl();
    }

    if (algo_lib::_db.exit_code==0) {
        if (abt::_db.cmdline.jcdb!="") {
            jcdb << "]" << eol;
            StringToFile(jcdb,abt::_db.cmdline.jcdb);
        } else if (abt::_db.cmdline.dry_run) {
            Main_Dry();
        } else {
            abt::Main_Build();
        }
    }

    // check if we actually did anything, and offer help if we didn't.
    CheckActed();

    if (ch_N(abt::_db.cmdline.disas.expr)) {
        abt::Main_Disas();// show disassembly
    }

    // report abt warnings and errors, and execution time
    abt::_db.report.time = algo::CurrUnTime()-starttime;
    if (_db.cmdline.build && _db.gcache && !abt::zs_sel_target_EmptyQ()) {
        // compute hit rate from moment of invocation
        command::gcache gcache;
        gcache.hitrate=true;
        gcache.after=starttime;
        cstring out = SysEval(command::gcache_ToCmdline(gcache)<<" 2>&1",FailokQ(true));
        ind_beg(Line_curs,line,out) {
            report::gcache_hitrate hr;
            if (gcache_hitrate_ReadStrptrMaybe(hr,line)) {
                abt::_db.report.hitrate=hr.hitrate;
                abt::_db.report.pch_hitrate=hr.pch_hitrate;
                break;
            }
        }ind_end;
    }

    Main_ShowReport();
    verblog(abt::_db.trace);

    if (abt::_db.report.n_err > 0) {
        algo_lib::_db.exit_code = 1;
    }
}
