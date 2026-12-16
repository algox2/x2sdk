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
// Source: cpp/src_ed/list.cpp -- Select blocks with -where and print them
//

#include "include/src_ed.h"

// -----------------------------------------------------------------------------

static void PrintPrecomment(src_ed::FFunc &func, cstring &out) {
    ind_beg(Line_curs,line,func.precomment) {
        out << "// "<< line << eol;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the first line of FUNC's definition without namespace NS, with DFLTARG(xxx) as =xxx.
static tempstr FirstLineWithoutNs(src_ed::FFunc &func, strptr ns) {
    tempstr proto(GetProto(func)); // void ns::funcname(....)
    // Strip "ns::" left of the function's own paren, searching past any template parameter list.
    tempstr nsstr = tempstr() << ns << "::";
    strptr stripped = src_ed::StripTemplate(proto);
    int offset = ch_N(proto)-stripped.n_elems;
    int paren = offset+Find(stripped,'(');
    strptr left=FirstN(strptr(proto),paren);
    algo::i32_Range r=substr_FindLast(left,nsstr);
    return tempstr() << FirstN(strptr(proto),r.beg)
                     << algo::Trimmed(RestFrom(strptr(proto),r.end));
}

// -----------------------------------------------------------------------------

// Print function declaration for use in include
static void PrintGlobalProtos_Decl(src_ed::FFunc &func, cstring &out, strptr ns) {
    tempstr result;
    // space before previous function
    if (ch_N(func.precomment)) {
        result << eol;
    }
    PrintPrecomment(func,result);
    src_ed::FGenaffix *genaffix=src_ed::FindAffix(func.name);
    if (func.p_cppsym || genaffix) {
        // A user function matches, so print no prototype: amc generated it in include/gen/*.
        if (bool_Update(src_ed::_db.printed_user_impl_notice, true)) {
            // avoid several of these notices in a row -- looks bad
            result << "//     (user-implemented function, prototype is in amc-generated header)\n";
        }
        if (genaffix && !func.p_cppsym) {
            result << "// matches known generated affix "<<genaffix->genaffix<<eol;
        }
        result << "// "; // comment out subsequent prototype
    } else {
        src_ed::_db.printed_user_impl_notice = false;
    }
    result << FirstLineWithoutNs(func,ns)<< ";";
    if (func.p_cppsym && acrkey_Get(*func.p_cppsym) != "") {
        result << " // "<<acrkey_Get(*func.p_cppsym);
    }
    result << eol;
    // see define.h for meaning of this
    Replace(result,"NOTHROW","__attribute__((nothrow))");
    Replace(result,"NORETURN","__attribute__((noreturn))");
    out << result;
}

// -----------------------------------------------------------------------------

static tempstr DemarcatedComment(strptr comment) {
    tempstr ret;
    if (ch_N(comment)) {
        ret << " -- " << comment;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Collect the global function prototypes of TARGET with namespace NS into OUT.
void src_ed::PrintGlobalProtos(src_ed::FTarget &target, strptr ns, strptr srcfilter, cstring &out) {
    algo_lib::Regx regx;
    verblog("src_ed.print_global_protos"
            <<Keyval("target",target.target)
            <<Keyval("ns",ns)
            <<Keyval("srcfilter",srcfilter));
    (void)Regx_ReadStrptrMaybe(regx,srcfilter);
    out <<
        "    // Dear human:\n"
        "    //     Text from here to the closing curly brace was produced by scanning\n"
        "    //     source files. Editing this text is futile.\n"
        "    //     To refresh the contents of this section, run 'update-hdr'.\n"
        "    //     To convert this section to a hand-written section, remove the word"
        " 'update-hdr' from namespace line.\n";
    ind_beg(src_ed::target_cd_targsrc_curs,targsrc,target) {
        src_ed::_db.printed_user_impl_notice = false;// reset warning indicator
        if (Regx_Match(regx,src_Get(targsrc))) {
            tempstr funcs;
            ind_beg(src_ed::targsrc_zd_func_curs,func,targsrc) {
                if (!func.isstatic && src_ed::GetFuncNs(func.func) == ns) {
                    func.p_written_to = &targsrc; // save it
                    PrintGlobalProtos_Decl(func,funcs,ns);
                }
            }ind_end;
            if (ch_N(funcs)) {
                out << "" << eol;
                out << "    // -------------------------------------------------------------------" << eol
                    << "    // "<<src_Get(targsrc) << DemarcatedComment(targsrc.comment) << eol
                    << "    //"<<eol;
                algo::InsertIndent(out,funcs,1);
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the text of BLOCK.
strptr src_ed::GetBlockText(src_ed::FBlock &block) {
    return ch_GetRegion(block.p_gitfile->text, block.beg, block.end - block.beg);
}

// -----------------------------------------------------------------------------

// Return the first line of FUNC as its file spells it, without the file name that keys a
// static function.
static strptr FuncFirstline(src_ed::FFunc &func) {
    return Pathcomp(func.body,"\nLL");
}

// -----------------------------------------------------------------------------

// Return the lines of func BLOCK down to the first line of its function: the comment and
// the signature as the file spells them.
static tempstr FuncHead(src_ed::FBlock &block) {
    tempstr ret;
    strptr text = src_ed::GetBlockText(block);
    int nline = block.c_func->line - block.line + 1;
    ind_beg(algo::Line_curs,line,text) {
        if (ind_curs(line).i < nline) {
            ret << line << eol;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return the text of srccomment BLOCK without the comment string.
static tempstr SrccommentText(src_ed::FBlock &block) {
    tempstr ret;
    strptr text = src_ed::GetBlockText(block);
    ind_beg(algo::Line_curs,line,text) {
        ret << src_ed::CommentText(*block.p_gitfile,line) << eol;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Name attr N of TUPLE NAME, empty its value and step N, reusing the attr TUPLE holds there
// so that a tuple refilled block after block keeps its storage.  Return the value to fill
// when BLOCK is given and something reads field N (_db.blockread), else NULL.
static algo::cstring *NextBlockAttr(algo::Tuple &tuple, int &n, strptr name, src_ed::FBlock *block) {
    algo::Attr &attr = n < attrs_N(tuple) ? attrs_qFind(tuple,n) : attrs_Alloc(tuple);
    if (attr.name != name) {
        attr.name = name;
    }
    ch_RemoveAll(attr.value);
    bool read = block && (src_ed::_db.blockread >> n & 1);
    n++;
    return read ? &attr.value : NULL;
}

// -----------------------------------------------------------------------------

// Fill TUPLE with BLOCK as -where and -field read it: the fields of dev.Srcblock in the
// order dev::Srcblock_Print prints them, with gitfile and line, the parts of the key, after
// the key.  A field nothing reads (_db.blockread) is left empty, and with BLOCK NULL every
// field is, which gives ReadWhere the field names.  The tuple is built field by field,
// since printing a dev::Srcblock and parsing it back made most of a -where's time.
static void FillBlockTuple(src_ed::FBlock *block, algo::Tuple &tuple) {
    src_ed::FGitfile *gitfile = block ? block->p_gitfile : NULL;
    src_ed::FFunc *func = block ? block->c_func : NULL;
    int n = 0;
    tuple.head.name = "";
    tuple.head.value = dmmeta_Ssimfile_ssimfile_dev_srcblock;
    if (algo::cstring *value = NextBlockAttr(tuple, n, "srcblock", block)) {
        *value << dev::Srcblock_Concat_gitfile_line(gitfile->gitfile, block->line);
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "gitfile", block)) {
        *value << gitfile->gitfile;
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "line", block)) {
        *value << block->line;
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "protoline", block)) {
        *value << (func ? func->line : 0);
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "srcblocktype", block)) {
        *value << block->srcblocktype;
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "name", block)) {
        *value << block->name;
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "target", block)) {
        *value << (gitfile->c_targsrc ? strptr(target_Get(*gitfile->c_targsrc)) : strptr());
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "proto", block)) {
        *value << (func ? FuncFirstline(*func) : strptr());
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "args", block)) {
        *value << (func ? strptr(func->args) : strptr());
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "isstatic", block)) {
        *value << (func && func->isstatic);
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "isinline", block)) {
        *value << (func && func->isinline);
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "acrkey", block)) {
        *value << (func && func->p_cppsym ? strptr(acrkey_Get(*func->p_cppsym)) : strptr());
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "genkey", block)) {
        *value << (func ? strptr(func->genkey) : strptr());
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "comment", block)) {
        if (block->srcblocktype == dev_Srcblocktype_srcblocktype_srccomment) {
            *value << SrccommentText(*block);
        } else if (func) {
            *value << func->precomment;
        }
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "head", block)) {
        *value << (func ? FuncHead(*block) : tempstr());
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "body", block)) {
        *value << (func ? strptr(func->body) : strptr());
    }
    if (algo::cstring *value = NextBlockAttr(tuple, n, "text", block)) {
        *value << src_ed::GetBlockText(*block);
    }
    while (attrs_N(tuple) > n) {
        attrs_RemoveLast(tuple);
    }
}

