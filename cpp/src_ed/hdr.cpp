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
// Target: src_ed (exe) -- Read, query, check and rewrite source files as blocks
// Exceptions: yes
// Source: cpp/src_ed/hdr.cpp -- Read the file header into shebang, copyright, license, tag and srccomment blocks
//
// The file header is the leading block of comment lines, after a #! line and a Python
// coding line or a #!/bin/sh launcher's exec line, up to the first blank line.  Each header line is a copyright, license, tag
// or srccomment line; a run of lines of one kind is one block, a blank comment line joins
// the run above it, and the blank lines after the header join the last header block.  A
// leading comment that runs straight into code with no copyright, License: or Target:
// line documents that code (a Go package doc) and stays in the body.

#include "include/algo.h"
#include "include/src_ed.h"

// -----------------------------------------------------------------------------

// Return the text of header comment line LINE of GITFILE: what follows the comment string
// and one space.  Further indentation is text, so a script's usage table keeps its columns.
strptr src_ed::CommentText(src_ed::FGitfile &gitfile, strptr line) {
    strptr text = TrimmedRight(RestFrom(line,ch_N(gitfile.cmtstring)));
    return StartsWithQ(text," ") ? RestFrom(text,1) : text;
}

// -----------------------------------------------------------------------------

// True when comment line TEXT marks the comment as a header: a copyright, a License: or
// Target: tag, or a license line.  A Source: or File: tag is not one.
static bool HeaderMarkQ(strptr text) {
    strptr line = Trimmed(text);
    return StartsWithQ(line,"Target:")
        || StartsWithQ(line,"License:")
        || StartsWithQ(line,"Contacting ICE:")
        || StartsWithQ(line,"(C)")
        || StartsWithQ(line,"Copyright")
        || (ch_N(line) && src_ed::ind_fcopyline_Find(line));
}

// -----------------------------------------------------------------------------

// True when header comment line TEXT is a tag that src_ed regenerates from ssim.
static bool TagLineQ(strptr text) {
    strptr line = Trimmed(text);
    return StartsWithQ(line,"Target:")
        || StartsWithQ(line,"Comment:")
        || StartsWithQ(line,"File:")
        || StartsWithQ(line,"Source:")
        || StartsWithQ(line,"Header:")
        || StartsWithQ(line,"Exceptions:")
        || StartsWithQ(line,"Contacting ICE:");
}

// -----------------------------------------------------------------------------

