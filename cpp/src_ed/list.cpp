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

// Fill TUPLE with REC as -where and -field read it: the printed fields, with gitfile and
// line, the parts of the key, after the key.
static void ReadBlockTuple(dev::Srcblock &rec, algo::Tuple &tuple) {
    algo::Tuple printed;
    (void)algo::Tuple_ReadStrptrMaybe(printed, tempstr() << rec);
    tuple = algo::Tuple();
    tuple.head = printed.head;
    ind_beg(algo::Tuple_attrs_curs,attr,printed) {
        attrs_Alloc(tuple) = attr;
        if (attr.name == "srcblock") {
            attrs_Alloc(tuple) = algo::Attr("gitfile", gitfile_Get(rec));
            attrs_Alloc(tuple) = algo::Attr("line", tempstr() << line_Get(rec));
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Fill TUPLE with BLOCK as -where and -field read it.  The body and text fields copy the
// file, so they are filled only when -where or -field reads one.
void src_ed::GetBlockTuple(src_ed::FBlock &block, algo::Tuple &tuple) {
    src_ed::FGitfile &gitfile = *block.p_gitfile;
    dev::Srcblock rec;
    rec.srcblock = dev::Srcblock_Concat_gitfile_line(gitfile.gitfile, block.line);
    rec.srcblocktype = block.srcblocktype;
    rec.name = block.name;
    rec.target = gitfile.c_targsrc ? strptr(target_Get(*gitfile.c_targsrc)) : strptr();
    if (src_ed::FFunc *func = block.c_func) {
        rec.proto = FuncFirstline(*func);
        rec.protoline = func->line;
        rec.args = func->args;
        rec.isstatic = func->isstatic;
        rec.isinline = func->isinline;
        rec.acrkey = func->p_cppsym ? strptr(acrkey_Get(*func->p_cppsym)) : strptr();
        rec.genkey = func->genkey;
        rec.comment = func->precomment;
    }
    if (src_ed::_db.fulltuple && block.c_func) {
        rec.body = block.c_func->body;
        rec.head = FuncHead(block);
    }
    if (block.srcblocktype == dev_Srcblocktype_srcblocktype_srccomment) {
        rec.comment = SrccommentText(block);
    }
    if (src_ed::_db.fulltuple) {
        rec.text = src_ed::GetBlockText(block);
    }
    ReadBlockTuple(rec,tuple);
}

// -----------------------------------------------------------------------------

// Fill TUPLE with GITFILE as src_ed prints it.
void src_ed::GetGitfileTuple(src_ed::FGitfile &gitfile, algo::Tuple &tuple) {
    src_ed::Gitfile rec;
    rec.gitfile = gitfile.gitfile;
    rec.ext = ext_Get(gitfile);
    rec.origin = src_ed::GetOrigin(gitfile);
    rec.target = gitfile.c_targsrc ? strptr(target_Get(*gitfile.c_targsrc)) : strptr();
    src_ed::FLicense *license = src_ed::GetLicense(gitfile);
    rec.license = license ? strptr(license->license) : strptr();
    rec.nline = algo::NLine(gitfile.text);
    rec.nblock = src_ed::zd_block_N(gitfile);
    ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
        rec.nfunc += block.srcblocktype == dev_Srcblocktype_srcblocktype_func;
    }ind_end;
    tuple = algo::Tuple();
    (void)algo::Tuple_ReadStrptrMaybe(tuple, tempstr() << rec);
}

// -----------------------------------------------------------------------------

// True when TUPLE meets every -where condition; a field TUPLE lacks reads as empty.
bool src_ed::WhereQ(algo::Tuple &tuple) {
    bool ret = true;
    ind_beg(src_ed::_db_where_curs,where,src_ed::_db) {
        ret = ret && Regx_Match(where.regx, attr_GetString(tuple, where.field));
    }ind_end;
    return ret;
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
        ind_beg(src_ed::_db_printfield_curs,field,src_ed::_db) {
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
// of.  With -select:gitfile, a block is selected when the tuple of its file meets -where.
// SetText calls this on the blocks it makes, so an action sees the selection of the text
// an earlier action wrote.
void src_ed::SelectGitfileBlocks(src_ed::FGitfile &gitfile) {
    algo::Tuple tuple;
    src_ed::ParseGitfile(gitfile);
    bool filesel = false;
    if (src_ed::_db.cmdline.select == command_src_ed_select_gitfile) {
        src_ed::GetGitfileTuple(gitfile,tuple);
        filesel = src_ed::WhereQ(tuple);
    }
    ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
        if (src_ed::_db.cmdline.select == command_src_ed_select_gitfile) {
            block.select = filesel;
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
            src_ed::GetGitfileTuple(gitfile,tuple);
            if (src_ed::WhereQ(tuple)) {
                PrintTuple(tuple,dflt);
            }
        } else {
            ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) if (block.select) {
                if (src_ed::_db.cmdline.loc) {
                    prlog(src_ed::GetBlockLoc(block));
                } else if (src_ed::_db.cmdline.text && field_N(src_ed::_db.cmdline) == 0) {
                    prlog_(src_ed::GetBlockText(block));
                } else if (src_ed::_db.cmdline.text) {
                    src_ed::GetBlockTuple(block,tuple);
                    ind_beg(src_ed::_db_printfield_curs,field,src_ed::_db) {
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
    ind_beg(src_ed::_db_printfield_curs,field,src_ed::_db) {
        ret = ret || field == name;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Read each -where condition into _db.where, and each -field value, a comma-separated list
// of sql regx, into _db.printfield: for each regx in turn, the fields it matches in tuple
// order, each field once.  A condition naming no field, or a regx matching none, is refused,
// since it would match only empty.  -where and -field reach the fields the key holds, which
// the default output leaves out.  Note in _db.fulltuple that a field copying code is read.
void src_ed::ReadWhere() {
    algo::Tuple fields;
    if (src_ed::_db.cmdline.select == command_src_ed_select_gitfile) {
        (void)algo::Tuple_ReadStrptrMaybe(fields, tempstr() << src_ed::Gitfile());
    } else {
        dev::Srcblock rec;
        ReadBlockTuple(rec,fields);
    }
    ind_beg(command::src_ed_where_curs,where,src_ed::_db.cmdline) {
        strptr name = Pathcomp(where,":LL");
        vrfy(FindChar(where,':') != -1 && attr_Find(fields,name)
             , tempstr()<<"src_ed.bad_where"
             <<Keyval("where",where)
             <<Keyval("comment","write <field>:<value>, where field names a field of the printed tuple"));
        src_ed::FWhere &rec = src_ed::where_Alloc();
        rec.field = name;
        (void)Regx_ReadSql(rec.regx, Pathcomp(where,":LR"), true);
        src_ed::_db.fulltuple = src_ed::_db.fulltuple || BigfieldQ(name);
    }ind_end;
    ind_beg(command::src_ed_field_curs,arg,src_ed::_db.cmdline) {
        ind_beg(algo::Sep_curs,item,arg,',') {
            algo_lib::Regx regx;
            (void)Regx_ReadSql(regx, item, true);
            bool found = false;
            ind_beg(algo::Tuple_attrs_curs,attr,fields) if (Regx_Match(regx,attr.name)) {
                found = true;
                if (!PrintfieldQ(attr.name)) {
                    src_ed::printfield_Alloc() = attr.name;
                    src_ed::_db.fulltuple = src_ed::_db.fulltuple || BigfieldQ(attr.name);
                }
            }ind_end;
            vrfy(found
                 , tempstr()<<"src_ed.bad_field"
                 <<Keyval("field",item)
                 <<Keyval("comment","name fields of the printed tuple: sql regx, comma-separated"));
        }ind_end;
    }ind_end;
}
