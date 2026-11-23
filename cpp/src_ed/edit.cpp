// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2018-2019 NYSE | Intercontinental Exchange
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
// Source: cpp/src_ed/edit.cpp -- Implementation of -e
//

#include "include/src_ed.h"

// -----------------------------------------------------------------------------

// Open the selected blocks, or the stubs -createmissing wrote, in the editor: write their
// locations to temp/src_ed.txt and run errlist on it.
void src_ed::Main_EditFunc() {
    cstring out;
    if (_db.editloc != "") {
        out << _db.editloc;
    } else {
        ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) if (gitfile.select) {
            ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) if (block.select) {
                out << src_ed::GetBlockLoc(block) << eol;
            }ind_end;
        }ind_end;
    }
    algo::CreateDirRecurse("temp");
    StringToFile(out, "temp/src_ed.txt");
    SysCmd("errlist cat temp/src_ed.txt");
}

// -----------------------------------------------------------------------------

// Return how many leading '_' words names A and B share.
static int SharedWordN(algo::strptr a, algo::strptr b) {
    int ret = 0;
    int i = 0;
    bool same = true;
    while (same && i < elems_N(a) && i < elems_N(b)) {
        same = a.elems[i] == b.elems[i];
        if (same && a.elems[i] == '_') {
            ret++;
        }
        i++;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True if TARGSRC is a hand-written file, the only kind a stub may go into.
static bool HandsrcQ(src_ed::FTargsrc &targsrc) {
    src_ed::FGitfile *gitfile = src_ed::ind_gitfile_Find(src_Get(targsrc));
    return gitfile && src_ed::GetOrigin(*gitfile) == "hand";
}

// -----------------------------------------------------------------------------

// Stub every user function amc declares and no source of a selected target (one with a
// selected block) defines, in the
// source of its target whose functions share the most leading name words; ties go to the
// group whose functions all continue with a word the name lacks, then to the most
// same-affix functions.  Only a hand source takes a stub, whatever -origin says (ParseTarget
// reads them all).  The stub goes at the end of the file's text, which -write saves.
void src_ed::Main_CreateMissing() {
    ind_beg(_db_target_curs,target,_db) if (target.select) {
        src_ed::ParseTarget(target);
    }ind_end;
    ind_beg(_db_cppsym_curs,cppsym,_db) if (cppsym.extrn) {
        src_ed::FCppsym *alias = ind_cppname_Find(cppname_Get(cppsym));
        src_ed::FTarget *target = ind_target_Find(Pathcomp(cppname_Get(cppsym),".LL"));
        // Only a target a selected file belongs to can say a function is missing; outside the
        // selection a scoped run would stub every unread definition.
        bool scanned = target && target->select;
        if (!zd_func_EmptyQ(cppsym)) {
            // instances exist
        } else if (alias && alias!=&cppsym) {
            // Another function with the same cpp name exists, and prototypes are not parsed, so
            // whether this one is missing is undecidable.
        } else if (!scanned) {
            // target out of scan scope -- can't tell whether it is missing
        } else {
            // step 1: determine prefix
            src_ed::FGenaffix *affix=FindAffix(cppname_Get(cppsym));
            // Pick the source whose functions share the most leading name words; a narrower group
            // (comptest_acr_compl_ for comptest_acr_X) ranks lower, then most same-affix functions wins.
            src_ed::FTargsrc *bestsrc=NULL;
            int best_nword = 0;
            bool best_narrow = false;
            algo::strptr name = Pathcomp(cppname_Get(cppsym),".LR");
            ind_beg(target_cd_targsrc_curs,targsrc,*target) if (HandsrcQ(targsrc)) {
                targsrc.counter=0;
                int nword = 0;
                int ngroup = 0;
                algo::strptr first;
                ind_beg(targsrc_zd_func_curs,func,targsrc) {
                    algo::strptr funcname = Pathcomp(func.name,".LR");
                    src_ed::FGenaffix *thisaffix=FindAffix(func.name);
                    if (thisaffix == affix) {
                        first = targsrc.counter ? first : funcname;
                        ngroup = targsrc.counter ? i32_Min(ngroup, SharedWordN(first, funcname)) : SharedWordN(funcname, funcname);
                        targsrc.counter++;
                    }
                    nword = i32_Max(nword, SharedWordN(name, funcname));
                }ind_end;
                bool narrow = targsrc.counter > 0 && ngroup > nword;
                bool better = !bestsrc || nword > best_nword
                    || (nword == best_nword && best_narrow && !narrow)
                    || (nword == best_nword && narrow == best_narrow && targsrc.counter > bestsrc->counter);
                if (better) {
                    bestsrc=&targsrc;
                    best_nword = nword;
                    best_narrow = narrow;
                }
            }ind_end;
            if (!bestsrc) {
                ind_beg(target_cd_targsrc_curs,targsrc,*target) if (!bestsrc && HandsrcQ(targsrc)) {
                    bestsrc=&targsrc;
                }ind_end;
            }
            // step 3: add the missing function to the end of the file
            src_ed::FGitfile *gitfile = bestsrc ? src_ed::ind_gitfile_Find(src_Get(*bestsrc)) : NULL;
            if (gitfile) {
                tempstr text = tempstr() << eol << Trimmed(SysEval(tempstr()<<"amc -showcomment:N -report:N "<<cppname_Get(cppsym),FailokQ(true)));
                Replace(text,";"," {\n}\n");
                _db.editloc << gitfile->gitfile<<":"<<algo::NLine(gitfile->text)+2<<":"<<eol;
                prlog("# adding "<<cppname_Get(cppsym)<<" to "<<gitfile->gitfile);
                prlog(text);
                src_ed::SetText(*gitfile, tempstr() << gitfile->text << text);
            }
        }
    }ind_end;
}