// Return the block type of header comment line TEXT, or empty for a blank line, which
// joins the block above it.
static strptr HeaderBlocktype(strptr text) {
    strptr line = Trimmed(text);
    strptr ret;
    if (!ch_N(line)) {
        ret = strptr();
    } else if (StartsWithQ(line,"(C)") || StartsWithQ(line,"Copyright")) {
        ret = dev_Srcblocktype_srcblocktype_copyright;
    } else if (StartsWithQ(line,"License:") || src_ed::ind_fcopyline_Find(line)) {
        ret = dev_Srcblocktype_srcblocktype_license;
    } else if (TagLineQ(line)) {
        ret = dev_Srcblocktype_srcblocktype_tag;
    } else {
        ret = dev_Srcblocktype_srcblocktype_srccomment;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the comment string a #! line implies: // for node, # for every other interpreter.
static strptr GuessCmtString(strptr shebang) {
    strptr executable=Pathcomp(Trimmed(shebang)," LR LL");
    return executable == "node" ? "//" : "#";
}

// -----------------------------------------------------------------------------

// Return the line comment string of the file at PATH, whose first line is FIRSTLINE: the
// cmtstring of its extension's dev.ext row, or when that names none, the one its #! line
// implies, or empty (.json, .md, an unlisted extension with no #! line).
strptr src_ed::GetCmtString(strptr path, strptr firstline) {
    src_ed::FExt *ext = src_ed::ind_ext_Find(Pathcomp(path,"/RR.LR.RR"));
    strptr ret = ext ? strptr(ext->cmtstring) : strptr();
    if (!ch_N(ret) && StartsWithQ(firstline,"#!")) {
        ret = GuessCmtString(firstline);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True when // comment LINE is read by a compiler or tool, which finds it by exact spelling:
// a Rust doc comment (//! or ///), a Go build constraint (// +build), or a directive such as
// //go:generate or //nolint:errcheck.  Rewriting it as a header line would disable it.
static bool ToolCommentQ(strptr line) {
    strptr text = RestFrom(line,2);
    int nword = 0;
    while (nword < elems_N(text) && (algo_lib::LowerCharQ(text[nword]) || algo_lib::DigitCharQ(text[nword]))) {
        nword++;
    }
    bool directive = nword > 0
        && nword+1 < elems_N(text)
        && text[nword] == ':'
        && (algo_lib::LowerCharQ(text[nword+1]) || algo_lib::DigitCharQ(text[nword+1]));
    return StartsWithQ(line,"//!")
        || StartsWithQ(line,"///")
        || StartsWithQ(line,"// +build")
        || directive;
}

// -----------------------------------------------------------------------------

// True when LINE opens with the comment string of GITFILE and can belong to the header.  A
// tool-read comment (ToolCommentQ) steers the code after it and is never header.
static bool HeaderLineQ(src_ed::FGitfile &gitfile, strptr line) {
    return StartsWithQ(line,gitfile.cmtstring)
        && !(gitfile.cmtstring == "//" && ToolCommentQ(line));
}

// -----------------------------------------------------------------------------

// True when LINE, line LINENO from 0, belongs to the shebang block, which the header follows:
// a Python encoding line, which Python reads only on the first two lines, or the code line after
// #!/bin/sh in a file of another language, which sh runs to exec that language's interpreter.
static bool ShebangLineQ(src_ed::FGitfile &gitfile, strptr line, int lineno, strptr firstline) {
    strptr text = Trimmed(line);
    bool shebang = StartsWithQ(firstline,"#!");
    bool coding = gitfile.cmtstring == "#"
        && (lineno == 0 || (lineno == 1 && shebang))
        && StartsWithQ(text,"#")
        && (FindStr(text,"coding:") != -1 || FindStr(text,"coding=") != -1);
    bool launcher = lineno == 1 && gitfile.cmtstring != "#" && Trimmed(firstline) == "#!/bin/sh"
        && !StartsWithQ(text,gitfile.cmtstring);
    return coding || launcher;
}

// -----------------------------------------------------------------------------

// True when a line of GITFILE from line BEG up to line END marks the leading comment as a
// header (HeaderMarkQ).
static bool HeaderBlockQ(src_ed::FGitfile &gitfile, int beg, int end) {
    bool ret = false;
    for (int k = beg; k < end; k++) {
        ret = ret || HeaderMarkQ(src_ed::CommentText(gitfile,src_ed::LineText(gitfile,k)));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Split the header of GITFILE, whose lines are in _db.linebeg, into blocks, and return the
// number of its first body line, from 0.
int src_ed::ParseHeader(src_ed::FGitfile &gitfile) {
    int n = src_ed::linebeg_N()-1;
    bool shebang = n > 0 && StartsWithQ(src_ed::LineText(gitfile,0),"#!");
    int k = shebang ? 1 : 0;
    if (k < n && ShebangLineQ(gitfile,src_ed::LineText(gitfile,k),k,src_ed::LineText(gitfile,0))) {
        k++;
    }
    src_ed::AddBlock(gitfile,dev_Srcblocktype_srcblocktype_shebang,0,k);
    int ret = k;
    if (gitfile.cmtstring != "") {
        int beg = k;
        while (k < n && HeaderLineQ(gitfile,src_ed::LineText(gitfile,k))) {
            k++;
        }
        int end = k;
        while (k < n && !ch_N(Trimmed(src_ed::LineText(gitfile,k)))) {
            k++;
        }
        bool attached = end > beg && k == end && k < n && !HeaderBlockQ(gitfile,beg,end);
        if (end > beg && !attached) {
            strptr cur;
            int from = beg;
            for (int i = beg; i < end; i++) {
                strptr blocktype = HeaderBlocktype(src_ed::CommentText(gitfile,src_ed::LineText(gitfile,i)));
                if (!ch_N(blocktype)) {
                    blocktype = ch_N(cur) ? cur : strptr(dev_Srcblocktype_srcblocktype_srccomment);
                }
                if (blocktype != cur && i > from) {
                    src_ed::AddBlock(gitfile,cur,from,i);
                    from = i;
                }
                cur = blocktype;
            }
            src_ed::AddBlock(gitfile,cur,from,k);
            ret = k;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Read the text of each license from conf/<license>.license.txt, and index its lines, which
// mark a header comment line as license.
void src_ed::LoadLicense() {
    ind_beg(src_ed::_db_license_curs,license,src_ed::_db) {
        if (license.license != "") {
            license.text = FileToString(tempstr()<<"conf/"<<license.license<<".license.txt",algo::FileFlags());
            if (ch_N(license.text)) {
                license.text << eol;
            }
            ind_beg(algo::Line_curs,line,license.text) {
                src_ed::ind_fcopyline_GetOrCreate(Trimmed(line));
            }ind_end;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Append TEXT to OUT as comment lines of GITFILE: the comment string, a space and the line,
// or the comment string alone for a blank line.
static void InsertComment(src_ed::FGitfile &gitfile, strptr text, cstring &out) {
    ind_beg(Line_curs,line,text) {
        out<<gitfile.cmtstring;
        if (ch_N(line)) {
            out<<" "<<line;
        }
        out<<eol;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the tag line KEY: VAL.
static tempstr Tag(strptr key, strptr val) {
    return tempstr() << key << ": " << val;
}

// -----------------------------------------------------------------------------

// Update YEARS (2023, 2021-2023, or 1998,2001,2014-2016) to include YEAR.
static void UpdateCopyrightYear(algo::cstring &years, int year) {
    strptr prior_ranges = Trimmed(Pathcomp(years,",RL"));
    strptr last_range = Trimmed(Pathcomp(years,",RR"));
    strptr first_year = Pathcomp(last_range,"-RL");
    strptr last_year = Pathcomp(last_range,"-RR");
    i32 last_year_num = ParseU32(last_year,0);
    if (last_year_num < year) {
        tempstr new_years;
        if (ch_N(prior_ranges)) {
            new_years << prior_ranges << ",";
        }
        if (last_year_num+1 == year) {
            new_years << (ch_N(first_year)? first_year: last_year)<< "-";
        } else if (last_range != "") {
            new_years << last_range << ",";
        }
        new_years << year;
        years = new_years;
    }
}

// -----------------------------------------------------------------------------

// Parse "Copyright (C) Company Name 2021-2013" or "Copyright (C) 2021-2013 Company Name"
// into YEARS and COMPANY.
static void ParseCopyright(algo::strptr text, algo::strptr &years, algo::strptr &company) {
    if (text != "" && algo_lib::DigitCharQ(text.elems[0])) {
        years=Pathcomp(text, " LL");
        company=Trimmed(Pathcomp(text, " LR"));
    } else {
        years=Pathcomp(text, " RR");
        company=Trimmed(Pathcomp(text, " RL"));
    }
}

// -----------------------------------------------------------------------------

// Return the copyright lines of a header whose old copyright lines are COPYRIGHT: one per
// dev.copyright company the old lines name, the most recent years first, and with
// -copyright this year for the default company.  A company with no row is dropped.
static tempstr GetCopyrightLines(strptr copyright) {
    u32 year = GetLocalTimeStruct(algo::CurrUnTime()).tm_year + 1900;
    ind_beg(src_ed::_db_copyright_curs,rec,src_ed::_db) {
        rec.years="";
    }ind_end;
    src_ed::bh_copyright_RemoveAll();
    ind_beg(Line_curs,line,copyright) {
        algo::strptr text=Pathcomp(line, ")LR LR");// skip copyright part
        algo::strptr years, company;
        ParseCopyright(text,years,company);
        if (src_ed::FCopyright *rec=src_ed::ind_copyright_Find(company)) {
            rec->years = years;
        }
    }ind_end;
    if (src_ed::_db.cmdline.copyright && src_ed::_db.c_dflt_copyright) {
        UpdateCopyrightYear(src_ed::_db.c_dflt_copyright->years, year);
    }
    ind_beg(src_ed::_db_copyright_curs,rec,src_ed::_db) {
        rec.sortkey = -ParseI32(Pathcomp(rec.years,",RR-RR"),0);
        bh_copyright_Insert(rec);
    }ind_end;
    tempstr ret;
    ind_beg(src_ed::_db_bh_copyright_curs,rec,src_ed::_db) {
        if (rec.years != "") {
            ret << "Copyright (C) " << rec.years << " "<< rec.copyright << eol;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when BLOCK is part of the file header.
static bool HeaderBlockQ(src_ed::FBlock &block) {
    return block.srcblocktype == dev_Srcblocktype_srcblocktype_copyright
        || block.srcblocktype == dev_Srcblocktype_srcblocktype_license
        || block.srcblocktype == dev_Srcblocktype_srcblocktype_tag
        || block.srcblocktype == dev_Srcblocktype_srcblocktype_srccomment;
}

// -----------------------------------------------------------------------------

// Return the header of GITFILE as src_ed writes it, from ssim and the old header: the #! line,
// the copyright lines, the license of LICENSE, for a source of a target its Target:,
// Exceptions: and Source: or Header: lines, then every other comment line the old header
// carried, and a blank line.  The license, tag and blank lines are regenerated; a blank
// line after the comment has started separates paragraphs and stays.
static tempstr GetHeaderText(src_ed::FGitfile &gitfile, src_ed::FLicense &license) {
    tempstr shebang;
    tempstr copyright;
    tempstr comment;
    tempstr contact;
    ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
        if (block.srcblocktype == dev_Srcblocktype_srcblocktype_shebang) {
            shebang << src_ed::GetBlockText(block);
        }
        strptr text = src_ed::GetBlockText(block);
        ind_beg(Line_curs,line,text) if (HeaderBlockQ(block) && StartsWithQ(line,gitfile.cmtstring)) {
            strptr ctext = src_ed::CommentText(gitfile,line);
            strptr trimmed = Trimmed(ctext);
            if (StartsWithQ(trimmed,"Contacting ICE:")) {
                contact = Trimmed(Pathcomp(trimmed,":LR"));
            } else if (block.srcblocktype == dev_Srcblocktype_srcblocktype_copyright && ch_N(trimmed)) {
                copyright << trimmed << eol;
            } else if (!ch_N(trimmed)) {
                if (ch_N(comment)) {
                    comment << eol;
                }
            } else if (block.srcblocktype == dev_Srcblocktype_srcblocktype_srccomment) {
                comment << ctext << eol;
            }
        }ind_end;
    }ind_end;
    tempstr ret;
    ret << shebang;
    tempstr lines = GetCopyrightLines(copyright);
    if (lines != "") {
        InsertComment(gitfile,lines,ret);
        InsertComment(gitfile,"\n",ret);
    }
    if (license.text != "") {
        InsertComment(gitfile,Tag("License",license.license),ret);
        InsertComment(gitfile,license.text,ret);
    }
    if (contact != "") {
        InsertComment(gitfile,Tag("Contacting ICE",contact),ret);
    }
    if (src_ed::FTargsrc *targsrc = gitfile.c_targsrc) {
        src_ed::FTarget &target = *targsrc->p_target;
        src_ed::FNs *ns = src_ed::ind_ns_Find(target.target);
        tempstr hdr = Tag("Target", tempstr()<<target.target<<" ("<<(ns ? strptr(ns->nstype) : strptr())<<")");
        if (ns && ch_N(ns->comment)) {
            hdr<<" -- "<<ns->comment;
        }
        InsertComment(gitfile,hdr,ret);
        if (ns && ns->c_nsx) {
            InsertComment(gitfile,Tag("Exceptions", ns->c_nsx->genthrow?"yes":"NO"),ret);
        }
        tempstr src(gitfile.gitfile);
        if (ch_N(targsrc->comment)) {
            src << " -- " << targsrc->comment;
        }
        InsertComment(gitfile,Tag(GetFileExt(gitfile.gitfile)==".h" ? "Header" : "Source", src),ret);
        InsertComment(gitfile,"\n",ret);
    }
    InsertComment(gitfile,comment,ret);
    ret<<eol;
    return ret;
}

// -----------------------------------------------------------------------------

// Return TEXT without its leading blank lines, which a regenerated header replaces with one.
static tempstr TrimmedLeftBlank(strptr text) {
    int i = 0;
    int start = 0;
    while (i < elems_N(text) && algo_lib::WhiteCharQ(text[i])) {
        start = text[i] == '\n' ? i+1 : start;
        i++;
    }
    return tempstr() << RestFrom(text,start);
}

// -----------------------------------------------------------------------------

// True when GITFILE has a selected block, which makes it a file that a check or an action
// rewriting the whole file acts on.
bool src_ed::SelectedQ(src_ed::FGitfile &gitfile) {
    bool ret = false;
    ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
        ret = ret || block.select;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Rewrite the header of each selected file that has a license, its target's or its
// dev.scriptfile row's (GetHeaderText); with -indent, reindent the rest of the file by its
// braces.  A file with a license and no comment syntax fails the run and keeps its text,
// since the whole file would read as header.
void src_ed::Main_Hdr() {
    vrfy (!src_ed::_db.cmdline.copyright || src_ed::_db.c_dflt_copyright,
          "src_ed.no_dflt_copyright  comment:'insert a dev.copyright row with dflt:Y'");
    ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) if (gitfile.select && src_ed::SelectedQ(gitfile)) {
        src_ed::FLicense *license = src_ed::GetLicense(gitfile);
        if (license && gitfile.cmtstring == "") {
            prerr("src_ed.no_cmtstring"
                  <<Keyval("file",gitfile.gitfile)
                  <<Keyval("comment","no comment syntax known for this file; cannot maintain a header"));
            algo_lib::_db.exit_code++;
        } else if (license) {
            bool hdr = src_ed::_db.cmdline.hdr || src_ed::_db.cmdline.copyright;
            tempstr head;
            tempstr body;
            ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
                if (block.srcblocktype == dev_Srcblocktype_srcblocktype_shebang || HeaderBlockQ(block)) {
                    head << src_ed::GetBlockText(block);
                } else {
                    body << src_ed::GetBlockText(block);
                }
            }ind_end;
            tempstr text;
            if (hdr) {
                text << GetHeaderText(gitfile,*license);
                body = TrimmedLeftBlank(body);
            } else {
                text << head;
            }
            if (src_ed::_db.cmdline.indent) {
                algo::InsertIndent(text,body,0);
            } else {
                text << body;
            }
            src_ed::SetText(gitfile,text);
        }
    }ind_end;
}