// -----------------------------------------------------------------------------

// Fill TUPLE with BLOCK as -where and -field read it (FillBlockTuple).
void src_ed::GetBlockTuple(src_ed::FBlock &block, algo::Tuple &tuple) {
    FillBlockTuple(&block,tuple);
}

// -----------------------------------------------------------------------------

// Return the bytes of the double-quoted literal at the start of TEXT, both quotes counted,
// or the rest of TEXT when the line ends first.  The literal ends on its line: a comment
// opener inside it opens nothing, and a literal running on to the next line is not followed.
static int QuotedN(strptr text) {
    int i = 1;
    while (i < elems_N(text) && text.elems[i] != '"') {
        i += text.elems[i]=='\\' ? 2 : 1;
    }
    return i < elems_N(text) ? i+1 : elems_N(text);
}

// -----------------------------------------------------------------------------

// Scan LINE of a file whose line comment opens with CMTSTRING and whose block comment
// runs from CMTBEG to CMTEND, and set CODE when a byte of it that is no whitespace lies
// outside every comment.  INCOMMENT carries an open block comment from line to line.
// A marker is tested only where its first byte stands, since a test per byte of every
// file makes this scan most of src_ed -select:gitfile's time.
static void ScanCommentLine(strptr line, strptr cmtstring, strptr cmtbeg, strptr cmtend, bool &incomment, bool &code) {
    code = false;
    int i = 0;
    while (i < elems_N(line)) {
        strptr rest = RestFrom(line,i);
        char c = line.elems[i];
        int step = 1;
        if (incomment) {
            incomment = !(ch_N(cmtend) > 0 && c == cmtend.elems[0] && StartsWithQ(rest,cmtend));
            step = incomment ? 1 : ch_N(cmtend);
        } else if (ch_N(cmtstring) > 0 && c == cmtstring.elems[0] && StartsWithQ(rest,cmtstring)) {
            step = elems_N(rest);// rest of the line is a comment
        } else if (ch_N(cmtbeg) > 0 && c == cmtbeg.elems[0] && StartsWithQ(rest,cmtbeg)) {
            incomment = true;
            step = ch_N(cmtbeg);
        } else if (!algo_lib::WhiteCharQ(c)) {
            code = true;
            step = c=='"' ? QuotedN(rest) : 1;
        }
        i += step;
    }
}

