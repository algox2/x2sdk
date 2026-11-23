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
// Source: cpp/src_ed/iffy.cpp -- Check iffy function prototypes
//

#include "include/src_ed.h"

// -----------------------------------------------------------------------------

static void MarkIffy(src_ed::FFunc &func, int errline, strptr where, strptr error, strptr suggestion) {
    // allow disabling errors with 'ignore:XYZ' tag
    if (FindStr(func.precomment, tempstr()<<"ignore:"<<error)==-1) {
        tempstr comment;
        comment<<suggestion<<"; to ignore, add ignore:"<<error<<" anywhere in function comment";
        func.iffy = true;
        prlog(Location(func, errline)
              << Keyval("where",where)
              << Keyval("error",error)
              << Keyval("comment",comment));
    }
}

// -----------------------------------------------------------------------------

static bool ByValQ(strptr s) {
    return FindStr(s,"&")==-1 && FindStr(s,"*")==-1;
}

// -----------------------------------------------------------------------------

static void CheckArg(src_ed::FFunc &func, strptr arg) {
    if (ByValQ(arg)) {
        if (FindStr(arg,"cstring ")!=-1) {
            MarkIffy(func, 0, arg, "bigarg", "pass strptr instead");
        }
        if (FindStr(arg,"tempstr ")!=-1) {
            MarkIffy(func, 0, arg, "temparg", "pass strptr instead");
        }
        tempstr ctype(Trimmed(Pathcomp(arg," LL")));
        Replace(ctype,"::",".");
        src_ed::FCtypelen *ctypelen = src_ed::ind_ctypelen_Find(ctype);
        if (!ctypelen) {
            ctypelen = src_ed::ind_ctypelen_Find(tempstr()<<"algo."<<ctype);
        }
        if (ctypelen) {
            if (ctypelen->len >= 32) {
                MarkIffy(func, 0, arg, "bigarg"
                         ,tempstr()<<"arg is "<<ctypelen->len<<" bytes; pass by const reference");
            }
        } else if (ctype != "") {
            verblog("src_ed.badtype"
                    <<Keyval("location",Location(func,0))
                    <<Keyval("ctype",ctype)
                    <<Keyval("comment","unknown type"));
        }
    }
    if (FindStr(arg, "*&") != -1 || FindStr(arg, "* &") != -1) {
        MarkIffy(func, 0, arg, "ptr_byref", "don't pass pointers by reference, leads to dangling pointer bugs");
    }
}

// -----------------------------------------------------------------------------

static int LeadingWhitespace(strptr line) {
    return ch_N(line) - ch_N(TrimmedLeft(line));
}

// -----------------------------------------------------------------------------

static void CheckIndBegIndentation(src_ed::FFunc &func) {
    // Scan the function body for badly indented ind_beg/ind_end: a stack of ind_beg indentations,
    // where each ind_end must match its level.
    algo::U64Ary beg_stack;
    algo::U64Ary loc_stack;
    static algo_lib::Regx beg;
    static algo_lib::Regx end;
    static bool firsttime;
    // non-sql regx
    if (bool_Update(firsttime,true)) {
        (void)Regx_ReadDflt(beg,"\\s*ind_beg.*\\(.*"); // full
        (void)Regx_ReadDflt(end,"\\s*}\\s*ind_end.*"); // full
    }
    ind_beg(Line_curs,line,func.body) {
        if (Regx_Match(beg,line)) {
            ary_Alloc(beg_stack) = LeadingWhitespace(line);
            ary_Alloc(loc_stack) = ind_curs(line).i;
        } else if (Regx_Match(end,line)) {
            u32 offset = LeadingWhitespace(line);
            if (ary_N(beg_stack)==0) {
                MarkIffy(func, 0, "ind_end", "extra_ind_end", "No matching ind_beg");
                break;
            }
            u32 shouldbe = ary_qLast(beg_stack);
            u32 errline = ary_qLast(loc_stack);
            if (shouldbe != offset) {
                prlog(func.body);
                MarkIffy(func, errline, "ind_end", "unbalanced_ind_beg"
                         , tempstr()
                         <<"Indentation level of ind_end ("<<offset<<")"
                         <<" doesn't match that of preceding ind_beg ("<<shouldbe<<") "<<Keyval("func",func.func));
                break;
            }
            ary_RemoveLast(beg_stack);
            ary_RemoveLast(loc_stack);
        }
    }ind_end;
    // A non-empty beg_stack here is a syntax error the compiler reports.
}

// -----------------------------------------------------------------------------

// Check that each "gitfile:<path>" token in func.precomment names a dev.gitfile entry.  A
// value containing $ is skipped; 'ignore:bad_gitfile' opts out.
static void CheckGitfileRefs(src_ed::FFunc &func) {
    ind_beg(algo::Word_curs, tok, func.precomment) {
        if (StartsWithQ(tok, "gitfile:")) {
            strptr path = ch_RestFrom(tok, 8);
            if (path != "" && FindStr(path, "$") == -1
                && !src_ed::ind_gitfile_Find(path)) {
                MarkIffy(func, 0, path, "bad_gitfile", "no such file in dev.gitfile");
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Set FUNC.IFFY when the function is iffy; 'ignore:' annotations in its precomment disable checks.
void src_ed::ComputeIffy(src_ed::FFunc &func) {
    // The return type is what stands left of the first paren of the template-stripped line,
    // since a template parameter list can carry parens of its own.
    strptr retval = Pathcomp(src_ed::StripTemplate(func.func),"(LL");
    if (FindStr(retval, "cstring ") != -1 && ByValQ(retval)) {
        MarkIffy(func, 0, "retval", "bigret", "return tempstr instead");
    }
    strptr proto = Pathcomp(func.args,")RL");
    for (; proto != ""; proto=Pathcomp(proto,",LR")) {
        strptr arg=Pathcomp(proto,",LL");
        CheckArg(func,arg);
    }
    tempstr ns(GetFuncNs(func.func));
    tempstr need_ns(target_Get(*func.p_targsrc));
    if (ns != "" && ns != need_ns && ind_target_Find(ns)) {
        MarkIffy(func, 0, func.func, "funcns"
                 , (tempstr()<<"Expected namespace "<<need_ns));
    }
    CheckGitfileRefs(func);
    CheckIndBegIndentation(func);
}
