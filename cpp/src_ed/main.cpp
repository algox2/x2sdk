// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2016-2019 NYSE | Intercontinental Exchange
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
// Target: src_ed (exe) -- Read, query, check and rewrite source files as blocks
// Exceptions: yes
// Source: cpp/src_ed/main.cpp -- Main file
//

#include "include/algo.h"
#include "include/src_ed.h"
#include "include/lib_git.h"

// -----------------------------------------------------------------------------

// Return LINE without its single-line C++ comment.
strptr src_ed::StripComment(strptr line) {
    algo::i32_Range r=substr_FindLast(line,"//");
    strptr ret = line;
    if (r.end > r.beg) {
        ret = Trimmed(FirstN(line,r.beg));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return LINE without a leading 'template<...>' parameter list, so the first-paren search
// for the function name skips parens inside it.  Angle brackets inside parens are ignored.
strptr src_ed::StripTemplate(strptr line) {
    strptr ret = line;
    if (StartsWithQ(line,"template") && (line.n_elems==8 || !algo_lib::IdentCharQ(line.elems[8]))) {
        int depth = 0;
        int parens = 0;
        int end = 0;
        for (int i = 0; i < line.n_elems && end == 0; i++) {
            if (line.elems[i] == '(') {
                parens++;
            } else if (line.elems[i] == ')') {
                parens--;
            } else if (parens == 0) {
                if (line.elems[i] == '<') {
                    depth++;
                } else if (line.elems[i] == '>') {
                    depth--;
                    if (depth == 0) {
                        end = i+1;
                    }
                }
            }
        }
        ret = TrimmedLeft(RestFrom(line,end));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Replace each CALL(...) in S, such as "XYZ(", with PREFIX and its argument, handling nested
// parens.  This expands the DFLTVAL and FUNCATTR macros in headers.
static tempstr RemoveAnnotation(strptr s, strptr call, strptr prefix) {
    tempstr ret(s);
    int i=0;
    while ((i=FindStr(ret,call))!=-1) {
        int parens=1;
        int start=i+call.n_elems, end;
        for (end =i+call.n_elems; end <ch_N(ret) && parens>0; end++) {
            if (ret.ch_elems[end]=='(') {
                parens++;
            } else if (ret.ch_elems[end]==')') {
                parens--;
            }
        }
        ret=tempstr()<<ch_FirstN(ret,i)<<prefix<<ch_GetRegion(ret,start,end-1-start)<<ch_RestFrom(ret,end);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the first line of FUNC's definition without the open curly, with DFLTVAL(x) as =x
// and FUNCATTR(x) as x, as headers want it.
tempstr src_ed::GetProto(src_ed::FFunc &func) {
    tempstr ret(Pathcomp(func.body,"\nLL{LL"));
    ret=RemoveAnnotation(ret,"DFLTVAL(","= ");
    ret=RemoveAnnotation(ret,"FUNCATTR(","");
    return ret;
}

// -----------------------------------------------------------------------------

// True when LINE has the shape of the first line of a function: it starts in column 0,
// holds a paren, and is no namespace, enum, struct, preprocessor line, comment, closing
// brace or declaration.  TRIMMEDLINE is LINE trimmed, without its // comment.  The pattern
// match runs last, since most lines fail a cheaper test first.
bool src_ed::FuncshapeQ(strptr line, strptr trimmedline) {
    return line.n_elems>0
        && !algo_lib::WhiteCharQ(line.elems[0])
        && trimmedline.n_elems>0
        && trimmedline.elems[0] != '}'
        && qLast(trimmedline)!= ';'
        && FindStr(line,"(") !=-1
        && !Regx_Match(src_ed::_db.ignore_funcstart,line);
}

// -----------------------------------------------------------------------------

// True when LINE starts a function: it has the shape (FuncshapeQ) and ends in {.  A first
// line with the shape and no { is a signature split over lines (check baddecl).
bool src_ed::FuncstartQ(strptr line, strptr trimmedline) {
    return trimmedline.n_elems>0 && qLast(trimmedline) == '{' && src_ed::FuncshapeQ(line,trimmedline);
}

// -----------------------------------------------------------------------------

// Return the namespace of the function on FUNCLINE (void *ns::blah(a, b) -> ns), after
// skipping a leading template parameter list.
tempstr src_ed::GetFuncNs(strptr funcline) {
    strptr funcname = src_ed::StripTemplate(funcline);
    strptr s = Pathcomp(funcname,"(LL RR"); // void *ns::blah
    algo::i32_Range r = substr_FindLast(s,"::"); // 8..10
    s = FirstN(s,r.beg);// void *ns
    int idx =s.n_elems;
    while (idx>0 && algo_lib::IdentCharQ(s[idx-1])) {
        idx--;
    }
    tempstr ret(RestFrom(s,idx));// ns
    return ret;
}

// -----------------------------------------------------------------------------

// Return the srcfile filter of the update-hdr tag in NSCOMMENT, the comment a marker line ends
// in, or `%` when none.  Read it from the tag that opens the section, not a quoted copy
// earlier in the line (src_ed.SectionOpen).
tempstr src_ed::Nsline_GetSrcfile(strptr nscomment) {
    tempstr ret("%");
    int idx = FindStr(nscomment,"// update-hdr");
    if (idx != -1) {
        Tuple tuple;
        (void)Tuple_ReadStrptrMaybe(tuple,RestFrom(nscomment,idx+3));
        ret=attr_GetString(tuple,"srcfile","%");
    }
    return ret;
}
// -----------------------------------------------------------------------------

// Calculate the affixes that look like generated code.  A function with such an affix gets no
// generated prototype, so a user function that amc stops generating fails to compile.  Each
// refused prototype leaves a comment in the include file.
void src_ed::CalcGenaffix() {
    ind_beg(_db_cppsym_curs,cppsym,_db) if (cppsym.extrn) {
        tempstr affix;
        strptr cppname = cppname_Get(cppsym);
        strptr acrkey = acrkey_Get(cppsym);
        strptr ns = Pathcomp(cppname,".LL");
        strptr table = Pathcomp(acrkey,":LL");
        tempstr table_affix = tempstr() << ns << "." << Pathcomp(table,".RR") << "_";
        if (table == "dmmeta.dispatch_msg") {
            // acrkey dmmeta.dispatch_msg:<ns>.In/<proto>.AuthMsg gives affix <ns>.In_
            affix << Pathcomp(acrkey,":LR/LL") << "_";
        } else if (table == "dmmeta.fstep" || table == "dmmeta.fbuf") {
            // acrkey dmmeta.fstep or dmmeta.fbuf with cppname ns.cd_intfmc_read_Step gives affix ns._Step
            affix << ns << "._" << Pathcomp(cppname,"_RR");
        } else if (StartsWithQ(cppname, table_affix)) {
            // A function named after the table that binds it, as a gstatic table binds one per row:
            // cppname ns.tuneparam_hugepages gives affix ns.tuneparam_.
            affix << table_affix;
        }
        if (affix != "") {
            src_ed::ind_genaffix_GetOrCreate(affix);
        }
    }ind_end;
    ind_beg(_db_genaffix_curs,genaffix,_db) {
        verblog("src_ed.genaffix"
                <<Keyval("genaffix",genaffix.genaffix));
    }ind_end;
}

// -----------------------------------------------------------------------------

src_ed::FGenaffix *src_ed::FindAffix(strptr cppname) {
    src_ed::FGenaffix *ret=NULL;
    int idx = 0;
    strptr ns=Pathcomp(cppname,".LL");
    strptr name=Pathcomp(cppname,".LR");
    while ((idx = FindFrom(name, "_", idx, true))!=-1) {
        ret=ind_genaffix_Find(tempstr()<<ns<<"."<<FirstN(strptr(name), idx+1)); // try prefix
        if (ret) {
            break;
        }
        ret=ind_genaffix_Find(tempstr()<<ns<<"."<<RestFrom(strptr(name), idx)); // try suffix
        if (ret) {
            break;
        }
        idx++;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the origin of GITFILE: extern under extern/, gen under a directory a dev.gendir
// row names, which a tool writes, and hand for every other file.
strptr src_ed::GetOrigin(src_ed::FGitfile &gitfile) {
    strptr path = gitfile.gitfile;
    strptr ret = "hand";
    if (StartsWithQ(path,"extern/")) {
        ret = "extern";
    } else if (lib_git::FindGendir(path)) {
        ret = "gen";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the license of GITFILE: the license of its target's namespace, or of its
// dev.scriptfile row, or NULL.
src_ed::FLicense *src_ed::GetLicense(src_ed::FGitfile &gitfile) {
    src_ed::FLicense *ret = NULL;
    src_ed::FNs *ns = gitfile.c_targsrc ? src_ed::ind_ns_Find(gitfile.c_targsrc->p_target->target) : NULL;
    if (ns) {
        ret = ns->p_license;
    } else if (gitfile.c_scriptfile) {
        ret = gitfile.c_scriptfile->p_license;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True when every -where condition on a field known before GITFILE is read holds: its path
// and target, and with -select:gitfile its ext, origin and license.  A file that fails one
// holds no block that meets -where, so the run never reads it.
static bool FileWhereQ(src_ed::FGitfile &gitfile) {
    algo::Tuple tuple;
    attr_Add(tuple, "gitfile", gitfile.gitfile);
    attr_Add(tuple, "target", gitfile.c_targsrc ? strptr(target_Get(*gitfile.c_targsrc)) : strptr());
    if (src_ed::_db.cmdline.select == command_src_ed_select_gitfile) {
        src_ed::FLicense *license = src_ed::GetLicense(gitfile);
        attr_Add(tuple, "ext", ext_Get(gitfile));
        attr_Add(tuple, "origin", src_ed::GetOrigin(gitfile));
        attr_Add(tuple, "license", license ? strptr(license->license) : strptr());
    }
    bool ret = true;
    ind_beg(src_ed::_db_where_curs,where,src_ed::_db) {
        algo::Attr *attr = attr_Find(tuple, where.field);
        ret = ret && (!attr || Regx_Match(where.regx, attr->value));
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Select the files whose path matches the positional pattern, whose origin -origin takes,
// and that may hold a block -where selects (FileWhereQ).
static void SelectGitfiles() {
    ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) {
        gitfile.select = Regx_Match(src_ed::_db.cmdline.gitfile, gitfile.gitfile)
            && Regx_Match(src_ed::_db.cmdline.origin, src_ed::GetOrigin(gitfile))
            && FileWhereQ(gitfile);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Select exactly the files that hold a dirty block, the files -write saved.
static void SelectDirtyGitfiles() {
    ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) {
        gitfile.select = false;
        ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
            gitfile.select = gitfile.select || block.dirty;
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Read the selected files as blocks, select blocks with -where, run the actions the command
// line names (-createmissing, -hdr, -proto, -check), and save or show what they changed.
// With -write, the selection becomes the dirty blocks, the blocks the actions wrote, so
// -write with no action selects none; the selected blocks then print.  An action without
// -write prints its diff and no blocks.  -e with an action that rewrites files implies
// -write, so the editor opens what is on disk.  An action that rewrites files runs only
// when every read succeeded, since a partial index writes wrong prototypes and stubs.
void src_ed::Main() {
    (void)Regx_ReadStrptrMaybe(src_ed::_db.ignore_funcstart, "(namespace|enum|struct|#|//|/*|*/)%");
    src_ed::LoadLicense();
    src_ed::CalcGenaffix();
    src_ed::ReadWhere();
    bool rewrite = src_ed::_db.cmdline.createmissing
        || src_ed::_db.cmdline.hdr
        || src_ed::_db.cmdline.copyright
        || src_ed::_db.cmdline.indent
        || src_ed::_db.cmdline.proto;
    bool action = rewrite || ch_N(src_ed::_db.cmdline.check.expr) > 0;
    src_ed::_db.cmdline.write = src_ed::_db.cmdline.write || (rewrite && src_ed::_db.cmdline.e);
    if (ch_N(src_ed::_db.cmdline.nextfile)) {
        src_ed::Main_Nextfile();
    } else {
        SelectGitfiles();
        src_ed::SelectBlocks();
        src_ed::_db.readok = algo_lib::_db.exit_code==0;
        bool readok = src_ed::_db.readok;
        if (src_ed::_db.cmdline.createmissing && readok) {
            src_ed::Main_CreateMissing();
        }
        if ((src_ed::_db.cmdline.hdr || src_ed::_db.cmdline.copyright || src_ed::_db.cmdline.indent) && readok) {
            src_ed::Main_Hdr();
        }
        if (src_ed::_db.cmdline.proto && readok) {
            src_ed::Main_Proto();
        }
        if (ch_N(src_ed::_db.cmdline.check.expr) > 0) {
            src_ed::Main_Check();
        }
        src_ed::SaveGitfiles();
        if (src_ed::_db.cmdline.write) {
            SelectDirtyGitfiles();
            src_ed::SelectDirtyBlocks();
        }
        if (src_ed::_db.cmdline.e) {
            src_ed::Main_EditFunc();
        } else if (src_ed::_db.cmdline.write || !action) {
            src_ed::Main_Print();
        }
    }
    if (src_ed::_db.cmdline.report) {
        prlog(src_ed::_db.report);
    }
}