// -----------------------------------------------------------------------------

// Fill nline, ncode, ncomment, nblank and ngen of REC with the lines of the counted blocks
// of GITFILE, each line counted once, so the four sum to nline.  A line is gen when REC's
// origin is gen or the line lies in a protosect block (an update-hdr section); else blank
// when it holds only whitespace; else comment when every other byte lies in a comment
// (dev.ext of the file's extension names the block comment, gitfile.cmtstring the line
// comment); else code.  The blocks are walked beside the lines, since joined they give
// back the file; a line of an uncounted block is still scanned, since a block comment
// may open there.
static void CountLines(src_ed::FGitfile &gitfile, src_ed::Gitfile &rec) {
    src_ed::FExt *ext = src_ed::ind_ext_Find(ext_Get(gitfile));
    strptr cmtbeg = ext ? strptr(ext->cmtbeg) : strptr();
    strptr cmtend = ext ? strptr(ext->cmtend) : strptr();
    bool genfile = rec.origin == "gen";
    bool incomment = false;
    src_ed::FBlock *block = src_ed::zd_block_First(gitfile);
    strptr text = gitfile.text;
    int beg = 0;
    while (beg < elems_N(text)) {
        const char *eol = (const char*)memchr(text.elems+beg, '\n', elems_N(text)-beg);
        int end = eol ? int(eol-text.elems)+1 : elems_N(text);
        strptr line = TrimmedRight(ch_GetRegion(text, beg, end-beg));
        while (block && block->end <= beg && src_ed::gitfile_zd_block_Next(*block)) {
            block = src_ed::gitfile_zd_block_Next(*block);
        }
        bool gen = genfile || (block && block->srcblocktype == dev_Srcblocktype_srcblocktype_protosect);
        bool code = false;
        if (!genfile) {// every line of a gen file is gen, whatever its bytes
            ScanCommentLine(line, gitfile.cmtstring, cmtbeg, cmtend, incomment, code);
        }
        bool blank = ch_N(Trimmed(line)) == 0;
        bool counted = !block || block->counted;
        rec.nline += counted;
        rec.ngen += counted && gen;
        rec.nblank += counted && !gen && blank;
        rec.ncomment += counted && !gen && !blank && !code;
        rec.ncode += counted && !gen && code;
        beg = end;
    }
}

