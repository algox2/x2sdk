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
// Target: atf_ci (exe) -- Normalization tests (see citest table)
// Exceptions: yes
// Source: cpp/atf_ci/normalize.cpp
//

#include "include/algo.h"
#include "include/atf_ci.h"
#include "include/lib_git.h"

// -----------------------------------------------------------------------------

void atf_ci::citest_checkclean() {
    // do nothing - atf_ci will check clean dirs
    // after this test
}

// -----------------------------------------------------------------------------

// Delete files that haven't been accessed in the last couple days
void atf_ci::citest_cleantemp() {
    algo::UnTime thresh = algo::CurrUnTime() - algo::UnDiffHMS(48,0,0);
    ind_beg(algo::Dir_curs,entry,"temp/*") if (!StartsWithQ(entry.filename, ".")) {
        algo::UnTime atime = entry.is_dir ? DirAtime(entry.pathname) : FileAtime(entry.pathname);
        // empty dir will yield atime = 0, don't delete it
        if (atime.value && atime < thresh){
            prlog("cleanup: "<<entry.pathname);
            if (entry.is_dir) {
                RemDirRecurse(entry.pathname,true);
            } else {
                DeleteFile(entry.pathname);
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Rewrite dev.gitfile to list exactly the files that git tracks: each existing
// row goes out as an acr.delete line, each tracked file comes back as a row, and
// acr -replace writes the table in its sorted form.
static void UpdateGitfile() {
    tempstr input;
    ind_beg(algo::FileLine_curs,line,SsimFname(atf_ci::_db.cmdline.in,dmmeta_Ssimfile_ssimfile_dev_gitfile)) {
        input << "acr.delete  " << line << eol;
    }ind_end;
    tempstr files(SysEval("git ls-files",FailokQ(false),1024*1024*100));
    ind_beg(algo::Line_curs,fname,files) {
        dev::Gitfile gitfile;
        gitfile.gitfile = fname;
        input << gitfile << eol;
    }ind_end;
    algo::strptr txnfile("temp/atf_ci_gitfile.ssim");
    StringToFile(input,txnfile);
    command::acr_proc acr;
    acr.cmd.in = atf_ci::_db.cmdline.in;
    acr.cmd.replace=true;
    acr.cmd.write=true;
    acr.cmd.print=false;
    acr.cmd.report=false;
    acr.proc.fstdin<<"<"<<txnfile;
    acr_ExecX(acr);
}

// -----------------------------------------------------------------------------

// True when FNAME is a tracked C or C++ source under cpp/ that no dev.targsrc row
// compiles, so its functions never link.  dev.targsrc rows name only files that the
// table loaded before the regeneration holds, so a file new to it has no row either.
static bool UncompiledQ(strptr fname) {
    bool source = StartsWithQ(fname,"cpp/") && (EndsWithQ(fname,".cpp") || EndsWithQ(fname,".c"));
    atf_ci::FGitfile *gitfile = source ? atf_ci::ind_gitfile_Find(fname) : NULL;
    return source && !(gitfile && gitfile->c_targsrc);
}

// -----------------------------------------------------------------------------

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
void atf_ci::citest_gitfile() {
    UpdateGitfile();
    ind_beg(atf_ci::_db_gitpath_curs,gitpath,atf_ci::_db) {
        Regx_ReadSql(gitpath.regx,gitpath.gitpath,true);
    }ind_end;
    ind_beg(algo::FileLine_curs,line,SsimFname(atf_ci::_db.cmdline.in,dmmeta_Ssimfile_ssimfile_dev_gitfile)) {
        dev::Gitfile gitfile;
        if (Gitfile_ReadStrptrMaybe(gitfile,line)) {
            bool allowed=false;
            bool denied=false;
            ind_beg(atf_ci::_db_gitpath_curs,gitpath,atf_ci::_db) {
                if (Regx_Match(gitpath.regx,gitfile.gitfile)) {
                    allowed=allowed || !gitpath.deny;
                    denied=denied || gitpath.deny;
                }
            }ind_end;
            bool placed=allowed && !denied;
            bool exist=FileObjectExistsQ(gitfile.gitfile);
            bool uncompiled=UncompiledQ(gitfile.gitfile);
            if (!exist || !placed || uncompiled) {
                prlog((!exist ? "atf_ci.missing_file" : !placed ? "atf_ci.stray_file" : "atf_ci.uncompiled_file")
                      <<Keyval("success","N")
                      <<Keyval("gitfile",gitfile.gitfile)
                      <<Keyval("comment",!exist ? "File missing from filesystem"
                               : denied ? "A dev.gitpath deny pattern refuses this file"
                               : !placed ? "No dev.gitpath pattern matches this file"
                               : "No dev.targsrc row compiles this file: add one naming the target that links it"));
                algo_lib::_db.exit_code=1;
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

void atf_ci::citest_scanreadme() {
    // update list of readmes: every markdown file under txt/.  A diagram or
    // other file kept beside a page is not a readme.
    cstring out;
    ind_beg(_db_gitfile_curs,gitfile,_db) if (StartsWithQ(gitfile.gitfile,"txt/") && EndsWithQ(gitfile.gitfile,".md")) {
        // print just the pkey so that other attrs don't get overwritten
        out << "dev.readmefile gitfile:"<<gitfile.gitfile<<eol;
    }ind_end;
    algo_lib::FTempfile tempfile;
    TempfileInitX(tempfile,"readme");
    StringToFile(out,tempfile.filename);
    command::acr_proc acr;
    acr.cmd.write   = true;
    acr.cmd.merge   = true;
    acr.proc.fstdin << "<"<<tempfile.filename;
    acr.cmd.print   = true;
    acr.cmd.report  = false;
    acr_ExecX(acr);
}

// -----------------------------------------------------------------------------

void atf_ci::citest_quickreadme() {
    command::abt_md_proc abt_md;
    abt_md.cmd.evalcmd=false;
    abt_md_ExecX(abt_md);
}

// -----------------------------------------------------------------------------

void atf_ci::citest_ssimfile() {
    ind_beg(algo::Dir_curs,dir,"data/*") {
        ind_beg(algo::Dir_curs,file,tempstr()<<dir.pathname<<"/*.ssim") {
            tempstr ssimfile(Pathcomp(file.pathname,"/LR.RL"));// data/acmdb/device.ssim -> acmdb/device
            Replace(ssimfile,"/",".");
            vrfy(atf_ci::ind_ssimfile_Find(ssimfile)
                 ,tempstr()<<"atf_ci.stray_ssimfile"
                 <<Keyval("fname",file.pathname)
                 <<Keyval("ssimfile",ssimfile)
                 <<Keyval("comment","No ssimfile entry exists for this file"));
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Check that data/dev/gitinfo.ssim holds no row, and fail naming the row when it
// does.  apm -build writes the release commit into a release tree's gitinfo.ssim,
// and abt takes that row over git.  A row that merges would stamp that one commit
// into every checkout's binaries.  A checkout names its commit through git, so a
// row in its file is a leak from a release tree.
void atf_ci::citest_gitinfo() {
    tempstr row(Trimmed(FileToString("data/dev/gitinfo.ssim", algo::FileFlags())));
    vrfy(row == ""
         ,tempstr()<<"atf_ci.gitinfo_row"
         <<Keyval("fname","data/dev/gitinfo.ssim")
         <<Keyval("row",row)
         <<Keyval("comment","the file names a release commit, which outranks git; empty it in a checkout"));
}

// -----------------------------------------------------------------------------

// Fail when a defined term spells the name of a table.  A table name is a key: its rows and
// its ctype's comment define it, so a dev.term row with that spelling is a second definition
// of the word, which the glossary forbids.  A table name joins a term's words with `_` or
// with nothing, so both sides are compared with spaces and `_` removed: `step band` spells
// `amcdb.stepband` and `group epoch` spells `group_epoch`.
void atf_ci::citest_term() {
    tempstr bad;
    ind_beg(atf_ci::_db_term_curs, term, atf_ci::_db) {
        term.squeezed = term.term;
        Replace(term.squeezed, " ", "");
        Replace(term.squeezed, "_", "");
        atf_ci::ind_term_squeezed_InsertMaybe(term);
    }ind_end;
    ind_beg(atf_ci::_db_ssimfile_curs, ssimfile, atf_ci::_db) {
        cstring squeezed(name_Get(ssimfile));
        Replace(squeezed, "_", "");
        atf_ci::FTerm *term = atf_ci::ind_term_squeezed_Find(squeezed);
        if (term) {
            bad << Keyval("term", term->term) << Keyval("ssimfile", ssimfile.ssimfile);
        }
    }ind_end;
    vrfy(bad == "", tempstr()<<"atf_ci.term_is_key  "<<Trimmed(bad)
         <<Keyval("comment","a table name is a key and needs no glossary entry; delete the dev.term row"));
}

// -----------------------------------------------------------------------------

void atf_ci::citest_normalize_acr() {
    command::acr_proc acr;
    acr.cmd.check = true;
    acr.cmd.x     = true;
    acr.cmd.write = true;
    acr.cmd.query = "%";
    acr.cmd.print = false;
    acr.cmd.report = false;
    acr_ExecX(acr);
}

// -----------------------------------------------------------------------------

// Return the comment that ends LINE, a row of ssim: the text from the first `#`
// outside a quoted value, where the tuple reader stops, or an empty string.
static strptr GetRowComment(strptr line) {
    i64 end = 0;
    ind_beg(algo::Attr_curs, attr, line) {
        end = attr.iter.index;
    }ind_end;
    strptr rest = algo::Trimmed(algo::ch_RestFrom(line, end));
    return algo::StartsWithQ(rest, "#") ? rest : strptr();
}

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
void atf_ci::citest_tuplefile() {
    ind_beg(atf_ci::_db_tuplefile_curs, tuplefile, atf_ci::_db) {
        algo_lib::MmapFile file;
        cstring out;
        if (!MmapFile_Load(file, tuplefile.gitfile)) {
            algo::PrerrFileFail("atf_ci.tuplefile_read", tuplefile.gitfile, "tuple file could not be read");
            algo_lib::_db.exit_code = 1;
        } else {
            ind_beg(algo::Line_curs, line, file.text) {
                strptr tag = algo::GetTypeTag(line);
                bool keep = !ch_N(tag) || StartsWithQ(tag, "#");
                algo::Tuple tuple;
                bool readq = !keep && algo::Tuple_ReadStrptrMaybe(tuple, line);
                lib_ctype::FCtype *ctype = readq ? lib_ctype::TagToCtype(tuple) : NULL;
                tempstr row = keep || !readq ? tempstr(line) : lib_ctype::NormalizeSsimTuple(line, false);
                if (!keep && !readq) {
                    prerr("atf_ci.tuplefile_badline"
                          <<Keyval("file",tuplefile.gitfile)
                          <<Keyval("line",ind_curs(line).i+1)
                          <<Keyval("text",line)
                          <<Keyval("comment","the line does not read as a tuple"));
                    algo_lib::_db.exit_code = 1;
                } else if (readq && !ctype) {
                    prlog("atf_ci.tuplefile_drop"
                          <<Keyval("file",tuplefile.gitfile)
                          <<Keyval("line",ind_curs(line).i+1)
                          <<Keyval("text",line)
                          <<Keyval("comment","the type tag names no table or message that the schema has"));
                } else if (ctype) {
                    // an attribute drops exactly when the normal form leaves it out
                    algo::Tuple normal;
                    (void)algo::Tuple_ReadStrptrMaybe(normal, row);
                    ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
                        if (!algo::attr_Find(normal, attr.name, 0)) {
                            prlog("atf_ci.tuplefile_dropattr"
                                  <<Keyval("file",tuplefile.gitfile)
                                  <<Keyval("line",ind_curs(line).i+1)
                                  <<Keyval("attr",attr.name)
                                  <<Keyval("comment","the normal form leaves the attribute out: it names no field of the row's ctype, or one the ctype computes"));
                        }
                    }ind_end;
                }
                bool emit = keep || !readq || ctype;
                strptr comment = keep || !readq ? strptr() : GetRowComment(line);
                if (emit && ch_N(comment)) {
                    row << "  " << comment;
                }
                if (emit) {
                    out << row << eol;
                }
            }ind_end;
            if (!algo::SaveFile(out, tuplefile.gitfile, "atf_ci.tuplefile_write", "tuple file could not be written")) {
                algo_lib::_db.exit_code = 1;
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Run every src_ed check (acr dev.srccheck) over the files of every origin; each check
// covers the origins its dev.srccheck.origin names.
void atf_ci::citest_src_ed() {
    command::src_ed src;
    (void)command::check_ReadStrptrMaybe(src, "%");
    (void)command::origin_ReadStrptrMaybe(src, "%");
    SysCmd(src_ed_ToCmdline(src), FailokQ(false));
}

// -----------------------------------------------------------------------------

// Run amc -fixpad and amc.
void atf_ci::citest_amc() {
    command::amc fixpad;
    fixpad.fixpad = true;
    SysCmd(tempstr() << "set -o pipefail; " << amc_ToCmdline(fixpad) << " | acr -merge -write -report:N", FailokQ(false));
    command::amc amc;
    amc.report = false;
    SysCmd(amc_ToCmdline(amc),FailokQ(false));
}

// -----------------------------------------------------------------------------

static void InsertCopyright(cstring &out) {
    cstring text = FileToString(atf_ci::dev_gitfile_conf_copyright_txt);
    ind_beg(Line_curs,line,text) {
        out<<"#";
        if (ch_N(line)) {
            out<<" "<<line;
        }
        out<<eol;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Create a bootstrap file for each build dir
void atf_ci::citest_bootstrap() {
    // Check that every entry in the bin/bootstrap directory is a valid 'builddir'
    ind_beg(algo::Dir_curs,entry,"bin/bootstrap/*") {
        vrfy(ind_builddir_Find(entry.filename)
             , tempstr()<<"Missing entry in dev.builddir table for file "
             << entry.pathname<<" in bin/bootstrap");
    }ind_end;

    ind_beg(atf_ci::_db_builddir_curs,builddir,atf_ci::_db) {
        // bootstrap exists only for release
        if (cfg_Get(builddir) == dev_Cfg_cfg_release) {
            // abt build directory
            tempstr outdir;
            outdir << "build/" << builddir.builddir;
            CreateDirRecurse(outdir);

            // bootstrap filename
            cstring bsfile;
            bsfile<<"bin/bootstrap/"<<builddir.builddir;

            // temporary location
            algo_lib::FTempfile tempfile;
            TempfileInitX(tempfile,"bootstrap");

            // invoke abt in bootstrap mode
            cstring text;
            algo_lib::Replscope R;
            Ins(&R, text, "#!/usr/bin/env bash");
            InsertCopyright(text);
            Ins(&R, text, "echo '# this script has been created using atf_ci bootstrap'");
            Ins(&R, text, "echo '# now building an abt executable which will build the rest'");
            Ins(&R, text, "mkdir -p build");
            Ins(&R, text, "set -e");
            Ins(&R, text, "if [ ! -f .ffroot ]; then echo 'Missing .ffroot. Wrong directory?'; exit 1; fi");

            // Create soft links like `release -> Darwin-clang++.release-x86_64` and `debug ->
            // Darwin-clang++.debug-x86_64`.
            ind_beg(atf_ci::_db_cfg_curs,cfg,atf_ci::_db) if (cfg.cfg != "") {
                Set(R,"$thiscfg",cfg.cfg);
                Set(R,"$thisdir",dev::Builddir_Concat_uname_compiler_cfg_arch(uname_Get(builddir)
                                                                              ,compiler_Get(builddir)
                                                                              ,cfg.cfg
                                                                              ,arch_Get(builddir)));
                Ins(&R, text, "");
                Ins(&R, text, "echo '# setting up soft link build/$thiscfg (default)'");
                Ins(&R, text, "rm -f build/$thiscfg");
                Ins(&R, text, "mkdir -p build/$thisdir # create target directory");
                Ins(&R, text, "ln -s $thisdir build/$thiscfg # and a soft link to it");
            }ind_end;

            command::abt_proc abt;
            abt.cmd.uname       = uname_Get(builddir);
            abt.cmd.compiler    = compiler_Get(builddir);
            abt.cmd.arch        = arch_Get(builddir);
            abt.cmd.cfg.expr    = cfg_Get(builddir);
            abt.cmd.install     = true;
            abt.cmd.shortlink   = false;// use explicit soft links
            // These tools, built by ai first, link no system library found by pkg-config, so a
            // fresh host bootstraps before installing one and the file reads the same everywhere.
            abt.cmd.target.expr = tempstr()<<dmmeta_Ns_ns_abt
                                           <<"|"<<dmmeta_Ns_ns_src_ed;
            abt.cmd.printcmd    = true;
            abt.cmd.report      = false;// stay quiet
            abt.cmd.build       = false;
            algo::StringToFile(text,tempfile.filename);
            abt.proc.fstdout << ">>" << tempfile.filename;// append
            abt_ExecX(abt);

            // atomically move new bootstrap file into final location
            verblog("# create "<<bsfile);
            int rc=rename(Zeroterm(tempfile.filename),Zeroterm(bsfile));
            if (rc!=0) {
                algo_lib::_db.exit_code=1;
                prlog("atf_ci.bootstrap"
                      <<Keyval("error",errno)
                      <<Keyval("comment","rename failed"));
            }
            (void)chmod(Zeroterm(bsfile),0755);
        }
    }ind_end;
}



// -----------------------------------------------------------------------------

// Rewrite the header of every hand-written file and fill every update-hdr section.
void atf_ci::citest_file_header() {
    command::src_ed src;
    src.hdr=true;
    src.proto=true;
    src.write=true;
    SysCmd(src_ed_ToCmdline(src),FailokQ(false));
}

// -----------------------------------------------------------------------------

// Fail when a script or a hand-written source carries no copyright notice.
// The check does not add a year: a holder's year stands for a change the
// holder made, and a run of normalize changes nothing.
void atf_ci::citest_non_copyrighted() {
    tempstr bad;
    ind_beg(atf_ci::_db_scriptfile_curs, sf, atf_ci::_db) {
        tempstr contents(algo::FileToString(sf.gitfile));
        if (algo::FindStr(contents,"Copyright") < 0) {
            bad << sf.gitfile << eol;
        }
    }ind_end;
    ind_beg(atf_ci::_db_targsrc_curs, ts, atf_ci::_db) {
        algo::Smallstr200 src(src_Get(ts));
        if (!algo::StartsWithQ(src,"extern") && !lib_git::FindGendir(src)) {
            tempstr contents(algo::FileToString(src));
            if (algo::FindStr(contents,"Copyright") < 0) {
                bad << src << eol;
            }
        }
    }ind_end;
    if (bad != "") {
        vrfy(0,tempstr()<<"Each C++ file, and each non-trivial script file shall be copyrighted."
             " Put copyright notice to the following files:\n"<<bad);
    }
}


// -----------------------------------------------------------------------------

static void GenCheck(strptr dir) {
    ind_beg(algo::Dir_curs,file,DirFileJoin(dir,"*")) {
        int idx=FindStr(file.filename,"_gen.");
        if (idx!=-1) {
            atf_ci::FNs *ns=atf_ci::ind_ns_Find(ch_FirstN(file.filename,idx));
            if (!ns) {
                prlog("# success:N file doesn't appear to be generated by amc (to fix: pipe to  |grep ^acr_ed|sh)");
                prlog("acr_ed -del -srcfile:"<<file.pathname<<" -write");
                algo_lib::_db.exit_code=1;
            }
        }
    }ind_end;
}

void atf_ci::citest_stray_gen() {
    GenCheck("include/gen");
    GenCheck("cpp/gen");
}

// -----------------------------------------------------------------------------

void atf_ci::citest_tempcode() {
    // extra double-quote needed to avoid this check
    // from failing on this file
    int rc=SysCmd("acr dev.targsrc -field:src | xargs -L100 grep -RHn TEMP""CODE");
    if (rc == 0) {
        prerr("SCALPEL LEFT IN PATIENT");
        prerr("It looks like some testing code made its way into the commit.");
        prerr("Please examine the found instances above carefully.");
        prerr("Diallowed code is indicated by the presence of the words TEMP""CODE.");
        algo_lib::_db.exit_code=1;
    }
}

// -----------------------------------------------------------------------------

void atf_ci::citest_lineendings() {
    algo_lib::Regx regx;
    // the text files under txt/; a screenshot there is binary
    Regx_ReadSql(regx, "txt/%.(md|svg)",true);
    cstring files(SysEval("git ls-files",FailokQ(true), 1024*1024*100));
    ind_beg(Line_curs,fname,files) {
        if (Regx_Match(regx,fname) && FileQ(fname)) {
            SysCmd(tempstr() << "perl -pi -e 's/\\r$//;s/\\r/\\n/g' "<<algo::strptr_ToBash(fname),FailokQ(false));
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// indent all script files modified in the last commit
void atf_ci::citest_indent_script() {
    tempstr modfiles(SysEval("git diff-tree --name-only  HEAD -r --no-commit-id",FailokQ(true)));
    ind_beg(Line_curs,line,modfiles) {
        if (atf_ci::FGitfile *gitfile = ind_gitfile_Find(line)) {
            if (gitfile->c_scriptfile && !gitfile->c_noindent) {
                // indent script files -- there are few of them,
                // so it takes no time to indent them all.
                SysCmd(tempstr()<<"bin/cpp-indent "<<gitfile->gitfile
                       <<" >> temp/atf_ci_indent.log 2>&1",FailokQ(false));
                // eliminate windows line endings from script files
                SysCmd(tempstr()<<"perl -pi -e 's/\\r$//' "<<algo::strptr_ToBash(gitfile->gitfile),FailokQ(false));
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

static void Cppcheck(strptr uname, strptr compiler, strptr platform) {
    cstring builddir = tempstr()<<"temp/cppcheck."<<uname<<"."<<compiler;
    cstring project  = tempstr()<<builddir<<"/project.json";
    CreateDirRecurse(builddir);

    // create json compile database
    command::abt_proc abt;
    Regx_ReadSql(abt.cmd.target,"%",true);
    abt.cmd.uname       = uname;
    abt.cmd.cfg.expr    = dev_Cfg_cfg_release;
    abt.cmd.compiler    = compiler;
    abt.cmd.arch        = "x86_64";
    abt.cmd.jcdb        = project;
    abt_ExecX(abt);

    // Run cppcheck.  The build dir caches each file's result under a hash of its preprocessed
    // tokens, so a warm run re-analyzes only what changed.  -j turns off only unusedFunction.
    SysCmd(tempstr()
           << "cppcheck --error-exitcode=1"
           << " --quiet" // suppress too verbose progress
           << " -j" << algo::GetNcore()
           //<< " --addon=cert"
           //<< " --addon=threadsafety"
           << " --std=c++03"
           << " --platform="<<platform
           << " --project="<<project
           << " -i extern" // ignore third party code
           << " --cppcheck-build-dir="<<builddir
           << " --suppressions-list=test/cppcheck-suppressions.txt"
           ,FailokQ(false));
}

// Run static code analyzer
// Check Linux only
void atf_ci::citest_cppcheck() {
    Cppcheck("Linux","g++","unix64");
}

// -----------------------------------------------------------------------------

#ifndef __CYGWIN__
// Answer whether every line of a header's body is text that update-hdr produced.
// A target header such as include/atf_comp.h declares one namespace per group of
// sources and marks it `// update-hdr`; src_ed -proto fills everything inside those braces,
// so indenting it only reproduces the generator's output and wastes time on the
// largest headers.
// A marker on a namespace line says nothing about the rest of the file (include/
// atf_unit.h holds a multi-line macro above its marked namespaces), so the answer is
// yes only when the file is a header, it opens at least one marked namespace, no
// namespace lacks the marker, every marked namespace reaches its closing brace, and
// every line outside them is blank, a `//` comment or a preprocessor directive.
// The walk reads the trimmed line: `namespace` with `// update-hdr` opens a section,
// the next line beginning with `}` closes it, and a section open at EOF means no.
// Every other line outside a section counts as hand-written, as does a `/* */` block.
// This reading is simpler than update-hdr's and more permissive: a marker quoted in a
// block comment opens a section here but not there.  They agree on the plain
// `namespace X { // update-hdr` form, and a disagreement costs one header's
// hand-written part going unindented.
static bool GeneratedHdrQ(strptr fname) {
    int ngen = 0;
    int nhand = 0;
    bool inblock = false;
    if (EndsWithQ(fname, ".h")) {
        ind_beg(algo::FileLine_curs,line,fname) {
            strptr text = Trimmed(line);
            if (!inblock && StartsWithQ(text, "namespace")) {
                inblock = FindStr(text, "// update-hdr") != -1;
                if (inblock) {
                    ngen++;
                } else {
                    nhand++;
                }
            } else if (inblock) {
                inblock = !StartsWithQ(text, "}");
            } else if (ch_N(text) > 0
                       && !StartsWithQ(text, "//")
                       && !StartsWithQ(text, "#")) {
                nhand++;
            }
        }ind_end;
    }
    return ngen > 0 && nhand == 0 && !inblock;
}

// Indent each hand-written C++ file the last commit changed, one emacs per file
// and as many at once as the host has CPUs.  The indenter costs about half a
// second a file, so a thousand files in a row overrun the citest's budget.  One
// file per run keeps bin/cpp-indent's bound per file, so a file it cannot finish
// is skipped alone.
static void IndentCPP() {
    algo_lib::FProc proc;
    ary_Alloc(proc.args) = "git";
    ary_Alloc(proc.args) = "diff-tree";
    ary_Alloc(proc.args) = "--name-only";
    ary_Alloc(proc.args) = "HEAD";
    ary_Alloc(proc.args) = "-r";
    ary_Alloc(proc.args) = "--no-commit-id";
    ary_Alloc(proc.args) = "cpp";
    ary_Alloc(proc.args) = "include";
    proc.fstdin = "</dev/null";// disable any prompting
    proc.fstdout = "|";
    algo_lib::ProcStart(proc);
    tempstr list;
    ind_beg(algo::FileLine_curs,fname,proc.from_stdout)  {
        atf_ci::FGitfile *gitfile = atf_ci::ind_gitfile_Find(fname);
        bool noindent = gitfile && gitfile->c_noindent;
        bool ourfile = !lib_git::FindGendir(fname) && FindStr(fname,"extern/") == -1;
        if  (FileQ(fname) && ourfile && !noindent && !GeneratedHdrQ(fname)) {
            list << fname << eol;
            prlog_("*");
        }
    }ind_end;
    // Stop on a nonzero status from bin/cpp-indent (emacs missing or elisp failed), since an
    // indenter that never ran reads as an indented tree.  An empty list runs nothing.
    StringToFile(list, "temp/atf_ci_indent.lst");
    if (list != "") {
        SysCmd("xargs -P $(getconf _NPROCESSORS_ONLN) -n 1 bin/cpp-indent < temp/atf_ci_indent.lst"
               " >> temp/atf_ci_indent.log 2>&1",FailokQ(false));
    }
}
#endif

// indent any source files modified in the last commit
// indentation under CYGWIN is broken -- and we don't have a cross-platform
// solution. so only try it on Linux
void atf_ci::citest_indent_srcfile() {
#ifndef __CYGWIN__
    prlog_("indenting ... ");
    IndentCPP();
    prlog(" done");
#endif
}

// -----------------------------------------------------------------------------

// Return true if LINE of a source file is copyright or license boilerplate: a
// blank line, a Copyright line, a header field that src_ed -hdr writes, or a whole
// line of one of the license texts.  LICENSETEXT holds those lines, trimmed,
// each between two newlines.
static bool BoilerplateQ(algo::strptr line, algo::strptr licensetext) {
    algo::strptr text = Trimmed(line);
    text = StartsWithQ(text,"//") ? Trimmed(RestFrom(text,2))
        : StartsWithQ(text,"#") ? Trimmed(RestFrom(text,1))
        : text;
    return text == ""
        || StartsWithQ(text,"Copyright (C)")
        || StartsWithQ(text,"License:")
        || StartsWithQ(text,"Target:")
        || StartsWithQ(text,"Exceptions:")
        || StartsWithQ(text,"Source:")
        || StartsWithQ(text,"Header:")
        || StartsWithQ(text,"Contacting ICE")
        || FindStr(licensetext,tempstr() << eol << text << eol) != -1;
}

// Return true if DIFF, a whitespace-blind git diff of one file, adds or removes
// a line that is not boilerplate (see BoilerplateQ, given LICENSETEXT).
static bool RealChangeQ(algo::strptr diff, algo::strptr licensetext) {
    bool ret = false;
    ind_beg(algo::Line_curs,line,diff) {
        bool changed = (StartsWithQ(line,"+") && !StartsWithQ(line,"+++"))
            || (StartsWithQ(line,"-") && !StartsWithQ(line,"---"));
        ret = ret || (changed && !BoilerplateQ(RestFrom(line,1),licensetext));
    }ind_end;
    return ret;
}

// Stamp this year's copyright on the files named by GITFILE_EXPR, a list of paths
// joined by `|`, with one src_ed run, once its length reaches LIMIT; then empty it.  A
// LIMIT of 0 flushes whatever is listed.  One run per batch keeps a commit that
// touches a thousand files inside the citest's timeout, and the limit keeps the
// command line under the kernel's bound on one argument.
static void StampCopyrightMaybe(cstring &gitfile_expr, int limit) {
    if (ch_N(gitfile_expr) > 0 && ch_N(gitfile_expr) >= limit) {
        command::src_ed src;
        src.copyright = true;
        src.write = true;
        src.gitfile.expr = tempstr() << "(" << gitfile_expr << ")";
        SysCmd(src_ed_ToCmdline(src),FailokQ(false));
        ch_RemoveAll(gitfile_expr);
    }
}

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
void atf_ci::citest_copyright_srcfile() {
    cstring licensetext;
    licensetext << eol;
    ind_beg(algo::Dir_curs,file,"conf/*.license.txt") {
        ind_beg(algo::FileLine_curs,line,file.pathname) {
            licensetext << Trimmed(line) << eol;
        }ind_end;
    }ind_end;
    tempstr changes(SysEval("git diff-tree --name-status --diff-filter=AM HEAD -r --no-commit-id",FailokQ(true)));
    cstring gitfile_expr;
    ind_beg(algo::Line_curs,line,changes) {
        algo::strptr fname = Trimmed(RestFrom(line,1));
        atf_ci::FGitfile *gitfile = atf_ci::ind_gitfile_Find(fname);
        atf_ci::FTargsrc *targsrc = gitfile ? gitfile->c_targsrc : NULL;
        atf_ci::FScriptfile *scriptfile = gitfile ? gitfile->c_scriptfile : NULL;
        bool ourfile = !lib_git::FindGendir(fname) && FindStr(fname,"extern/") == -1;
        bool added = StartsWithQ(line,"A");
        bool stampable = FileQ(fname) && ourfile && (targsrc || scriptfile);
        if (stampable && (!added || FindStr(algo::FileToString(fname),"Copyright (C)") == -1)) {
            tempstr diff(SysEval(tempstr()<<"git diff-tree -p -w --no-commit-id HEAD -- "<<strptr_ToBash(fname)
                                 ,FailokQ(true), 1024*1024*64));
            if (RealChangeQ(diff,licensetext)) {
                gitfile_expr << (ch_N(gitfile_expr) > 0 ? "|" : "") << fname;
                StampCopyrightMaybe(gitfile_expr, 32*1024);
            }
        }
    }ind_end;
    StampCopyrightMaybe(gitfile_expr, 0);
}

// -----------------------------------------------------------------------------

void atf_ci::citest_readme() {
    command::abt_md_proc abt_md;
    abt_md_ExecX(abt_md);
}

// -----------------------------------------------------------------------------

void atf_ci::citest_normalize_amc_vis() {
    command::amc_vis amc_vis;
    amc_vis.ctype.expr = "%";
    amc_vis.check      = true;
    SysCmd(amc_vis_ToCmdline(amc_vis),FailokQ(false));
}

// -----------------------------------------------------------------------------

void atf_ci::citest_normalize_acr_my() {
#if defined(__CYGWIN__)
    prlog("cygwin doesn't have a working mariadb install. skipping acr_my test");
#else
    command::acr_my_proc acr_my;
    acr_my.cmd.abort = true;
    acr_my_ExecX(acr_my); //return to known state
    command::acr_my_proc acr_my2;
    acr_my2.cmd.start = true;
    acr_my2.cmd.stop  = true;
    acr_my2.cmd.nsdb.expr   = "%";
    acr_my_ExecX(acr_my2);//# round trip all data through mysql
#endif
}

// -----------------------------------------------------------------------------

// Run apm -check over every package, so a key that matches nothing, a record
// that references what its package does not carry, proprietary or copyleft
// content in an open-source package, a file split between two packages, a sync
// pair that disagrees, or a word a package must not carry fails the normalize job.
void atf_ci::citest_apm_check() {
    command::apm_proc apm;
    apm.cmd.package.expr="%";
    apm.cmd.check=true;
    apm_ExecX(apm);
}

// -----------------------------------------------------------------------------

// Write the notice file of every package that names one (apm -notice), so a
// notice that the tree's copyright headers have moved past shows as a diff.
void atf_ci::citest_apm_notice() {
    command::apm_proc apm;
    apm.cmd.package.expr="%";
    apm.cmd.notice=true;
    apm_ExecX(apm);
}

// -----------------------------------------------------------------------------

// The word with any shell punctuation stripped off its front, so that curl is
// still recognised inside $(curl ...) or "curl or api=$(curl.
static strptr BareWord(strptr word) {
    strptr ret = word;
    for (int i = 0; i < word.n_elems; i++) {
        char c = word[i];
        if (c=='$' || c=='(' || c=='`' || c=='"' || c=='\'' || c==';' || c=='&' || c=='=' || c=='{') {
            ret = strptr(word.elems + i + 1, word.n_elems - i - 1);
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True when the word names a shell, which is what makes handing it a fetch the
// same thing as running whatever the endpoint served.
static bool ShellNameQ(strptr word) {
    return word == "sh" || word == "bash" || word == "/bin/sh" || word == "/bin/bash";
}

// -----------------------------------------------------------------------------

// True when the word names a fetch.
static bool FetchWordQ(strptr word) {
    strptr name = BareWord(word);
    return name == "curl" || name == "wget";
}

// -----------------------------------------------------------------------------

// True when the word is a short option cluster carrying this letter, so that
// curl -k and curl -sSLk read as the same request.  Every character after the
// dash has to be a letter, which keeps an attached value such as -okernel.tgz
// from being read as a cluster that carries k.
static bool ShortFlagQ(strptr word, char flag) {
    bool ret = false;
    if (word.n_elems > 1 && word[0] == '-' && word[1] != '-') {
        bool alpha = true;
        bool found = false;
        for (int i = 1; i < word.n_elems; i++) {
            char c = word[i];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
                alpha = false;
            }
            if (c == flag) {
                found = true;
            }
        }
        ret = alpha && found;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// The command a pipeline segment runs, with a sudo or env prefix and any
// options or assignments ahead of it skipped, or empty when it runs nothing.
static strptr SegmentCmd(strptr segment) {
    strptr ret;
    ind_beg(algo::Word_curs,word,segment) {
        bool prefix = word == "sudo" || word == "env" || word == "command" || word == "exec";
        bool option = StartsWithQ(word,"-") || algo::FindStr(word,"=") >= 0;
        if (ch_N(ret) == 0 && !prefix && !option) {
            ret = word;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when the line fetches bytes over the network.  The name is matched as a
// whole word, because a substring search for curl answers yes to grpcurl.
static bool FetchQ(strptr line) {
    bool ret = false;
    ind_beg(algo::Word_curs,word,line) {
        if (FetchWordQ(word)) {
            ret = true;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when the line hands a fetch to a shell, so that what runs is whatever the
// endpoint served.  Read the line as a pipeline: a segment counts only when a
// fetch stands to its left and the segment's own command is a shell, which tells
// "| sudo -E bash" from "| sha256sum -c -".
static bool PipeToShellQ(strptr line) {
    bool ret = false;
    bool fetch = false;
    ind_beg(algo::Sep_curs,segment,line,'|') {
        if (fetch && ShellNameQ(SegmentCmd(segment))) {
            ret = true;
        }
        if (FetchQ(segment)) {
            fetch = true;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when the line switches off the check that decides whether the far end is
// who it claims to be.  Only the options standing after the fetch itself count,
// so another command's flags on the same line are left alone.
static bool UnverifiedTlsQ(strptr line) {
    bool ret = false;
    ind_beg(algo::Sep_curs,segment,line,'|') {
        bool fetch = false;
        ind_beg(algo::Word_curs,word,segment) {
            bool off = word == "--insecure" || word == "--no-check-certificate" || ShortFlagQ(word,'k');
            if (FetchWordQ(word)) {
                fetch = true;
            } else if (fetch && off) {
                ret = true;
            }
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when the line names a url that carries no version, so that what arrives
// depends on the day.  The word tested has to be the url itself, which keeps a
// sentence that merely uses the word latest out of it.
static bool LatestUrlQ(strptr line) {
    bool ret = false;
    ind_beg(algo::Word_curs,word,line) {
        if (algo::FindStr(word,"//") >= 0 && algo::FindStr(word,"latest",false) >= 0) {
            ret = true;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when the line runs git with this subcommand.  Both words are matched
// anywhere on the line, so that git -C <dir> clone is seen as the clone it is.
static bool GitWordQ(strptr line, strptr verb) {
    bool git = false;
    bool found = false;
    ind_beg(algo::Word_curs,word,line) {
        if (word == "git") {
            git = true;
        }
        if (word == verb) {
            found = true;
        }
    }ind_end;
    return git && found;
}

// -----------------------------------------------------------------------------

// True when the clone on this line already names the revision it wants, which
// -b and --branch do on the clone's own command line.
static bool ClonePinnedQ(strptr line) {
    bool ret = false;
    ind_beg(algo::Word_curs,word,line) {
        if (word == "--branch" || ShortFlagQ(word,'b')) {
            ret = true;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Regenerate bin/<package>-prereq for each open-source package, with ainst
// -prereq.  The script is checked in, because a developer who clones the package
// runs it and has no ainst.  A moved pin, a newly linked library, or a row added to
// dev.pkgextpkg changes what the script must say, so regenerating it here lets
// the checkclean gate report a stale script.  The test runs before file_header,
// which gives the script its copyright header.
void atf_ci::citest_prereq_gen() {
    command::ainst_proc ainst;
    ainst.cmd.prereq = true;
    ainst_ExecX(ainst);
}

// -----------------------------------------------------------------------------

// Check that each installation function is alone in the file named after its row,
// so a reader who knows the installation knows which file to open.  amc binds a
// row to a function by name wherever it is written, so the compiler does not hold
// the pairing.  The script ainst writes for every package, and its library form,
// must also parse: a step is shell text inside C++ strings, so a stray quote
// compiles and breaks the script of every package.
void atf_ci::citest_check_ainst() {
    command::src_ed_proc src;
    command::where_Alloc(src.cmd) << "name:ainst.extpkg_%";
    src.cmd.loc = true;
    src.proc.fstdout = "|";
    src_ed_Start(src);
    strptr prefix = "ainst::extpkg_";
    int n_err = 0;
    ind_beg(algo::FileLine_curs, line, src.proc.from_stdout) {
        strptr trimmed = Trimmed(line);
        strptr file = Pathcomp(trimmed, ":LL");
        strptr func = Pathcomp(trimmed, "(RL RR");
        if (StartsWithQ(func, prefix)) {
            strptr name = RestFrom(func, prefix.n_elems);
            tempstr expected = tempstr() << "cpp/ainst/" << name << ".cpp";
            if (file != expected) {
                prlog("atf_ci.badloc"
                      <<Keyval("pkg",name)
                      <<Keyval("actual",file)
                      <<Keyval("expected",expected));
                n_err++;
            }
        }
    }ind_end;
    algo_lib::ProcWait(src.proc);
    vrfy(src.proc.status == 0, tempstr()<<"atf_ci.src_ed_fail"
         <<Keyval("status",src.proc.status)
         <<Keyval("comment","src_ed could not list the package functions, so nothing was checked"));
    // Every package pins a release.  A missing dev.extpkgver row reads as version 0; the install
    // still works because each url carries its version, but a later rpm gets the wrong Version tag.
    ind_beg(atf_ci::_db_extpkg_curs,pkg,atf_ci::_db) {
        if (!atf_ci::ind_extpkgver_Find(pkg.extpkg)) {
            prlog("atf_ci.nopkgver"
                  <<Keyval("pkg",pkg.extpkg)
                  <<Keyval("comment","package pins no release; add an dev.extpkgver row"));
            n_err++;
        }
    }ind_end;
    ind_beg(algo::Word_curs, form, "-script -lib") {
        // ainst's own failure, or a script with nothing in it, fails the check
        // as surely as a script that does not parse
        int rc = SysCmd(tempstr() << "script=$(bin/ainst % " << form << ") && [ -n \"$script\" ] && bash -n <<<\"$script\"", FailokQ(true));
        if (rc != 0) {
            prlog("atf_ci.ainst_parse"
                  <<Keyval("form",form)
                  <<Keyval("comment","the generated script does not parse; bash -n names the line"));
            n_err++;
        }
    }ind_end;
    vrfy(n_err == 0, tempstr() << n_err << " package(s) misplaced or unpinned, or a script that does not parse");
}

// -----------------------------------------------------------------------------

// Report one defect found in an install script, and fail the citest.
static void ReportInstallScript(strptr inst, int lineno, strptr comment) {
    prlog("atf_ci.install_script"
          <<Keyval("inst",inst)
          <<Keyval("line",lineno)
          <<Keyval("comment",comment));
    algo_lib::_db.exit_code=1;
}

// -----------------------------------------------------------------------------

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
void atf_ci::citest_install_script() {
    command::ainst_proc ainst;
    ainst.cmd.script = true;
    ainst.proc.fstdout = "|";
    ainst_Start(ainst);
    tempstr inst("preamble");
    int clone_line = 0;
    ind_beg(algo::FileLine_curs,line,ainst.proc.from_stdout) {
        int lineno = ind_curs(line).i + 1;
        strptr trimmed = algo::Trimmed(line);
        if (StartsWithQ(trimmed,"inst_") && EndsWithQ(trimmed,"_stage() {")) {
            if (clone_line > 0) {
                ReportInstallScript(inst, clone_line, "git clone is not moved to a named revision");
            }
            // Pathcomp reads its expression in groups of three characters, so "_stage() {LL" is
            // four searches.  Both ends are known from the test above, so take what lies between.
            strptr body = algo::RestFrom(trimmed,5);
            inst = algo::qGetRegion(body,0,body.n_elems-10);
            clone_line = 0;
        }
        if (!StartsWithQ(trimmed,"#")) {
            bool moved = GitWordQ(line,"checkout") || GitWordQ(line,"reset");
            if (PipeToShellQ(line)) {
                ReportInstallScript(inst, lineno, "fetch piped into a shell");
            }
            if (UnverifiedTlsQ(line)) {
                ReportInstallScript(inst, lineno, "certificate verification disabled");
            }
            if (LatestUrlQ(line)) {
                ReportInstallScript(inst, lineno, "url names latest instead of a version");
            }
            if (GitWordQ(line,"clone")) {
                if (clone_line > 0) {
                    ReportInstallScript(inst, clone_line, "git clone is not moved to a named revision");
                }
                clone_line = moved || ClonePinnedQ(line) ? 0 : lineno;
            } else if (moved) {
                clone_line = 0;
            }
        }
    }ind_end;
    if (clone_line > 0) {
        ReportInstallScript(inst, clone_line, "git clone is not moved to a named revision");
    }
    algo_lib::ProcWait(ainst.proc);
    vrfy(ainst.proc.status == 0, tempstr()<<"atf_ci.ainst_fail"
         <<Keyval("status",ainst.proc.status)
         <<Keyval("comment","ainst could not produce the install script"));
}

// Check the command line of each recipe with acr_compl -check_batch, one process for
// all recipes, and report each failure naming the recipe.  acr_compl checks the tool
// and option names and leaves option values unchecked, so $ns and a placeholder pass
// as values; a command outside the schema (git, grep) passes unchecked.
// 1. Read the stages of each recipe (algo::GetShellStages), the commands it runs, each
//    <placeholder> first replaced by a word (algo::SubstPlaceholder), since a shell reads
//    a word that starts with < as a redirect.
// 2. Report as unread each stage whose first word opens with $, since its tool is
//    unknown.  Write an acr_compl.checkreq row, its id the recipe's row index,
//    for each command whose first word names an executable namespace.
// 3. Check that acr_compl prints no acr_compl.checkerr, which names an unknown tool
//    or an unknown option, and that it exits 0.
void atf_ci::citest_llrecipe() {
    cstring content;
    int nerr = 0;
    ind_beg(_db_llrecipe_curs, llrecipe, _db) {
        algo::StringAry stages;
        algo::GetShellStages(algo::SubstPlaceholder(llrecipe.cmd), stages);
        ind_beg(algo::StringAry_ary_curs, stage, stages) {
            strptr word = Pathcomp(stage, " LL");
            atf_ci::FNs *ns = ind_ns_Find(Pathcomp(word, "/RR"));
            bool unread = algo::StartsWithQ(word, "$") || algo::StartsWithQ(word, "\"$");
            if (unread) {
                prlog("atf_ci.llrecipe"
                      << Keyval("llrecipe", llrecipe.llrecipe)
                      << Keyval("cmd", llrecipe.cmd)
                      << Keyval("stage", stage)
                      << Keyval("comment", "the citest reads no tool in this command: write it so its first word names one"));
                nerr++;
            } else if (ns && ns->nstype == dmmeta_Nstype_exe) {
                content << "acr_compl.checkreq"
                        << Keyval("id", ind_curs(llrecipe).index)
                        << Keyval("line", stage)
                        << eol;
            }
        }ind_end;
    }ind_end;
    // the temp file is removed on every exit path, a throw included
    algo_lib::FTempfile tempfile;
    TempfileInitX(tempfile, "atf_ci.llrecipe");
    vrfy(SafeStringToFile(content, tempfile.filename),
         tempstr() << "atf_ci.tmpfile" << Keyval("path", tempfile.filename));
    command::acr_compl_proc proc;
    proc.cmd.check_batch = true;
    proc.proc.fstdin = tempfile.filename;
    proc.proc.fstdout = "|";
    acr_compl_Start(proc);
    ind_beg(algo::FileLine_curs, line, proc.proc.from_stdout) {
        algo::Tuple tup;
        if (algo::Tuple_ReadStrptrMaybe(tup, line) && tup.head.value == "acr_compl.checkerr") {
            u64 id = ~u64(0);
            (void)u64_ReadStrptrMaybe(id, attr_GetString(tup, "id"));
            atf_ci::FLlrecipe *llrecipe = llrecipe_Find(id);
            prlog("atf_ci.llrecipe"
                  << Keyval("llrecipe", llrecipe ? strptr(llrecipe->llrecipe) : strptr("?"))
                  << Keyval("cmd", llrecipe ? strptr(llrecipe->cmd) : strptr(""))
                  << Keyval("err", attr_GetString(tup, "err"))
                  << Keyval("comment", "acr_compl -check refuses the command line"));
            nerr++;
        } else if (ch_N(algo::Trimmed(line))) {
            prerr(line);
        }
    }ind_end;
    algo_lib::ProcWait(proc.proc);
    if (proc.proc.status != 0 && nerr == 0) {
        prlog("atf_ci.llrecipe"
              << Keyval("status", algo::DescribeWaitStatus(proc.proc.status))
              << Keyval("comment", "acr_compl -check_batch failed and checked no recipe"));
        nerr++;
    }
    if (nerr) {
        algo_lib::_db.exit_code = 1;
    }
}
