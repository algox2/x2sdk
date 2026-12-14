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
// Source: cpp/src_ed/scan.cpp -- Split a file into blocks
//
// A parsed file is a list of blocks, each a run of whole lines, in file order; joined, the
// blocks give back the file byte for byte (check roundtrip).  The header comes first
// (hdr.cpp).  In the body of a C++ source of a target, a function runs from the comment
// lines directly above its first line to the } in column 0 that ends it, and an update-hdr
// section from its namespace line to its closing brace (header.cpp).  A run of comment
// lines with a blank line after it describes no code: a loosecomment block.  Every other
// line is plaintext.

#include "include/src_ed.h"


// -----------------------------------------------------------------------------

// Is TEXT nothing but a run of NMIN or more copies of CH?
static bool CharRunQ(strptr text, char ch, int nmin) {
    bool ret = ch_N(text) >= nmin;
    for (int i = 0; i < ch_N(text); i++) {
        ret = ret && text[i] == ch;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Is TEXT a banner of 17 or more slashes, with spaces allowed?
static bool BannerQ(strptr text) {
    int nslash = 0;
    bool only = true;
    for (int i = 0; i < ch_N(text); i++) {
        char c = text[i];
        only = only && (c == '/' || algo_lib::WhiteCharQ(c));
        nslash += c == '/';
    }
    return only && nslash >= 17;
}

// -----------------------------------------------------------------------------

// Is LINE a divider between functions: a banner, or // and a run of 20 or more dashes?
static bool DividerQ(strptr line) {
    strptr text = Trimmed(line);
    bool banner = BannerQ(text);
    bool dashes = StartsWithQ(text,"//") && CharRunQ(Trimmed(RestFrom(text,2)),'-',20);
    return banner || dashes;
}

// -----------------------------------------------------------------------------

// Add LINE to PRECOMMENT, the comment of the next function of TARGSRC, or clear it at a
// divider, at a blank line, which ends a comment the next function does not own, and at a
// long line of code.
static void AccumPrecomment(src_ed::FTargsrc &targsrc, strptr line, cstring &precomment) {
    bool separator = DividerQ(line);
    bool comment = StartsWithQ(line,"//");
    bool clear = separator
        || line==""
        || (ch_N(line)>20 && !comment);

    if (comment && !separator) {
        precomment << TrimmedLeft(RestFrom(line,2)) << eol;
    }
    if (clear) {
        if (precomment != "" && zd_func_N(targsrc)>0) {
            verblog(src_ed::GetFileloc()<<"src_ed.drop_precomment"
                    <<Keyval("text",algo::LimitLengthEllipsis(precomment,200)));
        }
        precomment = "";// clear it
    }
}

// -----------------------------------------------------------------------------

// Return the function FUNCLINE starts, defined in TARGSRC under comment PRECOMMENT in
// BLOCK.  A second definition with the same first line adds to the first function.
static src_ed::FFunc *CreateFunc(src_ed::FTargsrc &targsrc, strptr funcline, strptr precomment, src_ed::FBlock &block) {
    src_ed::FFunc *func=src_ed::ind_func_Find(funcline);
    if (!func) {
        func=&src_ed::func_Alloc();
        func->func=funcline;
        // One stripped view serves every extraction, so args, C++ name and name key the
        // same function identically.  The " //<file>" suffix of statics follows the "(".
        strptr stripped = src_ed::StripTemplate(funcline);
        func->args=Pathcomp(stripped,"(LR");
        // Match the keyword as a whole token, since a substring would take gen_load_gstatic for static.
        func->isstatic = algo::ContainsIdentQ(funcline,"static");
        if (func->isstatic) {// make pkey of static function unique by including file name
            func->func <<" //"<<src_Get(targsrc);
        }
        func->isinline = algo::ContainsIdentQ(funcline,"inline");
        tempstr key(Pathcomp(stripped, "(LL RR*RR&RR"));
        Replace(key,"::",".");
        func->p_cppsym = src_ed::ind_cppname_Find(key);
        func->p_targsrc = &targsrc;
        func->p_block = &block;
        func->precomment = precomment;
        // amc opens every generated function with `// --- <key>`, the function's dmmeta.Func row.
        if (StartsWithQ(precomment, "--- ")) {
            func->genkey = Pathcomp(RestFrom(precomment, 4), "\nLL");
        }
        func->mystery = ch_N(func->precomment)<20 && !func->isstatic && !func->isinline;
        func->line = src_ed::_db.cur_line;
        // Compute the key-looking string ns.blah, taking ns from the target for a static function
        // whose definition has none.
        tempstr ns = src_ed::GetFuncNs(stripped);
        if (ns == "") {
            ns = func->p_targsrc->p_target->target;
        }
        func->name << ns << "." << Pathcomp(stripped,"(LL RR:RR");
        block.name = func->name;

        // function may fail to xref (and that's ok)
        bool xrefok=func_XrefMaybe(*func);
        if (!xrefok) {
            verblog(Location(*func,0)<<": src_ed can't parse declaration: "<<func->func<<" (failed to xref)");
        }
        if (func->p_cppsym) {
            zd_func_Insert(*func->p_cppsym,*func);
        }
        src_ed::_db.report.n_func++;
        src_ed::_db.report.n_static += func->isstatic;
        src_ed::_db.report.n_inline += func->isinline;
        src_ed::_db.report.n_mysteryfunc += func->mystery;
    }
    return func;
}

// -----------------------------------------------------------------------------

// Return line K of the file being parsed, GITFILE, from 0, without its line end.
strptr src_ed::LineText(src_ed::FGitfile &gitfile, int k) {
    int beg = src_ed::linebeg_qFind(k);
    strptr ret = ch_GetRegion(gitfile.text, beg, src_ed::linebeg_qFind(k+1) - beg);
    if (elems_N(ret) > 0 && ret[elems_N(ret)-1] == '\n') {
        ret.n_elems--;
    }
    if (elems_N(ret) > 0 && ret[elems_N(ret)-1] == '\r') {
        ret.n_elems--;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Fill _db.linebeg with the offset of each line of TEXT, then the length of TEXT.  A last
// line with no line end is a line.
void src_ed::SplitLines(strptr text) {
    src_ed::linebeg_RemoveAll();
    int i = 0;
    while (i < elems_N(text)) {
        src_ed::linebeg_Alloc() = i;
        const char *eol = (const char*)memchr(text.elems+i, '\n', elems_N(text)-i);
        i = eol ? int(eol-text.elems)+1 : elems_N(text);
    }
    src_ed::linebeg_Alloc() = elems_N(text);
}

// -----------------------------------------------------------------------------

// Add a block of type BLOCKTYPE to GITFILE, the file being parsed, holding its lines from
// FROM up to TO, numbered from 0, and return it, or NULL when the range is empty.
src_ed::FBlock *src_ed::AddBlock(src_ed::FGitfile &gitfile, strptr blocktype, int from, int to) {
    src_ed::FBlock *ret = NULL;
    if (from < to) {
        ret = &src_ed::block_Alloc();
        ret->p_gitfile = &gitfile;
        ret->srcblocktype = blocktype;
        ret->beg = src_ed::linebeg_qFind(from);
        ret->end = src_ed::linebeg_qFind(to);
        ret->line = from+1;
        (void)src_ed::block_XrefMaybe(*ret);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Extend BLOCK, of the file being parsed, to end before line TO, from 0.
static void SetBlockEnd(src_ed::FBlock &block, int to) {
    block.end = src_ed::linebeg_qFind(to);
}

// -----------------------------------------------------------------------------

// Return the first line of the function whose first line is K: the first of the comment
// lines directly above it, after line PEND.  A blank line ends the function's comment, so a
// comment above it stands apart (a loosecomment block).
static int FuncBlockBeg(src_ed::FGitfile &gitfile, int pend, int k) {
    int ret = k;
    while (ret > pend && StartsWithQ(Trimmed(src_ed::LineText(gitfile,ret-1)),"//")
           && !DividerQ(src_ed::LineText(gitfile,ret-1))) {
        ret--;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Is LINE of a body a comment line that can stand apart: a // line that is no divider?
static bool LooseLineQ(strptr line) {
    strptr text = Trimmed(line);
    return StartsWithQ(text,"//") && !DividerQ(text);
}

// -----------------------------------------------------------------------------

// Add the lines FROM to TO of GITFILE, which no function or section holds, as plaintext,
// except that each run of comment lines with a blank line, a divider or the end of the file
// after it becomes a loosecomment block: a comment that describes no code.  A comment run
// directly above a line of code describes that line, and stays plaintext.  Only a source
// whose functions go into blocks has loose comments.
static void AddPlainBlocks(src_ed::FGitfile &gitfile, int from, int to, bool loose) {
    int n = src_ed::linebeg_N()-1;
    int pend = from;
    int k = from;
    while (k < to) {
        int run = k;
        while (loose && run < to && LooseLineQ(src_ed::LineText(gitfile,run))) {
            run++;
        }
        strptr next = run < n ? src_ed::LineText(gitfile,run) : strptr();
        bool apart = run > k && (run >= n || !ch_N(Trimmed(next)) || DividerQ(next));
        if (apart) {
            src_ed::AddBlock(gitfile,dev_Srcblocktype_srcblocktype_plaintext,pend,k);
            src_ed::AddBlock(gitfile,dev_Srcblocktype_srcblocktype_loosecomment,k,run);
            pend = run;
        }
        k = run > k ? run : k+1;
    }
    src_ed::AddBlock(gitfile,dev_Srcblocktype_srcblocktype_plaintext,pend,to);
}

// -----------------------------------------------------------------------------

// True when the functions of GITFILE go into blocks: a .cpp or .inl.h source of a target.
// The suffix decides, since a basename may hold dots of its own (cpp/<tool>/a.b.cpp).
bool src_ed::FuncscanQ(src_ed::FGitfile &gitfile) {
    strptr base = Pathcomp(gitfile.gitfile,"/RR");
    return gitfile.c_targsrc && (EndsWithQ(base,".cpp") || EndsWithQ(base,".inl.h"));
}

// -----------------------------------------------------------------------------

// True when GITFILE can hold update-hdr sections: a source of a target that no tool
// writes (origin other than gen).
static bool SectscanQ(src_ed::FGitfile &gitfile) {
    return gitfile.c_targsrc && src_ed::GetOrigin(gitfile) != "gen";
}

// -----------------------------------------------------------------------------

// Split the body of GITFILE, from line FROM, into func, protosect, loosecomment and
// plaintext blocks.  A
// file that ends inside a function fails the run, since its index is incomplete.
static void ParseBody(src_ed::FGitfile &gitfile, int from) {
    int n = src_ed::linebeg_N()-1;
    bool funcscan = src_ed::FuncscanQ(gitfile);
    bool sectscan = SectscanQ(gitfile);
    src_ed::FSectscan &sect = src_ed::_db.sectscan;
    src_ed::BeginSectscan();
    cstring precomment;
    src_ed::FFunc *func = NULL;
    src_ed::FBlock *funcblock = NULL;
    src_ed::FBlock *sectblock = NULL;
    int pend = from;
    for (int k = from; k < n; k++) {
        strptr line = src_ed::LineText(gitfile,k);
        if (sectscan) {
            src_ed::ScanSectline(gitfile,line);
        }
        if (sectscan && sect.cutbefore && sectblock) {
            SetBlockEnd(*sectblock,k);
            pend = k;
            sectblock = NULL;
        }
        if (sectscan && sect.opened && !funcblock) {
            AddPlainBlocks(gitfile,pend,k,funcscan);
            sectblock = src_ed::AddBlock(gitfile,dev_Srcblocktype_srcblocktype_protosect,k,k+1);
            sectblock->name = sect.ns;
        }
        if (sectblock) {
            SetBlockEnd(*sectblock,k+1);
            pend = k+1;
        }
        if (funcscan && !sectblock) {
            strptr trimmedline=src_ed::StripComment(Trimmed(line));
            src_ed::SaveFileloc(*gitfile.c_targsrc,k+1);
            if (src_ed::FuncstartQ(line,trimmedline)) {
                int beg = funcblock ? k : FuncBlockBeg(gitfile,pend,k);
                AddPlainBlocks(gitfile,pend,beg,funcscan);
                funcblock = src_ed::AddBlock(gitfile,dev_Srcblocktype_srcblocktype_func,beg,k+1);
                func = CreateFunc(*gitfile.c_targsrc,trimmedline,precomment,*funcblock);
            } else if (!func) {
                AccumPrecomment(*gitfile.c_targsrc,line,precomment);
            }
            if (func) {
                src_ed::_db.report.n_line++;
                func->body << line << eol;
            }
            if (funcblock) {
                SetBlockEnd(*funcblock,k+1);
                pend = k+1;
            }
            if (ch_First(line,0)== '}') {
                func = NULL;
                funcblock = NULL;
                precomment = "";
            }
        }
        if (sectscan && sect.closed) {
            sectblock = NULL;
        }
    }
    if (sectscan) {
        src_ed::EndSectscan(gitfile);
    }
    if (func) {
        prerr("src_ed.unfinished_func"
              <<Keyval("file",gitfile.gitfile)
              <<Keyval("func",func->func)
              <<Keyval("comment","file ends inside a function body; scan is incomplete"));
        algo_lib::_db.exit_code++;
    }
    AddPlainBlocks(gitfile,pend,n,funcscan);
}

// -----------------------------------------------------------------------------

// True when PATH names a regular file; a tracked symlink (bin/src_ed) or directory has no text.
static bool RegularFileQ(strptr path) {
    StatStruct st;
    return lstat(Zeroterm(tempstr() << path), &st) == 0 && S_ISREG(st.st_mode);
}

// -----------------------------------------------------------------------------

// True when PATH names a directory entry of any kind, a dangling symlink included.
static bool EntryExistsQ(strptr path) {
    StatStruct st;
    return lstat(Zeroterm(tempstr() << path), &st) == 0;
}

// -----------------------------------------------------------------------------

// Read GITFILE, unless an action has rewritten its text, and split it into blocks.  A file
// that cannot be read fails the run and holds no block.  A file read with no text (an empty
// file, a symlink, a directory) holds one empty plaintext block, so every readable file
// holds a block, which -where can select and a check then reaches.
void src_ed::ParseGitfile(src_ed::FGitfile &gitfile) {
    if (!gitfile.parsed) {
        gitfile.parsed = true;
        bool readok = true;
        if (!gitfile.changed && RegularFileQ(gitfile.gitfile)) {
            algo_lib::MmapFile file;
            readok = MmapFile_Load(file,gitfile.gitfile);
            gitfile.text = file.text;
        } else if (!gitfile.changed && !EntryExistsQ(gitfile.gitfile)) {
            readok = false;
        }
        if (!readok) {
            algo::PrerrFileFail("src_ed.file_read",gitfile.gitfile,"source file could not be read");
            algo_lib::_db.exit_code++;
        }
        src_ed::SplitLines(gitfile.text);
        gitfile.cmtstring = src_ed::GetCmtString(gitfile.gitfile, linebeg_N() > 1 ? src_ed::LineText(gitfile,0) : strptr());
        int body = src_ed::ParseHeader(gitfile);
        ParseBody(gitfile,body);
        if (readok && src_ed::zd_block_EmptyQ(gitfile)) {
            src_ed::FBlock &block = src_ed::block_Alloc();
            block.p_gitfile = &gitfile;
            block.srcblocktype = dev_Srcblocktype_srcblocktype_plaintext;
            block.line = 1;
            (void)src_ed::block_XrefMaybe(block);
        }
    }
}

// -----------------------------------------------------------------------------

// Return the key of BLOCK in _db.ind_oldblock: its type and text.
static tempstr OldblockKey(src_ed::FBlock &block) {
    return tempstr() << block.srcblocktype << ":" << src_ed::GetBlockText(block);
}

// -----------------------------------------------------------------------------

// Replace the text of GITFILE with TEXT and split it into blocks again, deleting the old
// blocks and their functions.  A new block is dirty unless an old block of its type and
// text came unchanged from the file on disk, so a block stays dirty when a second action
// rewrites the file.  The new blocks of a selected file meet -where again, so the next
// action acts on what this one wrote.  Text equal to the old changes nothing.
void src_ed::SetText(src_ed::FGitfile &gitfile, strptr text) {
    if (text != strptr(gitfile.text)) {
        src_ed::oldblock_RemoveAll();
        ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
            src_ed::FOldblock &oldblock = src_ed::ind_oldblock_GetOrCreate(OldblockKey(block));
            oldblock.clean = oldblock.clean || !block.dirty;
        }ind_end;
        gitfile.text = text;
        gitfile.changed = true;
        while (src_ed::FBlock *block = src_ed::zd_block_First(gitfile)) {
            src_ed::block_Delete(*block);
        }
        gitfile.parsed = false;
        src_ed::ParseGitfile(gitfile);
        ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
            src_ed::FOldblock *oldblock = src_ed::ind_oldblock_Find(OldblockKey(block));
            block.dirty = !(oldblock && oldblock->clean);
        }ind_end;
        src_ed::oldblock_RemoveAll();
        if (gitfile.select) {
            src_ed::SelectGitfileBlocks(gitfile);
        }
    }
}

// -----------------------------------------------------------------------------

// Read every hand source of TARGET, and every source whose origin -origin takes, so that
// its function index is whole whatever files the command line selected.  The hand sources
// define the functions amc declares, which -proto lists and -createmissing looks for, so
// -origin never hides them.
void src_ed::ParseTarget(src_ed::FTarget &target) {
    ind_beg(src_ed::target_cd_targsrc_curs,targsrc,target) {
        src_ed::FGitfile *gitfile = src_ed::ind_gitfile_Find(src_Get(targsrc));
        strptr origin = gitfile ? src_ed::GetOrigin(*gitfile) : strptr();
        if (gitfile && (origin == "hand" || Regx_Match(src_ed::_db.cmdline.origin, origin))) {
            src_ed::ParseGitfile(*gitfile);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Save each file an action changed with -write; without it, print the change as a unified
// diff against the file on disk, from a copy under temp/src_ed/.  A failed write fails the
// run, since a silent one leaves the tree looking up to date, and leaves the file's blocks
// clean, so -write prints only blocks that reached the disk.
void src_ed::SaveGitfiles() {
    ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) if (gitfile.changed) {
        if (src_ed::_db.cmdline.write) {
            int nbefore = algo_lib::_db.stringtofile_nwrite;
            if (!algo::SaveFile(gitfile.text,gitfile.gitfile,"src_ed.file_write","source file could not be written")) {
                algo_lib::_db.exit_code++;
                ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
                    block.dirty = false;
                }ind_end;
            }
            src_ed::_db.report.n_filemod += algo_lib::_db.stringtofile_nwrite - nbefore;
        } else {
            tempstr copy = DirFileJoin("temp/src_ed",gitfile.gitfile);
            CreateDirRecurse(GetDirName(copy));
            StringToFile(gitfile.text,copy);
            // cpp.shell: diff has no command:: ctype; each path goes in quoted
            (void)SysCmd(tempstr()<<"diff -u "<<strptr_ToBash(gitfile.gitfile)<<" "<<strptr_ToBash(copy),FailokQ(true));
        }
    }ind_end;
}
