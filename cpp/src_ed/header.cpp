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
// Source: cpp/src_ed/header.cpp -- Find update-hdr sections and fill them with prototypes
//

#include "include/src_ed.h"

// -----------------------------------------------------------------------------

// Return the bytes of TEXT that the tail of a string or character literal occupies, QUOTE
// being its closing byte.  QUOTE is cleared once found; it stays set only for a literal
// that a trailing backslash carries to the next line.
static int LiteralTailN(strptr text, cstring &quote) {
    char close=strptr(quote)[0];
    int i=0;
    while (i<elems_N(text) && text.elems[i]!=close) {
        i += text.elems[i]=='\\' ? 2 : 1;
    }
    if (i<=elems_N(text)) {
        quote = "";
    }
    return i<elems_N(text) ? i+1 : elems_N(text);
}

// -----------------------------------------------------------------------------

// Return the bytes of the quoted literal starting at TEXT, both quotes counted, so a brace
// scan steps over it.  QUOTE carries a literal continued onto the next line (see LiteralTailN).
static int LiteralN(strptr text, cstring &quote) {
    quote = ch_FirstN(text,1);
    return 1 + LiteralTailN(RestFrom(text,1), quote);
}

// -----------------------------------------------------------------------------

// Return the identifier run standing immediately before offset I of LINE, which decides
// what a quote means: an encoded literal, a raw string, or a digit separator.
static strptr PrefixWord(strptr line, int i) {
    int beg = i;
    while (beg > 0 && algo_lib::IdentCharQ(line.elems[beg-1])) {
        beg--;
    }
    return ch_FirstN(RestFrom(line,beg), i-beg);
}

// -----------------------------------------------------------------------------

// Return the identifier run starting at offset I of LINE; PrefixWord reads the run before.
static strptr IdentWord(strptr line, int i) {
    int end = i;
    while (end < elems_N(line) && algo_lib::IdentCharQ(line.elems[end])) {
        end++;
    }
    return ch_FirstN(RestFrom(line,i), end-i);
}

// -----------------------------------------------------------------------------

// True when the quote at offset I of LINE opens a character literal rather than separating
// digits.  The word before it decides: L, u, U and u8 open a literal; any other word with an
// identifier byte on both sides is a number (test/src_ed/sectionclose.hdr).
static bool CharLitOpenQ(strptr line, int i) {
    strptr word = PrefixWord(line,i);
    char next = i+1 < elems_N(line) ? line.elems[i+1] : '\0';
    bool prefix = word=="L" || word=="u" || word=="U" || word=="u8";
    bool sep = ch_N(word) > 0 && !prefix && algo_lib::IdentCharQ(next);
    return !sep;
}

// -----------------------------------------------------------------------------

// True when C may stand in a raw string delimiter: any byte but whitespace, paren, backslash
// and quote.
static bool RawdelimCharQ(char c) {
    return !algo_lib::WhiteCharQ(c) && c!='(' && c!=')' && c!='\\' && c!='"';
}

// -----------------------------------------------------------------------------

// True when the quote at offset I of LINE opens a raw string, R"delim(text)delim", with an
// encoding prefix before R allowed.  The delimiter is at most sixteen bytes of RawdelimCharQ.
static bool RawstrOpenQ(strptr line, int i) {
    strptr word = PrefixWord(line,i);
    bool prefix = word=="R" || word=="LR" || word=="uR" || word=="UR" || word=="u8R";
    int lim = i+17 < elems_N(line) ? i+17 : elems_N(line);
    int j = i+1;
    while (j<lim && RawdelimCharQ(line.elems[j])) {
        j++;
    }
    return prefix && j<elems_N(line) && line.elems[j]=='(';
}

// -----------------------------------------------------------------------------