// -----------------------------------------------------------------------------

// True when BLOCK meets every block condition (FWhere.block), each read from the block
// tuple, which is built into TUPLE, scratch the caller reuses, only when such a condition exists.
static bool BlockWhereQ(src_ed::FBlock &block, algo::Tuple &tuple) {
    bool read = false;
    bool ret = true;
    ind_beg(src_ed::_db_where_curs,where,src_ed::_db) if (ret && where.block) {
        if (!read) {
            src_ed::GetBlockTuple(block,tuple);
            read = true;
        }
        ret = Regx_Match(where.regx, attr_GetString(tuple, where.field));
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Fill TUPLE with GITFILE as src_ed prints it: its counts cover the blocks that meet every
// block condition, which this marks counted.
void src_ed::GetGitfileTuple(src_ed::FGitfile &gitfile, algo::Tuple &tuple) {
    src_ed::Gitfile rec;
    rec.gitfile = gitfile.gitfile;
    rec.ext = ext_Get(gitfile);
    rec.origin = src_ed::GetOrigin(gitfile);
    rec.target = gitfile.c_targsrc ? strptr(target_Get(*gitfile.c_targsrc)) : strptr();
    src_ed::FLicense *license = src_ed::GetLicense(gitfile);
    rec.license = license ? strptr(license->license) : strptr();
    algo::Tuple blocktuple;
    ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
        block.counted = BlockWhereQ(block,blocktuple);
        rec.nblock += block.counted;
        rec.nfunc += block.counted && block.srcblocktype == dev_Srcblocktype_srcblocktype_func;
        rec.nfunc_nocmt += block.counted && block.c_func && block.c_func->precomment == "";
    }ind_end;
    CountLines(gitfile,rec);
    tuple = algo::Tuple();
    (void)algo::Tuple_ReadStrptrMaybe(tuple, tempstr() << rec);
}

// -----------------------------------------------------------------------------

// True when TUPLE meets every -where condition but the block conditions, which pick the
// blocks a file's counts cover; a field TUPLE lacks reads as empty.
bool src_ed::WhereQ(algo::Tuple &tuple) {
    bool ret = true;
    ind_beg(src_ed::_db_where_curs,where,src_ed::_db) if (!where.block) {
        ret = ret && Regx_Match(where.regx, attr_GetString(tuple, where.field));
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when GITFILE.tuple, the file as -select:gitfile prints it, meets -where and the
// file holds a counted block: a file whose blocks all fail the block conditions has
// nothing to count.  Every readable file holds a block, so with no block condition the
// tuple alone decides.
static bool GitfileWhereQ(src_ed::FGitfile &gitfile) {
    bool counted = false;
    ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
        counted = counted || block.counted;
    }ind_end;
    return counted && src_ed::WhereQ(gitfile.tuple);
}

// -----------------------------------------------------------------------------

// True when field NAME copies code, and the default output leaves it out.
static bool BigfieldQ(strptr name) {
    return name == "body" || name == "text" || name == "head";
}

// -----------------------------------------------------------------------------

// Print TUPLE.  With -field, print the fields it selects, in _db.printfield order; else
// every field DFLT, the printed tuple of an empty record, holds and whose value differs from
// the value there, except the fields that copy code.  DFLT lacks the fields the key holds.
static void PrintTuple(algo::Tuple &tuple, algo::Tuple &dflt) {
    algo::Tuple out;
    out.head = tuple.head;
    if (field_N(src_ed::_db.cmdline) > 0) {
        ind_beg(algo::StringAry_ary_curs,field,src_ed::_db.printfield) {
            if (algo::Attr *attr = attr_Find(tuple,field)) {
                attrs_Alloc(out) = *attr;
            }
        }ind_end;
    } else {
        ind_beg(algo::Tuple_attrs_curs,attr,tuple) {
            if (!BigfieldQ(attr.name) && attr_Find(dflt,attr.name)
                && attr.value != attr_GetString(dflt,attr.name)) {
                attrs_Alloc(out) = attr;
            }
        }ind_end;
    }
    prlog(out);
}

// -----------------------------------------------------------------------------

// Return the location of BLOCK as <file>:<line>: <first line>, the line of a function being
// its first line, below its comment.
tempstr src_ed::GetBlockLoc(src_ed::FBlock &block) {
    tempstr ret;
    if (src_ed::FFunc *func = block.c_func) {
        ret << block.p_gitfile->gitfile << ":" << func->line << ": " << FuncFirstline(*func);
    } else {
        ret << block.p_gitfile->gitfile << ":" << block.line << ": " << Pathcomp(src_ed::GetBlockText(block),"\nLL");
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Read GITFILE and mark its blocks that meet -where, and the target the file is a source
// of.  With -select:gitfile, a block is selected when it is counted (it meets the block
// conditions) and the tuple of its file, kept in gitfile.tuple for Main_Print, meets the
// rest of -where.  SetText calls this on the blocks it makes,
// so an action sees the selection and the tuple of the text an earlier action wrote.
void src_ed::SelectGitfileBlocks(src_ed::FGitfile &gitfile) {
    algo::Tuple tuple;
    src_ed::ParseGitfile(gitfile);
    bool filesel = false;
    if (src_ed::_db.cmdline.select == command_src_ed_select_gitfile) {
        src_ed::GetGitfileTuple(gitfile,gitfile.tuple);
        filesel = GitfileWhereQ(gitfile);
    }
    ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
        if (src_ed::_db.cmdline.select == command_src_ed_select_gitfile) {
            block.select = filesel && block.counted;
        } else {
            src_ed::GetBlockTuple(block,tuple);
            block.select = src_ed::WhereQ(tuple);
        }
        if (block.select && gitfile.c_targsrc) {
            gitfile.c_targsrc->p_target->select = true;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Mark the blocks of every selected file that meet -where (SelectGitfileBlocks).
void src_ed::SelectBlocks() {
    ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) if (gitfile.select) {
        src_ed::SelectGitfileBlocks(gitfile);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Select exactly the dirty blocks: the blocks an action wrote, which -write saved.
void src_ed::SelectDirtyBlocks() {
    ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) {
        ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
            block.select = block.dirty;
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Print the selected blocks, or with -select:gitfile the selected files: as tuples, as
// locations (-loc), or as text (-text): the block's text, or with -field the value of each
// named field, as it is.
void src_ed::Main_Print() {
    algo::Tuple tuple;
    algo::Tuple dflt;
    if (src_ed::_db.cmdline.select == command_src_ed_select_gitfile) {
        (void)algo::Tuple_ReadStrptrMaybe(dflt, tempstr() << src_ed::Gitfile());
    } else {
        (void)algo::Tuple_ReadStrptrMaybe(dflt, tempstr() << dev::Srcblock());
    }
    ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) if (gitfile.select) {
        if (src_ed::_db.cmdline.select == command_src_ed_select_gitfile) {
            if (attrs_N(gitfile.tuple) == 0) {// a file -write selected that -where never read
                src_ed::GetGitfileTuple(gitfile,gitfile.tuple);
            }
            if (GitfileWhereQ(gitfile)) {
                PrintTuple(gitfile.tuple,dflt);
            }
        } else {
            ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) if (block.select) {
                if (src_ed::_db.cmdline.loc) {
                    prlog(src_ed::GetBlockLoc(block));
                } else if (src_ed::_db.cmdline.text && field_N(src_ed::_db.cmdline) == 0) {
                    prlog_(src_ed::GetBlockText(block));
                } else if (src_ed::_db.cmdline.text) {
                    src_ed::GetBlockTuple(block,tuple);
                    ind_beg(algo::StringAry_ary_curs,field,src_ed::_db.printfield) {
                        strptr value = attr_GetString(tuple,field);
                        prlog_(value);
                        if (ch_N(value) && value[ch_N(value)-1] != '\n') {
                            prlog("");
                        }
                    }ind_end;
                } else {
                    src_ed::GetBlockTuple(block,tuple);
                    PrintTuple(tuple,dflt);
                }
            }ind_end;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// True when _db.printfield holds field NAME.  The list holds the few fields of one tuple.
static bool PrintfieldQ(strptr name) {
    bool ret = false;
    ind_beg(algo::StringAry_ary_curs,field,src_ed::_db.printfield) {
        ret = ret || field == name;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Refuse when FillBlockTuple, which sets each field of dev.Srcblock by name, lacks a field
// dev::Srcblock_Print prints or orders the fields otherwise, or when _db.blockread holds
// too few bits for them: BLOCKFIELDS is its tuple.
static void CheckBlockFields(algo::Tuple &blockfields) {
    algo::Tuple printed;
    (void)algo::Tuple_ReadStrptrMaybe(printed, tempstr() << dev::Srcblock());
    tempstr printednames;
    tempstr names;
    ind_beg(algo::Tuple_attrs_curs,attr,printed) {
        printednames << " " << attr.name;
    }ind_end;
    ind_beg(algo::Tuple_attrs_curs,attr,blockfields) if (attr.name != "gitfile" && attr.name != "line") {
        names << " " << attr.name;
    }ind_end;
    vrfy(names == printednames && attrs_N(blockfields) <= i64(sizeof(src_ed::_db.blockread)*8)
         , tempstr()<<"src_ed.block_fields"
         <<Keyval("printed",printednames)
         <<Keyval("built",names)
         <<Keyval("comment","make FillBlockTuple in cpp/src_ed/list.cpp set every field of dev.Srcblock"));
}

// -----------------------------------------------------------------------------

// True when a -where condition reads field NAME.
static bool WherefieldQ(strptr name) {
    bool ret = false;
    ind_beg(src_ed::_db_where_curs,where,src_ed::_db) {
        ret = ret || where.field == name;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Set in _db.blockread the bit of each field of BLOCKFIELDS that something reads: a -where
// condition, -field, or, when src_ed prints block tuples with no -field, the default
// output, which leaves out the fields that copy code.
static void SetBlockread(algo::Tuple &blockfields) {
    bool printall = src_ed::_db.cmdline.select != command_src_ed_select_gitfile
        && field_N(src_ed::_db.cmdline) == 0;
    src_ed::_db.blockread = 0;
    ind_beg(algo::Tuple_attrs_curs,attr,blockfields) {
        bool read = (printall && !BigfieldQ(attr.name)) || WherefieldQ(attr.name) || PrintfieldQ(attr.name);
        src_ed::_db.blockread |= u64(read) << ind_curs(attr).index;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Read each -where condition into _db.where, and each -field value, a comma-separated list
// of sql regx, into _db.printfield: for each regx in turn, the fields it matches in tuple
// order, each field once.  With -select:gitfile, a condition on a field only the block
// tuple holds is a block condition (FWhere.block).  A condition naming no field, or a regx
// matching none, is refused, since it would match only empty.  -where and -field reach the fields the key holds, which
// the default output leaves out.  Note in _db.blockread the block fields read.
void src_ed::ReadWhere() {
    algo::Tuple fields;
    algo::Tuple blockfields;
    FillBlockTuple(NULL,blockfields);
    CheckBlockFields(blockfields);
    bool gitfilesel = src_ed::_db.cmdline.select == command_src_ed_select_gitfile;
    if (gitfilesel) {
        (void)algo::Tuple_ReadStrptrMaybe(fields, tempstr() << src_ed::Gitfile());
    } else {
        fields = blockfields;
    }
    ind_beg(command::src_ed_where_curs,where,src_ed::_db.cmdline) {
        strptr name = Pathcomp(where,":LL");
        bool isblock = gitfilesel && !attr_Find(fields,name) && attr_Find(blockfields,name);
        vrfy(FindChar(where,':') != -1 && (attr_Find(fields,name) || isblock)
             , tempstr()<<"src_ed.bad_where"
             <<Keyval("where",where)
             <<Keyval("comment","write <field>:<value>, where field names a field of the printed tuple or of a block"));
        src_ed::FWhere &rec = src_ed::where_Alloc();
        rec.field = name;
        rec.block = isblock;
        (void)Regx_ReadSql(rec.regx, Pathcomp(where,":LR"), true);
    }ind_end;
    ind_beg(command::src_ed_field_curs,arg,src_ed::_db.cmdline) {
        ind_beg(algo::Sep_curs,item,arg,',') {
            algo_lib::Regx regx;
            (void)Regx_ReadSql(regx, item, true);
            bool found = false;
            ind_beg(algo::Tuple_attrs_curs,attr,fields) if (Regx_Match(regx,attr.name)) {
                found = true;
                if (!PrintfieldQ(attr.name)) {
                    ary_Alloc(src_ed::_db.printfield) = attr.name;
                }
            }ind_end;
            vrfy(found
                 , tempstr()<<"src_ed.bad_field"
                 <<Keyval("field",item)
                 <<Keyval("comment","name fields of the printed tuple: sql regx, comma-separated"));
        }ind_end;
    }ind_end;
    SetBlockread(blockfields);
}
