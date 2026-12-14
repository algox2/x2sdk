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
// Target: src_ed (exe) -- Read, query, check and rewrite source files as blocks
// Exceptions: yes
// Source: cpp/src_ed/check.cpp -- Checks that -check runs over the selected files
//
// Each check is a dev.srccheck row.  A check prints each finding with the location it
// names and counts it in the exit code; a check that finds nothing prints nothing.

#include "include/algo.h"
#include "include/src_ed.h"

// -----------------------------------------------------------------------------

// Check that the blocks of GITFILE tile its text: each starts where the one before ends,
// the first at 0 and the last at the end of the text.
static void CheckRoundtrip(src_ed::FGitfile &gitfile) {
    int pos = 0;
    ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
        if (block.beg != pos) {
            prerr(gitfile.gitfile<<":"<<block.line<<": src_ed.roundtrip"
                  <<Keyval("blocktype",block.srcblocktype)
                  <<Keyval("offset",pos)
                  <<Keyval("beg",block.beg)
                  <<Keyval("comment","block does not start where the one before ends"));
            algo_lib::_db.exit_code++;
        }
        pos = block.end;
    }ind_end;
    if (pos != ch_N(gitfile.text)) {
        prerr(gitfile.gitfile<<": src_ed.roundtrip"
              <<Keyval("offset",pos)
              <<Keyval("length",ch_N(gitfile.text))
              <<Keyval("comment","blocks end before the text does"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

// Check each selected function of GITFILE for an iffy signature (src_ed::ComputeIffy).
static void CheckIffy(src_ed::FGitfile &gitfile) {
    ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) if (block.select && block.c_func) {
        src_ed::ComputeIffy(*block.c_func);
        algo_lib::_db.exit_code += block.c_func->iffy;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Check that GITFILE holds no loosecomment block: a run of comment lines that a blank line
// separates from the code below, which a refactor leaves behind.  Delete the block, or
// attach it to the code it describes.
static void CheckLoosecomment(src_ed::FGitfile &gitfile) {
    ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
        if (block.srcblocktype == dev_Srcblocktype_srcblocktype_loosecomment) {
            prerr(gitfile.gitfile<<":"<<block.line<<": src_ed.loosecomment"
                  <<Keyval("text",algo::LimitLengthEllipsis(algo::Trimmed(algo::ch_GetRegion(gitfile.text,block.beg,block.end-block.beg)),100))
                  <<Keyval("comment","a comment that describes no code: delete it, or attach it to the line it describes"));
            src_ed::_db.report.n_loosecomment++;
            algo_lib::_db.exit_code++;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Check each line of GITFILE, a source the function index reads, for the shape of a
// function's first line without its {: a signature split over lines, which the index
// misses.
static void CheckBaddecl(src_ed::FGitfile &gitfile) {
    if (src_ed::FuncscanQ(gitfile)) {
        src_ed::SplitLines(gitfile.text);
        int n = src_ed::linebeg_N()-1;
        for (int k = 0; k < n; k++) {
            strptr line = src_ed::LineText(gitfile,k);
            strptr trimmedline = src_ed::StripComment(Trimmed(line));
            if (src_ed::FuncshapeQ(line,trimmedline) && !src_ed::FuncstartQ(line,trimmedline)) {
                prlog(gitfile.gitfile<<":"<<k+1<<": suspicious multi-line function declaration "<<trimmedline);
                src_ed::_db.report.n_baddecl++;
                algo_lib::_db.exit_code++;
            }
        }
    }
}

// -----------------------------------------------------------------------------

// Return the literal run every line matching EXPR must contain: the text after a leading .*
// up to the first operator, or empty.  A character made optional by a following ? or * is
// excluded.  A substring test on it lets a non-matching line skip the expression, so an
// expression that opens with an operator has no literal and runs on every line.
static tempstr GetExprLiteral(strptr expr) {
    tempstr ret;
    int i = StartsWithQ(expr, ".*") ? 2 : 0;
    bool done = false;
    for (; i < expr.n_elems && !done; i++) {
        char c = expr[i];
        if (strchr("[](){}.*+?|\\^$", c)) {
            if ((c == '?' || c == '*') && ch_N(ret) > 0) {
                ch_RemoveLast(ret);
            }
            done = true;
        } else {
            ret << c;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return a regx matching LIB and every target that links it, directly or through
// another library.  The targets come from dev.targdep (acr -check holds LIB to a
// dev.target row).
static tempstr LibTargetRegx(strptr lib) {
    ind_beg(src_ed::_db_targdep_curs,targdep,src_ed::_db) {
        (void)src_ed::ind_target_GetOrCreate(target_Get(targdep));
        (void)src_ed::ind_target_GetOrCreate(parent_Get(targdep));
    }ind_end;
    (void)src_ed::ind_target_GetOrCreate(lib);
    ind_beg(src_ed::_db_target_curs,target,src_ed::_db) {
        target.linked = target.target == lib;
    }ind_end;
    for (bool more = true; more;) {
        more = false;
        ind_beg(src_ed::_db_targdep_curs,targdep,src_ed::_db) {
            src_ed::FTarget *child = src_ed::ind_target_Find(target_Get(targdep));
            src_ed::FTarget *parent = src_ed::ind_target_Find(parent_Get(targdep));
            if (child && parent && parent->linked && !child->linked) {
                child->linked = true;
                more = true;
            }
        }ind_end;
    }
    tempstr ret("(");
    algo::ListSep ls("|");
    ind_beg(src_ed::_db_target_curs,target,src_ed::_db) if (target.linked) {
        ret << ls << target.target;
    }ind_end;
    ret << ")";
    return ret;
}

// -----------------------------------------------------------------------------

// Compile the dev.badline rules -badline selects.
static void PrepareBadline() {
    ind_beg(src_ed::_db_badline_curs,badline,src_ed::_db) {
        badline.select = Regx_Match(src_ed::_db.cmdline.badline,badline.badline);
        (void)Regx_ReadDflt(badline.regx, badline.expr);// full regx
        badline._literal = GetExprLiteral(badline.expr);
        (void)Regx_ReadSql(badline._gitfile_regx, badline.gitfile_regx, true);// full regx
        (void)Regx_ReadSql(badline._exempt_regx, badline.exempt_regx, true);// full regx
        if (badline.select && badline.lib != "") {
            (void)Regx_ReadDflt(badline._lib_regx, LibTargetRegx(badline.lib));// full regx
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Check every line of GITFILE against the selected badlines whose path regx takes it, whose
// exempt regx does not, and whose lib, when set, the file's target is or links, and print
// each hit.  A line carrying ignore:<badline> is no hit.
static void CheckBadline(src_ed::FGitfile &gitfile) {
    strptr target = gitfile.c_targsrc ? strptr(target_Get(*gitfile.c_targsrc)) : strptr();
    src_ed::c_badline_RemoveAll();
    ind_beg(src_ed::_db_badline_curs,badline,src_ed::_db) if (badline.select) {
        if (Regx_Match(badline._gitfile_regx,gitfile.gitfile)
            && !(badline.exempt_regx != "" && Regx_Match(badline._exempt_regx,gitfile.gitfile))
            && (badline.lib == "" || Regx_Match(badline._lib_regx,target))) {
            src_ed::c_badline_Insert(badline);
        }
    }ind_end;
    if (src_ed::c_badline_N() > 0) {
        ind_beg(algo::Line_curs, line, gitfile.text) {
            ind_beg(src_ed::_db_c_badline_curs,badline,src_ed::_db) {
                if ((ch_N(badline._literal) == 0 || FindStr(line, badline._literal) != -1)
                    && Regx_Match(badline.regx, line)
                    && FindStr(line, tempstr()<<"ignore:"<<badline.badline)==-1) {
                    tempstr loc = tempstr() << gitfile.gitfile<<":"<<ind_curs(line).i+1<<": ";
                    prlog(loc << line);
                    prlog("  "<<loc<<": src_ed.badline"
                          <<Keyval("badline",badline.badline)
                          <<Keyval("comment",tempstr()<<badline.comment));
                    algo_lib::_db.exit_code++;
                }
            }ind_end;
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Check that GITFILE, a C++ source, has a dev.targsrc row, which a target needs to build it.
static void CheckStraySrcfile(src_ed::FGitfile &gitfile) {
    if (ext_Get(gitfile) == "cpp" && !gitfile.c_targsrc) {
        prlog("src_ed.stray_srcfile"
              <<Keyval("fname",gitfile.gitfile)
              <<Keyval("comment","Source file not part of any target (not in targsrc table); delete it or add a targsrc row"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

// Check that GITFILE, a source of a target, is executable exactly when it opens with #!.  A
// #! source such as a Python or TypeScript tool is run and needs the bit; a C++ source is
// compiled and has none.  A source that starts with #! and lacks the bit passes.
static void CheckBadperms(src_ed::FGitfile &gitfile) {
    if (gitfile.c_targsrc && gitfile.parsed) {
        struct stat st;
        algo::ZeroBytes(st);
        (void)stat(Zeroterm(tempstr()<<gitfile.gitfile),&st);
        bool exe = (st.st_mode & 0111) != 0;
        if (exe && !StartsWithQ(gitfile.text,"#!")) {
            prerr("src_ed.badperms"
                  <<Keyval("gitfile",gitfile.gitfile)
                  <<Keyval("comment","a source file with no #! line should not be executable"));
            algo_lib::_db.exit_code++;
        }
    }
}

// -----------------------------------------------------------------------------

// Check that the #! line of GITFILE names /bin/sh or /usr/bin/env, which every host has.
// The shebang block also holds a coding comment on line 1, which has no #!.
static void CheckShebang(src_ed::FGitfile &gitfile) {
    src_ed::FBlock *first = src_ed::zd_block_First(gitfile);
    if (first && first->srcblocktype == dev_Srcblocktype_srcblocktype_shebang
        && StartsWithQ(src_ed::GetBlockText(*first),"#!")) {
        strptr interpreter = Pathcomp(src_ed::GetBlockText(*first),"\nLL!LR LL");
        if (interpreter != "/bin/sh" && interpreter != "/usr/bin/env") {
            prerr(gitfile.gitfile<<":1: src_ed.shebang"
                  <<Keyval("interpreter",interpreter)
                  <<Keyval("comment","non-portable interpreter; use /usr/bin/env"));
            algo_lib::_db.exit_code++;
        }
    }
}

// -----------------------------------------------------------------------------

// True when S holds only valid UTF-8 sequences.
static bool Utf8Q(strptr s) {
    bool ret = true;
    for (int i = 0; i < s.n_elems && ret; ) {
        int seq_len = u8(s[i]) < 0x80 ? 1 : algo::Utf8SeqLen(s, i);
        ret = seq_len > 0;
        i += seq_len;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Check that each line of GITFILE, a C++ source or header, holds valid UTF-8.
static void CheckEncoding(src_ed::FGitfile &gitfile) {
    strptr ext = GetFileExt(gitfile.gitfile);
    if (ext == ".cpp" || ext == ".cc" || ext == ".h") {
        ind_beg(algo::Line_curs, line, gitfile.text) {
            if (!Utf8Q(line)) {
                prerr(gitfile.gitfile <<":" << ind_curs(line).i+1 << ": src_ed.encoding"
                      <<Keyval("comment","invalid UTF-8 sequence"));
                algo_lib::_db.exit_code++;
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// True when a check whose dev.srccheck.origin is ORIGIN runs on GITFILE: a selected file
// holding a selected block, of an origin the check covers.
static bool CheckedQ(src_ed::FGitfile &gitfile, algo_lib::Regx &origin) {
    return gitfile.select && src_ed::SelectedQ(gitfile) && Regx_Match(origin, src_ed::GetOrigin(gitfile));
}

// -----------------------------------------------------------------------------

// Read every include site of the tree from abt -listincl into _db.include, once, and link
// each site to the tracked header it names.
static void ReadInclude() {
    if (src_ed::include_N() == 0) {
        command::abt abt;
        abt.target.expr = "%";
        abt.listincl =true;
        cstring retval(SysEval(abt_ToCmdline(abt),FailokQ(true),1024*1024*10,EchoQ(false)));
        ind_beg(Line_curs,line,retval) {
            src_ed::InsertStrptrMaybe(line);
        }ind_end;
        ind_beg(src_ed::_db_include_curs,include,src_ed::_db) if (!include.sys) {
            if (src_ed::FGitfile *hdrfile=src_ed::ind_gitfile_Find(filename_Get(include))) {
                zd_include_Insert(*hdrfile,include);
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Check that each include site in a file CheckedQ takes names a tracked header, or one
// under build/ (build/gitinfo.h, which abt writes and no checkout carries).
static void CheckUnversionedInclude(algo_lib::Regx &origin) {
    ind_beg(src_ed::_db_include_curs,include,src_ed::_db) if (!include.sys) {
        src_ed::FGitfile *srcfile = src_ed::ind_gitfile_Find(srcfile_Get(include));
        bool product = StartsWithQ(filename_Get(include),"build/");
        if (srcfile && CheckedQ(*srcfile,origin) && !product && !src_ed::ind_gitfile_Find(filename_Get(include))) {
            prlog("src_ed.unversioned_include"
                  <<Keyval("srcfile",srcfile_Get(include))
                  <<Keyval("hdrfile",filename_Get(include))
                  <<Keyval("comment","Header file not versioned"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Check that GITFILE, a tracked header, has an include site.
static void CheckStrayInclude(src_ed::FGitfile &gitfile) {
    if (ext_Get(gitfile) == "h" && zd_include_EmptyQ(gitfile)) {
        prlog("src_ed.stray_include"
              <<Keyval("fname",gitfile.gitfile)
              <<Keyval("comment","Include file is not included anywhere; delete it or include it"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

// Report each user function amc declares and no source defines (MissingQ), for each target
// with a file that the check takes (CheckedQ under ORIGIN).  The declaration compiles, and
// the first program that calls the function fails to link, perhaps in a tree an SDK package
// made.  src_ed -createmissing writes a stub.  A run where a source failed to read reports
// nothing, since every function of that source would read as missing.
static void CheckMissing(algo_lib::Regx &origin) {
    if (!src_ed::_db.readok) {
        prerr("src_ed.missing_skip"
              <<Keyval("comment","a source failed to read, so the check cannot tell a missing function; fix the read"));
        return;
    }
    ind_beg(src_ed::_db_target_curs,target,src_ed::_db) {
        target.n_checked = 0;
    }ind_end;
    ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) if (gitfile.c_targsrc && CheckedQ(gitfile,origin)) {
        gitfile.c_targsrc->p_target->n_checked++;
    }ind_end;
    ind_beg(src_ed::_db_target_curs,target,src_ed::_db) if (target.select && target.n_checked > 0) {
        src_ed::ParseTarget(target);
    }ind_end;
    ind_beg(src_ed::_db_cppsym_curs,cppsym,src_ed::_db) if (src_ed::MissingQ(cppsym)) {
        src_ed::FTarget *target = src_ed::ind_target_Find(Pathcomp(cppname_Get(cppsym),".LL"));
        if (target && target->n_checked > 0) {
            prerr("src_ed.missing"
                  <<Keyval("func",cppname_Get(cppsym))
                  <<Keyval("comment","amc declares the function and no source defines it; define it, or stub it with src_ed -createmissing"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Run the checks -check names, in dev.srccheck order, each over the files holding a selected
// block (as an action that rewrites a whole file picks its files) whose origin its
// dev.srccheck.origin takes.  A pattern that names no check is refused, since it would check
// nothing and pass.
void src_ed::Main_Check() {
    int nselect = 0;
    ind_beg(src_ed::_db_srccheck_curs,srccheck,src_ed::_db) {
        srccheck.select = Regx_Match(src_ed::_db.cmdline.check,srccheck.srccheck);
        nselect += srccheck.select;
    }ind_end;
    if (nselect == 0) {
        prerr("src_ed.bad_check"
              <<Keyval("check",src_ed::_db.cmdline.check.expr)
              <<Keyval("comment","the pattern names no check; acr dev.srccheck lists them"));
        algo_lib::_db.exit_code++;
    }
    ind_beg(src_ed::_db_srccheck_curs,srccheck,src_ed::_db) if (srccheck.select) {
        algo_lib::Regx origin;
        (void)Regx_ReadSql(origin, srccheck.origin, true);
        if (srccheck.srccheck == dev_Srccheck_srccheck_badline) {
            PrepareBadline();
        }
        if (srccheck.srccheck == dev_Srccheck_srccheck_stray_include
            || srccheck.srccheck == dev_Srccheck_srccheck_unversioned_include) {
            ReadInclude();
        }
        if (srccheck.srccheck == dev_Srccheck_srccheck_unversioned_include) {
            CheckUnversionedInclude(origin);
        }
        if (srccheck.srccheck == dev_Srccheck_srccheck_missing) {
            CheckMissing(origin);
        }
        ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) if (CheckedQ(gitfile,origin)) {
            if (srccheck.srccheck == dev_Srccheck_srccheck_roundtrip) {
                CheckRoundtrip(gitfile);
            } else if (srccheck.srccheck == dev_Srccheck_srccheck_badline) {
                CheckBadline(gitfile);
            } else if (srccheck.srccheck == dev_Srccheck_srccheck_stray_srcfile) {
                CheckStraySrcfile(gitfile);
            } else if (srccheck.srccheck == dev_Srccheck_srccheck_stray_include) {
                CheckStrayInclude(gitfile);
            } else if (srccheck.srccheck == dev_Srccheck_srccheck_badperms) {
                CheckBadperms(gitfile);
            } else if (srccheck.srccheck == dev_Srccheck_srccheck_shebang) {
                CheckShebang(gitfile);
            } else if (srccheck.srccheck == dev_Srccheck_srccheck_encoding) {
                CheckEncoding(gitfile);
            } else if (srccheck.srccheck == dev_Srccheck_srccheck_iffy) {
                CheckIffy(gitfile);
            } else if (srccheck.srccheck == dev_Srccheck_srccheck_baddecl) {
                CheckBaddecl(gitfile);
            } else if (srccheck.srccheck == dev_Srccheck_srccheck_loosecomment) {
                CheckLoosecomment(gitfile);
            }
        }ind_end;
    }ind_end;
}