// Return the bytes of TEXT that the tail of a raw string occupies, RAWTERM being its `)delim"`
// closer.  RAWTERM is cleared once found and stays set when the string runs on to the next line.
static int RawstrTailN(strptr text, cstring &rawterm) {
    int end = FindStr(text,rawterm);
    int ret = end<0 ? elems_N(text) : end+ch_N(rawterm);
    if (end>=0) {
        rawterm = "";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the bytes of TEXT that the raw string opening at its first byte occupies, and set
// RAWTERM to its whole `)delim"` terminator, which tells a line beginning inside a raw string.
static int RawstrN(strptr text, cstring &rawterm) {
    int open = FindChar(text,'(');
    rawterm = ")";
    rawterm << ch_FirstN(RestFrom(text,1), open-1);
    rawterm << "\"";
    return open+1 + RawstrTailN(RestFrom(text,open+1), rawterm);
}

// -----------------------------------------------------------------------------

// Return the braces LINE opens minus those it closes, counting only braces that nest code.
// Braces in comments and literals are skipped, so the count matches the compiler's.
// INCOMMENT, RAWTERM, CONTLIT and CONTCOMMENT carry the state of a block comment, raw string,
// backslash-continued literal and backslash-continued `//` comment across lines.  NCODE is
// the length of LINE's leading code before a trailing comment.  NMAX and NMIN are the deepest
// and shallowest depth of the line from its start.
static int BraceDelta(strptr line, bool &incomment, cstring &rawterm, cstring &contlit, bool &contcomment, int &ncode, int &nmax, int &nmin) {
    int ret=0;
    int i=0;
    nmax=0;
    nmin=0;
    ncode = incomment || contcomment ? 0 : elems_N(line);
    while (i<elems_N(line)) {
        char c=line.elems[i];
        char next = i+1<elems_N(line) ? line.elems[i+1] : '\0';
        int step=1;
        if (contcomment) {
            step=elems_N(line)-i;// the whole line belongs to the comment above it
            contcomment=EndsWithQ(line,"\\");
        } else if (contlit != "") {
            step=LiteralTailN(RestFrom(line,i),contlit);
        } else if (rawterm != "") {
            step=RawstrTailN(RestFrom(line,i),rawterm);
        } else if (incomment) {
            incomment = !(c=='*' && next=='/');
            step = incomment ? 1 : 2;
            if (!incomment) {
                ncode = elems_N(line);
            }
        } else if (c=='/' && next=='*') {
            incomment=true;
            ncode=i;
            step=2;
        } else if (c=='/' && next=='/') {
            ncode=i;
            step=elems_N(line)-i;// rest of the line is a comment
            contcomment=EndsWithQ(line,"\\");
        } else if (c=='"' && RawstrOpenQ(line,i)) {
            step=RawstrN(RestFrom(line,i),rawterm);
        } else if (c=='"' || (c=='\'' && CharLitOpenQ(line,i))) {
            step=LiteralN(RestFrom(line,i),contlit);
        } else if (c=='{') {
            ret++;
            nmax = ret>nmax ? ret : nmax;
        } else if (c=='}') {
            ret--;
            nmin = ret<nmin ? ret : nmin;
        }
        i+=step;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the innermost namespace of the update-hdr section that LINE opens, or empty when it
// names none (the caller refuses).  The section body stands in the innermost namespace, where
// the prototypes belong, so the name is the last identifier of the head, in either
// `namespace a { namespace b {` or `namespace a::b {` form.  Only code is read: block
// comments, literals and the trailing `//` comment are stepped over.  NHEAD receives the
// number of namespaces named.
strptr src_ed::Nsline_GetNamespace(strptr line, int &nhead) {
    strptr ret;
    bool inhead = false;
    nhead = 0;
    bool incomment = false;
    cstring rawterm;
    cstring contlit;
    int i = 0;
    while (i < elems_N(line)) {
        char c = line.elems[i];
        char next = i+1 < elems_N(line) ? line.elems[i+1] : '\0';
        int step = 1;
        if (incomment) {
            incomment = !(c=='*' && next=='/');
            step = incomment ? 1 : 2;
        } else if (c=='/' && next=='*') {
            incomment = true;
            step = 2;
        } else if (c=='/' && next=='/') {
            step = elems_N(line)-i;// rest of the line is a comment
        } else if (c=='"' && RawstrOpenQ(line,i)) {
            step = RawstrN(RestFrom(line,i),rawterm);
        } else if (c=='"' || (c=='\'' && CharLitOpenQ(line,i))) {
            step = LiteralN(RestFrom(line,i),contlit);
        } else if (algo_lib::IdentCharQ(c)) {
            strptr word = IdentWord(line,i);
            step = ch_N(word);
            if (word == "namespace") {
                inhead = true;
                nhead++;
                ret = strptr();
            } else if (inhead) {
                ret = word;
            }
        } else if (c=='{' || c=='}') {
            inhead = false;
        }
        i += step;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Record on GITFILE the refusal TEXT, a tuple naming its tag, the file and the remedy;
// -proto prints it and leaves the file unwritten.
static void AddProtoerr(src_ed::FGitfile &gitfile, strptr text) {
    gitfile.protoerr << text << eol;
}

// -----------------------------------------------------------------------------

// Record the update-hdr section of NS in GITFILE that never reaches its closing brace.  The
// rewrite would drop everything to EOF.  Every open section counts as its own error.
static void ReportUnterminatedSection(src_ed::FGitfile &gitfile, strptr ns) {
    AddProtoerr(gitfile, tempstr()<<"src_ed.unterminated_section"
                <<Keyval("file",gitfile.gitfile)
                <<Keyval("ns",ns)
                <<Keyval("comment","update-hdr section is missing its closing brace; file not rewritten"));
}

// -----------------------------------------------------------------------------

// Record the update-hdr section in GITFILE whose marker line names no namespace.  The name
// selects the functions a section receives, so an unread name would declare the global ones.
static void ReportUnnamedSection(src_ed::FGitfile &gitfile) {
    AddProtoerr(gitfile, tempstr()<<"src_ed.unnamed_section"
                <<Keyval("file",gitfile.gitfile)
                <<Keyval("comment","update-hdr marker line names no namespace; file not rewritten"));
}

// -----------------------------------------------------------------------------

// Record the update-hdr section of NS in GITFILE closed on its opening line.  It has nowhere
// to hold prototypes, and a later brace would be read as its opening (src_ed.SectionBodyless).
static void ReportBodylessSection(src_ed::FGitfile &gitfile, strptr ns) {
    AddProtoerr(gitfile, tempstr()<<"src_ed.bodyless_section"
                <<Keyval("file",gitfile.gitfile)
                <<Keyval("ns",ns)
                <<Keyval("comment","update-hdr section opens and closes on one line; file not rewritten"));
}

// -----------------------------------------------------------------------------

// Record the update-hdr section of NS in GITFILE whose opening leaves more braces open than
// its marker line names namespaces.  A struct opened on the marker line would take the
// prototypes among its members (src_ed.SectionBodyless).
static void ReportForeignBrace(src_ed::FGitfile &gitfile, strptr ns) {
    AddProtoerr(gitfile, tempstr()<<"src_ed.foreign_brace"
                <<Keyval("file",gitfile.gitfile)
                <<Keyval("ns",ns)
                <<Keyval("comment","update-hdr section opens a brace that none of its namespaces opened; file not rewritten"));
}

// -----------------------------------------------------------------------------

// Record the line that takes the section of NS in GITFILE below the marker's depth while
// carrying something but a closing brace.  Depth and text disagree, and depth is the
// untrustworthy one (macros, unbalanced #if arms) (src_ed.SectionUneven).
static void ReportUnbracedClose(src_ed::FGitfile &gitfile, strptr ns) {
    AddProtoerr(gitfile, tempstr()<<"src_ed.unbraced_close"
                <<Keyval("file",gitfile.gitfile)
                <<Keyval("ns",ns)
                <<Keyval("comment","update-hdr section ends on a line that does not begin with a closing brace; file not rewritten"));
}

// -----------------------------------------------------------------------------

// Record the update-hdr section of NS in GITFILE whose body holds a brace-carrying line.
// The rewrite would drop the hand-written code, which no later run can regenerate
// (src_ed.SectionNested).
static void ReportHandwrittenSection(src_ed::FGitfile &gitfile, strptr ns) {
    AddProtoerr(gitfile, tempstr()<<"src_ed.handwritten_section"
                <<Keyval("file",gitfile.gitfile)
                <<Keyval("ns",ns)
                <<Keyval("comment","update-hdr section body carries a brace, which no prototype does; file not rewritten"));
}

// -----------------------------------------------------------------------------

// Record GITFILE, whose braces end at DEPTH instead of 0, as a file whose update-hdr
// sections cannot be located.  The rewrite chooses the lines it drops by the brace count
// (src_ed.SectionUneven).
static void ReportUnbalancedFile(src_ed::FGitfile &gitfile, int depth) {
    AddProtoerr(gitfile, tempstr()<<"src_ed.unbalanced_file"
                <<Keyval("file",gitfile.gitfile)
                <<Keyval("depth",depth)
                <<Keyval("comment","brace count does not return to zero at end of file; file not rewritten"));
}

// -----------------------------------------------------------------------------

// Start the update-hdr section scan of the next file.
void src_ed::BeginSectscan() {
    src_ed::FSectscan &sect = src_ed::_db.sectscan;
    sect.inside = false;
    sect.incomment = false;
    sect.contcomment = false;
    sect.rawterm = "";
    sect.contlit = "";
    sect.depth = 0;
    sect.nopen = 0;
    sect.nhead = 0;
    sect.filedepth = 0;
    sect.nclose = 0;
    sect.ns = "";
    sect.cutbefore = false;
    sect.opened = false;
    sect.closed = false;
}

// -----------------------------------------------------------------------------

// Advance the update-hdr section scan of GITFILE over LINE.  Braces in comments and literals
// are skipped.  A line opens a section when its namespace and marker tag are code, not
// comment, raw string or literal; the tag is searched in the trailing `//` (src_ed.SectionOpen).
// Sections do not nest: a marker inside an open section ends that one above it (cutbefore)
// and opens its own, so every open one is reported.  NOPEN is the depth where the opening
// line ends; body lines stay at or above it, and the first line below is the close.  A
// refusal ends the section on its line and is recorded on GITFILE.
void src_ed::ScanSectline(src_ed::FGitfile &gitfile, strptr line) {
    src_ed::FSectscan &sect = src_ed::_db.sectscan;
    strptr trimmed=Trimmed(line);
    bool opencomment=sect.incomment || sect.contcomment;
    bool openraw=sect.rawterm != "";
    bool openlit=sect.contlit != "";
    int ncode=0;
    int nmax=0;
    int nmin=0;
    int delta=BraceDelta(line,sect.incomment,sect.rawterm,sect.contlit,sect.contcomment,ncode,nmax,nmin);
    sect.filedepth += delta;
    strptr nscomment = RestFrom(line,ncode);
    bool marker = !opencomment && !openraw && !openlit && !sect.incomment && StartsWithQ(trimmed,"namespace") && FindStr(nscomment,"// update-hdr")>=0;
    sect.cutbefore = marker && sect.inside;
    sect.opened = false;
    sect.closed = false;
    if (sect.cutbefore) {
        ReportUnterminatedSection(gitfile,sect.ns);
    }
    // A marker whose namespace cannot be read opens no section, since the empty name would
    // select the global functions.
    if (marker) {
        int nhead = 0;
        sect.ns = src_ed::Nsline_GetNamespace(trimmed,nhead);
        sect.nhead = nhead;
        sect.inside = ch_N(sect.ns) > 0;
        sect.opened = sect.inside;
        sect.depth=0;
        sect.nopen=0;
    }
    if (marker && !sect.inside) {
        ReportUnnamedSection(gitfile);
    }
    int newdepth = sect.inside ? sect.depth+delta : 0;
    bool opening = sect.inside && sect.nopen==0 && nmax>0;
    bool bodyless = opening && newdepth<=0;
    bool foreignbrace = opening && !bodyless && newdepth!=sect.nhead;
    bool body = sect.inside && sect.nopen>0 && newdepth>=sect.nopen;
    bool closedepth = sect.inside && sect.nopen>0 && sect.depth>=sect.nopen && newdepth<sect.nopen;
    bool sectionclose = closedepth && StartsWithQ(trimmed,"}");
    bool unbracedclose = closedepth && !sectionclose;
    bool handwritten = body && (nmax>0 || nmin<0);
    if (bodyless) {
        ReportBodylessSection(gitfile,sect.ns);
    }
    if (foreignbrace) {
        ReportForeignBrace(gitfile,sect.ns);
    }
    if (unbracedclose) {
        ReportUnbracedClose(gitfile,sect.ns);
    }
    if (handwritten) {
        ReportHandwrittenSection(gitfile,sect.ns);
    }
    if (sect.inside) {
        sect.depth = newdepth;
        if (opening && !bodyless && !foreignbrace) {
            sect.nopen = newdepth;
        }
        sect.nclose += sectionclose;
        sect.closed = sectionclose || bodyless || foreignbrace || unbracedclose || handwritten;
        sect.inside = !sect.closed;
    }
}

// -----------------------------------------------------------------------------

// End the update-hdr section scan of GITFILE: a section still open never closed, and a file
// whose braces do not balance, with no other refusal, is the last refusal.
void src_ed::EndSectscan(src_ed::FGitfile &gitfile) {
    src_ed::FSectscan &sect = src_ed::_db.sectscan;
    if (sect.inside) {
        ReportUnterminatedSection(gitfile,sect.ns);
    }
    if (gitfile.protoerr == "" && sect.nclose>0 && sect.filedepth!=0) {
        ReportUnbalancedFile(gitfile,sect.filedepth);
    }
}

// -----------------------------------------------------------------------------

// Return the text of update-hdr section BLOCK with its body replaced by the prototypes of
// its namespace from the sources of its target.  The head, from the marker line through the
// line that opens the section's brace, and the closing line keep their bytes.
static tempstr ProtosectText(src_ed::FBlock &block) {
    src_ed::FGitfile &gitfile = *block.p_gitfile;
    strptr text = ch_GetRegion(gitfile.text, block.beg, block.end - block.beg);
    int lastbeg = elems_N(text) - 1;
    while (lastbeg > 0 && text[lastbeg-1] != '\n') {
        lastbeg--;
    }
    int ncode = 0;
    int nmax = 0;
    int nmin = 0;
    bool incomment = false;
    bool contcomment = false;
    cstring rawterm;
    cstring contlit;
    int headend = 0;
    int markerncode = -1;
    while (nmax == 0 && headend < lastbeg) {
        i64 eol = FindFrom(text,'\n',headend);
        strptr line = ch_GetRegion(text, headend, (eol == -1 ? elems_N(text) : eol+1) - headend);
        (void)BraceDelta(line,incomment,rawterm,contlit,contcomment,ncode,nmax,nmin);
        markerncode = markerncode == -1 ? ncode : markerncode;
        headend += elems_N(line);
    }
    strptr marker = Pathcomp(text,"\nLL");
    tempstr ret;
    ret << FirstN(text,headend);
    src_ed::PrintGlobalProtos(*gitfile.c_targsrc->p_target, block.name, src_ed::Nsline_GetSrcfile(RestFrom(marker,markerncode)), ret);
    ret << RestFrom(text,lastbeg);
    return ret;
}

// -----------------------------------------------------------------------------

// Fill each selected update-hdr section with the prototypes of its namespace.  A file with
// a selected block and a refused section prints its refusals, fails the run and keeps its
// text; a refused section may form no block (an unnamed one).  The prototypes come from
// every source of the target that -origin takes, read here when no selection read it.
void src_ed::Main_Proto() {
    ind_beg(src_ed::_db_gitfile_curs,gitfile,src_ed::_db) if (gitfile.select) {
        bool any = false;
        bool anysect = false;
        ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
            any = any || block.select;
            anysect = anysect || (block.select && block.srcblocktype == dev_Srcblocktype_srcblocktype_protosect);
        }ind_end;
        if (any && gitfile.protoerr != "") {
            ind_beg(algo::Line_curs,line,gitfile.protoerr) {
                prerr(line);
                algo_lib::_db.exit_code++;
            }ind_end;
        } else if (anysect) {
            src_ed::ParseTarget(*gitfile.c_targsrc->p_target);
            tempstr text;
            ind_beg(src_ed::gitfile_zd_block_curs,block,gitfile) {
                if (block.select && block.srcblocktype == dev_Srcblocktype_srcblocktype_protosect) {
                    text << ProtosectText(block);
                } else {
                    text << ch_GetRegion(gitfile.text, block.beg, block.end - block.beg);
                }
            }ind_end;
            src_ed::SetText(gitfile,text);
        }
    }ind_end;
}
