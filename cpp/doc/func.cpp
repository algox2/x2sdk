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
// Target: doc (exe) -- Render a markdown document to the terminal
// Exceptions: yes
// Source: cpp/doc/func.cpp -- The functions and the generated code of a selection
//
// Reading the code that a page of records is about, and the access paths through
// it.  A query page has two more views of the same selection, reached by one
// keystroke: f lists the functions (src_ed's answer, one row per prototype,
// linked to the declaring line) and c shows what amc generated.  Both need the
// page's subject, read off each record's primary key: a ctype row names a ctype, a
// row keyed by a field names the field's ctype, and a namespace row names a
// namespace.  Ctypes win over namespaces, because a ctype's closure carries its
// namespace's record and a page about one ctype's dozen functions must not list the
// library's two thousand.  The closure decides how wide the question is, and t
// turns it.

#include "include/algo.h"
#include "include/doc.h"

// Return the offset of the first byte of LINE at or after POS that is not blank.
int doc::SkipSpace(algo::strptr line, int pos) {
    int i = pos;
    while (i < ch_N(line) && line.elems[i] == ' ') {
        i++;
    }
    return i;
}

// Record NAME as one of the things the page is about, unless it is there already.
static void SubjectAdd(algo::strptr name) {
    if (ch_N(name) > 0) {
        (void)doc::ind_subject_GetOrCreate(name);
    }
}

// Make the ctype NAME the one thing the page is about.  Reading subjects off the
// records would widen the question, because a ctype row's closure reaches the FDb
// field that holds a pool of it, and the module's two thousand functions answer
// nothing.
void doc::SubjectOne(algo::strptr name) {
    doc::subject_RemoveAll();
    doc::_db.subjectns = false;
    SubjectAdd(name);
}

// Return what the record whose primary key is ATTR is about, a namespace when NS
// is true and a ctype when false, or the empty string when the key names neither.
// The key may be a ctype outright (a dmmeta.ctype row), or have a ctype before its
// last dot (a field, cascdel, xref or llist row names amc.FCtype.c_field and
// describes amc.FCtype), or be a dotless namespace.  Only the primary key is read,
// because a field row's arg would widen the subject to the twenty types its fields
// happen to be.
static tempstr SubjectOf(algo::strptr attr, bool ns) {
    int colon = algo::FindChar(attr, ':');
    algo::strptr value = colon >= 0 ? doc::RestFrom(attr, colon + 1) : algo::strptr();
    algo::strptr ctype = Pathcomp(value, ".RL");
    bool own = doc::ind_ctype_Find(value) != NULL;
    bool prefix = !own && ctype != value && doc::ind_ctype_Find(ctype) != NULL;
    bool nsown = doc::ind_ns_Find(value) != NULL;
    tempstr ret;
    if (ns && nsown) {
        ret << value;
    } else if (!ns && own) {
        ret << value;
    } else if (!ns && prefix) {
        ret << ctype;
    }
    return ret;
}

// Add whatever the acr answer OUT says its records are about, taking namespaces
// when NS is true and ctypes when false.  A record line has its table first and its
// primary key second, indented by its depth in a cross-reference tree.  A line acr
// wrote for another reason has a second word naming no ctype or namespace, so it
// adds nothing.
static void SubjectScan(algo::strptr out, bool ns) {
    ind_beg(algo::Line_curs, line, out) {
        int tagend = doc::TokenEnd(line, doc::SkipSpace(line, 0));
        int attrbeg = doc::SkipSpace(line, tagend);
        int attrend = doc::TokenEnd(line, attrbeg);
        algo::strptr attr(line.elems + attrbeg, attrend - attrbeg);
        SubjectAdd(SubjectOf(attr, ns));
    }ind_end;
}

// Read off the records of the acr answer OUT the things the page is about.  A page
// names ctypes or namespaces, never a mix: namespaces are collected only when no
// ctype was found, because a ctype page's closure carries the ctype's namespace row
// and the page would otherwise be about the whole library.  The namespace pass
// serves a page that names no ctype, such as dmmeta.ns records.
void doc::SubjectRead(algo::strptr out) {
    doc::subject_RemoveAll();
    SubjectScan(out, false);
    bool ctype = doc::subject_N() > 0;
    doc::_db.subjectns = !ctype;
    if (!ctype) {
        SubjectScan(out, true);
    }
}

// Return the sql regx that selects the functions of the page's subjects: every
// function of any subject namespace, or every prototype naming any subject ctype.
// Prototypes print fully qualified types, so matching amc::FCtype finds the
// functions of every namespace that takes the type, and also those named after it.
// Alternation lets one src_ed run answer a page of several subjects.
static tempstr SubjectRegx() {
    tempstr ret;
    int i = 0;
    ret << (doc::_db.subjectns ? "(" : "%(");
    ind_beg(doc::_db_subject_curs, subject, doc::_db) {
        tempstr name;
        if (doc::_db.subjectns) {
            name << subject.subject;
        } else {
            name << Pathcomp(subject.subject, ".LL") << "::" << Pathcomp(subject.subject, ".LR");
        }
        ret << (i > 0 ? "|" : "") << name;
        i++;
    }ind_end;
    ret << (doc::_db.subjectns ? ").%" : ")%");
    return ret;
}

// Return the selection that confines a function scan to the page's subjects, as one
// regx.  src_ed keys a function by namespace and name, so a namespace subject
// selects its functions and a ctype subject carries its namespace before the dot.
// A constructor keys differently, since `doc::FAnchor::FAnchor` gives up
// `FAnchor.FAnchor` without the namespace, so a ctype's leaf name joins the
// alternation or the page would miss the function that builds the type.
static tempstr SubjectSel() {
    tempstr ret;
    int i = 0;
    ret << "(";
    ind_beg(doc::_db_subject_curs, subject, doc::_db) {
        ret << (i > 0 ? "|" : "") << Pathcomp(subject.subject, ".LL");
        if (!doc::_db.subjectns) {
            ret << "|" << Pathcomp(subject.subject, ".LR");
        }
        i++;
    }ind_end;
    ret << ").%";
    return ret;
}

// Return the src_ed command line that lists the functions of the page's subjects,
// spelled so a reader can paste it into a shell.  A ctype's functions are those
// whose prototype names it (`-where:proto:`).  No filter on a function's own name,
// because accessors are named after fields and the filter cut the list to a
// fraction.  No filter by target, because a namespace's sources may sit in a target
// of another name (`algo` lives in `cpp/lib/algo`), so a path filter matched
// nothing.  The comment above each function comes back too (doc::FuncAnswer).  A ctype's scan
// includes generated functions, which are its interface; a namespace's excludes
// them, since they are fifteen thousand functions nobody asked to read.  A regex is
// passed as written with the generated sources scanned, because
// `algo.Smallstr100%` matches only generated functions.  Either way the scan stays
// in the subject's own namespace, because a prototype match alone answers with
// every function that takes the type: six hundred across a dozen namespaces for a
// message header, and the box has no selector to widen or narrow it.
tempstr doc::FuncCmdline(algo::strptr query) {
    bool regx = doc::FuncregxQ(tempstr() << "func:" << query);
    tempstr ret;
    ret << "bin/src_ed -where:srcblocktype:func";
    ret << " " << strptr_ToBash(tempstr() << "-where:name:" << (regx ? query : SubjectSel()));
    if (regx) {
        ret << " -origin:%";
    } else if (!doc::_db.subjectns) {
        ret << " -origin:% " << strptr_ToBash(tempstr() << "-where:proto:" << SubjectRegx());
    }
    ret << " -in:" << strptr_ToBash(doc::_db.cmdline.in);
    return ret;
}

// Run CMD, a src_ed command line from doc::FuncCmdline, and return its answer as the
// page reads it: for each function, its comment as // lines, then the line
// `path:line: prototype`, the prototype cut before its {.
tempstr doc::FuncAnswer(algo::strptr cmd) {
    tempstr ret;
    tempstr out(doc::ToolOut(cmd));
    ind_beg(algo::Line_curs, line, out) {
        dev::Srcblock block;
        if (dev::Srcblock_ReadStrptrMaybe(block, line)) {
            ind_beg(algo::Line_curs, cmtline, block.comment) {
                ret << "// " << cmtline << eol;
            }ind_end;
            ret << gitfile_Get(block) << ":" << block.protoline << ": "
                << algo::Pathcomp(block.proto, "{LL") << eol;
        } else {
            ret << line << eol;
        }
    }ind_end;
    return ret;
}

// Return the byte offset of the colon that closes the file position src_ed's
// answer LINE opens with, the second colon of `path:line: prototype`, or -1 when
// the line has no position.  Both emitters cut at the same place, so a browser
// anchors the text a terminal underlines.  A path of this tree has no space, which
// keeps a comment such as `// in algo_lib::_db.errtext` from reading as a file.
int doc::LocEnd(algo::strptr line) {
    int colon = algo::FindChar(line, ':');
    algo::strptr path = colon >= 0 ? algo::strptr(line.elems, colon) : algo::strptr();
    algo::strptr rest = colon >= 0 ? doc::RestFrom(line, colon + 1) : algo::strptr();
    int colon2 = algo::FindChar(rest, ':');
    bool spaced = algo::FindChar(path, ' ') >= 0;
    return colon >= 0 && colon2 >= 0 && !spaced ? colon + 1 + colon2 : -1;
}

// Return the number of functions the src_ed answer ANSWER lists.  A line carrying a
// file position is one function; anything else src_ed said is not.
int doc::NFunc(algo::strptr answer) {
    int ret = 0;
    ind_beg(algo::Line_curs, line, answer) {
        ret += doc::LocEnd(line) >= 0 ? 1 : 0;
    }ind_end;
    return ret;
}

// Lay one line of src_ed's answer onto the page: the key amc generated the
// function from, then its declaration site and its prototype colored as C++.  KEYED
// carries whether the previous line was the key, which this reads and sets.  The
// link is on the key when there is one, because a reader looks for
// `doc.FDb.anchor.Alloc`, and on the position when there is none.  The position
// leads to the function's own page, not to the file at that line.  A line with
// neither (a complaint, a report) is put down dim and whole.
static void PutFuncline(algo::strptr line, bool &keyed) {
    int end = doc::LocEnd(line);
    int colon = algo::FindChar(line, ':');
    algo::strptr path = end >= 0 ? algo::strptr(line.elems, colon) : algo::strptr();
    algo::strptr num = end >= 0 ? algo::strptr(line.elems + colon + 1, end - colon - 1) : algo::strptr();
    algo::strptr at = end >= 0 ? algo::strptr(line.elems, end) : algo::strptr();
    algo::strptr proto = end >= 0 ? doc::RestFrom(line, doc::SkipSpace(line, end + 1)) : algo::strptr();
    tempstr key(end < 0 ? doc::Funckey(line) : tempstr());
    tempstr keyloc(ch_N(key) > 0 ? doc::Funckeyloc(key) : tempstr());
    if (end >= 0) {
        tempstr target;
        target << "/" << path << ":" << num;
        int link = keyed ? 0 : doc::NewLink(target);
        doc::Attr attr(keyed ? doc_Attr_dim : doc_Attr_underline);
        doc::PutText(at, attr, doc::Color(doc_Color_default), link);
        doc::PutText("  ", doc::Attr(doc_Attr_plain), doc::Color(doc_Color_default));
        doc::FRun &run = doc::run_Alloc();
        doc::Highlight("c++", proto, run);
        doc::PutRun(run, 0, i32(ary_N(run)));
        doc::run_RemoveAll();
        doc::EndRow();
        keyed = false;
    } else if (ch_N(keyloc) > 0) {
        doc::PutText("// --- ", doc::Attr(doc_Attr_dim), doc::Color(doc_Color_default));
        doc::PutText(key, doc::Attr(doc_Attr_underline), doc::Color(doc_Color_default), doc::NewLink(keyloc));
        doc::EndRow();
        keyed = true;
    } else {
        doc::PutNote(line);
    }
}

// Run acr for QUERY, read off what its records are about, and lay src_ed's
// answer for those subjects on the page.  The page opens with the src_ed line,
// which names every subject in its regx, so a reader can paste it into a shell.  The
// selection is asked plainly, because the closure of a ctype row reaches twenty
// types the reader did not name.
void doc::RenderFunc(algo::strptr query) {
    doc::SubjectRead(doc::AcrFlat(query));
    doc::RenderFuncset(query);
}

// Lay src_ed's answer about the subjects already recorded onto the page.  QUERY
// names them, and is on the page so a page about nothing can say what it asked.
void doc::RenderFuncset(algo::strptr query) {
    bool have = doc::FuncregxQ(tempstr() << "func:" << query) || doc::subject_N() > 0;
    tempstr cmd(have ? doc::FuncCmdline(query) : tempstr());
    tempstr head;
    if (have) {
        head << cmd;
    } else {
        head << "acr " << query << "   selects no ctype and no namespace";
    }
    tempstr out(have ? doc::FuncAnswer(cmd) : tempstr());
    if (have) {
        doc::PutNote(tempstr() << doc::Count(doc::NFunc(out), "function") << "   " << doc::Querytext(head));
    } else {
        doc::PutNote(doc::Querytext(head));
    }
    bool keyed = false;
    ind_beg(algo::Line_curs, line, out) {
        PutFuncline(line, keyed);
    }ind_end;
}

// Return the chunk of a generated header that declares CTYPE, with PATH set to the
// header and AT to the line it begins at.  The chunk is empty when the header
// declares no such ctype, and PATH is empty too for a builtin type, which has no
// namespace.  amc opens each section with a comment naming it, so the span from
// `// --- amc.FCtype` is that ctype's generated code: where the records live, the
// struct, and the accessor of every field.  The chunk ends where the struct does,
// because the functions belong in the src_ed list, where each is a link.
tempstr doc::CodeChunk(algo::strptr ctype, algo::cstring &path, int &at) {
    algo::strptr ns = Pathcomp(ctype, ".LL");
    ch_RemoveAll(path);
    if (ns != ctype) {
        path << "include/gen/" << ns << "_gen.h";
    }
    tempstr open;
    open << "// --- " << ctype;
    tempstr ret;
    int row = 0;
    bool done = false;
    at = -1;
    if (ch_N(path) > 0 && algo::FileQ(path)) {
        ind_beg(algo::FileLine_curs, line, path) {
            row++;
            bool opens = at < 0 && line == algo::strptr(open);
            bool shuts = at >= 0 && !opens && (StartsWithQ(line, "// --- ") || line == "};");
            at = opens ? row : at;
            if (at >= 0 && !done) {
                ret << line << eol;
            }
            done = done || shuts;
        }ind_end;
    }
    return ret;
}

// Lay the generated declaration of CTYPE onto the page, or one row saying that its
// namespace's generated header carries none.  The span from `// --- amc.FCtype` to
// the next section comment is the ctype's generated code.  Reading amc's own
// boundary keeps the extraction one rule, where matching the struct would list the
// shapes amc emits.
void doc::RenderCodeOne(algo::strptr ctype) {
    tempstr path;
    int at = 0;
    tempstr chunk(doc::CodeChunk(ctype, path, at));
    tempstr note;
    if (ch_N(chunk) > 0) {
        tempstr target;
        target << "/" << path << "#L" << at;
        doc::PutText(tempstr() << path << ":" << at, doc::Attr(doc_Attr_underline), doc::Color(doc_Color_default), doc::NewLink(target));
        doc::EndRow();
        doc::FRun &run = doc::run_Alloc();
        doc::Highlight("c++", chunk, run);
        doc::PourRun(run, 0);
        doc::run_RemoveAll();
    } else if (ch_N(path) > 0) {
        note << path << "   declares no " << ctype;
    } else {
        note << ctype << "   is a builtin type, and amc generates nothing for one";
    }
    if (ch_N(note) > 0) {
        doc::PutNote(note);
    }
}

// Lay one row naming the generated header of namespace NS, as a link to the whole
// of it.  A namespace has no one declaration, so the page offers the file.
static void PutCodefile(algo::strptr ns) {
    tempstr path;
    path << "include/gen/" << ns << "_gen.h";
    doc::PutNote(tempstr() << "the generated header of " << ns << ", whole");
    doc::PutText(path, doc::Attr(doc_Attr_underline), doc::Color(doc_Color_default), doc::NewLink(tempstr() << "/" << path));
    doc::EndRow();
}

// Run acr for QUERY, read off which ctypes its records are about, and lay what amc
// generated for each onto the page.  A reader of a field record wants its accessor,
// a chunk of a generated header that acr cannot answer.  The chunks are separated
// by a blank row, and each opens with a link to the file and line it came from.
void doc::RenderCode(algo::strptr query) {
    doc::SubjectRead(doc::AcrFlat(query));
    if (doc::subject_N() == 0) {
        doc::PutNote(tempstr() << "acr " << query << "   selects no ctype and no namespace");
    }
    ind_beg(doc::_db_subject_curs, subject, doc::_db) {
        if (doc::_db.subjectns) {
            PutCodefile(subject.subject);
        } else {
            doc::RenderCodeOne(subject.subject);
        }
        doc::EndRow();
    }ind_end;
}

// Return the src_ed command line that answers about the function NAME, spelled so
// a reader can paste it into a shell.  It asks for dev.srcblock tuples, because the page
// needs the file, first line and body of the function, and those are fields of a record;
// parsing a line of prose breaks when the prose changes.
static tempstr FuncsrcCmdline(algo::strptr name, algo::strptr srcfile, int at) {
    command::src_ed src;
    src.in = doc::_db.cmdline.in;
    command::where_Alloc(src) << "srcblocktype:func";
    if (at > 0) {
        // every function of the file; the caller picks the one at the line
    } else if (doc::AmckeyQ(name)) {
        command::where_Alloc(src) << "comment:%--- " << name << "%";
    } else if (ch_N(srcfile) > 0) {
        command::where_Alloc(src) << "name:%." << name;
    } else {
        command::where_Alloc(src) << "name:" << name;
    }
    if (ch_N(srcfile) > 0) {
        (void)command::gitfile_ReadStrptrMaybe(src, srcfile);
    }
    (void)command::origin_ReadStrptrMaybe(src, "%");
    command::field_Alloc(src) << "srcblock,protoline,body";
    return command::src_ed_ToCmdline(src);
}

// Return true when the function beginning at line AT of the file at PATH is the
// one amc generated from KEY.  The nearest `// --- <key>` marker above a function
// is its key.  The regx that fetched the candidates cannot decide this, because
// `doc.FDb.anchor.Alloc` is a prefix of `doc.FDb.anchor.AllocMaybe`.
static bool MarkedQ(algo::strptr path, int at, algo::strptr key) {
    tempstr want;
    want << "// --- " << key;
    int row = 0;
    bool seen = false;
    bool ret = false;
    if (algo::FileQ(path)) {
        ind_beg(algo::FileLine_curs, line, path) {
            row++;
            if (StartsWithQ(algo::Trimmed(line), "// --- ")) {
                seen = algo::Trimmed(line) == algo::strptr(want);
            }
            if (row == at) {
                ret = seen;
            }
        }ind_end;
    }
    return ret;
}

// Return the line NAME spells when it is a number, and zero when it is not.  A
// function is named by what it is called or by the line it starts on, which a link
// can carry without parsing a prototype.
static int LineOf(algo::strptr name) {
    bool digits = ch_N(name) > 0;
    frep_(i, ch_N(name)) {
        digits = digits && name.elems[i] >= '0' && name.elems[i] <= '9';
    }
    return digits ? algo::ParseI32(name, 0) : 0;
}

// Return true when LINE is a comment and nothing else.
static bool CommentlineQ(algo::strptr line) {
    int at = doc::SkipSpace(line, 0);
    return at + 1 < ch_N(line) && line.elems[at] == '/' && line.elems[at + 1] == '/';
}

// Return the line of TEXT the comment block ending just above line AT begins at, or
// AT itself when the line above is not a comment.  Every function here has an
// introducing comment, which src_ed places above the line it reports.  The run
// ends at the first non-comment line, so the function above is not dragged in.
int doc::CommentTop(algo::strptr text, int at) {
    int n = 0;
    int top = 0;
    int ret = at;
    ind_beg(algo::Line_curs, line, text) {
        n++;
        top = CommentlineQ(line) ? (top > 0 ? top : n) : 0;
        if (n == at - 1) {
            ret = top > 0 ? top : at;
        }
    }ind_end;
    return ret;
}

// Return the lines FIRST through LAST of TEXT, both included.
tempstr doc::Lines(algo::strptr text, int first, int last) {
    int n = 0;
    tempstr ret;
    ind_beg(algo::Line_curs, line, text) {
        n++;
        if (n >= first && n <= last) {
            ret << line << eol;
        }
    }ind_end;
    return ret;
}

// Ask src_ed where the function NAME lives and read its source into _db.funcsrc.
// NAME is the function's name or the line it starts on; a link from a listing
// carries the line, which src_ed already reported.  SRC narrows the question to
// one file and is empty when the location named the function alone: a key (a target
// and a name with a dot) is unique, a bare name is not, so a file says which of two
// static helpers is meant.  The record is empty when no function answers.
// Otherwise it holds the introducing comment, the prototype and the body, not the
// rest of the file.
void doc::ReadFuncsrc(algo::strptr name, algo::strptr src) {
    int want = LineOf(name);
    bool bykey = doc::AmckeyQ(name);
    doc::Funcsrc &funcsrc = doc::_db.funcsrc;
    funcsrc = doc::Funcsrc();
    funcsrc.cmd << FuncsrcCmdline(name, src, want);
    tempstr out(doc::ToolOut(funcsrc.cmd));
    ind_beg(algo::Line_curs, answer, out) {
        dev::Srcblock block;
        bool row = ch_N(funcsrc.src) == 0 && dev::Srcblock_ReadStrptrMaybe(block, answer);
        int rowline = block.protoline;
        int rowend = rowline + algo::NLine(block.body) - 1;
        algo::strptr rowsrc = gitfile_Get(block);
        bool take = row && rowline > 0 && rowend >= rowline && (want == 0 || rowline == want);
        if (take && bykey) {
            take = MarkedQ(rowsrc, rowline, name);
        }
        if (take) {
            funcsrc.src << rowsrc;
            funcsrc.line = u32(rowline);
            funcsrc.endline = u32(rowend);
        }
    }ind_end;
    bool found = ch_N(funcsrc.src) > 0 && algo::FileQ(funcsrc.src);
    tempstr text(found ? algo::FileToString(funcsrc.src, algo::FileFlags()) : tempstr());
    if (found) {
        funcsrc.first = u32(doc::CommentTop(text, i32(funcsrc.line)));
        funcsrc.text << doc::Lines(text, i32(funcsrc.first), i32(funcsrc.endline));
    } else {
        ch_RemoveAll(funcsrc.src);
    }
}

// Return the line that the comment of the file TEXT begins at, below the header
// src_ed -hdr writes, and 1 when TEXT has no such header.  The header is the copyright,
// the license and the target's tags, whose last names the file (`Source:` or
// `Header:`), then one empty comment line.
static int HeaderEnd(algo::strptr text) {
    int n = 0;
    bool head = true;
    int ret = 1;
    ind_beg(algo::Line_curs, line, text) {
        n++;
        head = head && CommentlineQ(line);
        algo::strptr rest = algo::Trimmed(doc::RestFrom(line, doc::SkipSpace(line, 0) + 2));
        if (head && (StartsWithQ(rest, "Source:") || StartsWithQ(rest, "Header:"))) {
            ret = n + 2;
        }
    }ind_end;
    return ret;
}

// Read the source of the function the record at LOC stands for into _db.funcsrc,
// and return true when one answered.  The record's gist already asked src, so
// src_ed runs once per page.  When a dmmeta.ssimreq requires the function's file
// for the record (Recfile), the listing is the whole file below its header, because
// the file comment and static helpers document the record.
bool doc::ReadRecfunc(algo::strptr loc) {
    doc::FGist *gist = doc::Recgist(loc);
    bool whole = ch_N(doc::Recfile(loc)) > 0;
    doc::Funcsrc &funcsrc = doc::_db.funcsrc;
    funcsrc = doc::Funcsrc();
    bool found = gist && algo::FileQ(gist->src) && gist->endline >= gist->line;
    tempstr text(found ? algo::FileToString(gist->src, algo::FileFlags()) : tempstr());
    if (found) {
        funcsrc.cmd << doc::_db.gistcmd;
        funcsrc.src << gist->src;
        funcsrc.line = gist->line;
        funcsrc.endline = whole ? u32(algo::NLine(text)) : gist->endline;
        funcsrc.first = u32(whole ? HeaderEnd(text) : doc::CommentTop(text, i32(gist->line)));
        funcsrc.text << doc::Lines(text, i32(funcsrc.first), i32(funcsrc.endline));
    }
    return found;
}

// Lay the source held in _db.funcsrc onto the page, under a link to the file at the
// line the function starts on.  The listing keeps the file's line numbers, so a link
// naming L and a number lands as on the whole file's page.
void doc::RenderFuncsrcText() {
    doc::Funcsrc &funcsrc = doc::_db.funcsrc;
    if (ch_N(funcsrc.src) > 0) {
        tempstr target;
        target << "/" << funcsrc.src << "#L" << funcsrc.line;
        tempstr at;
        at << funcsrc.src << ":" << funcsrc.line;
        doc::PutText(at, doc::Attr(doc_Attr_underline), doc::Color(doc_Color_default), doc::NewLink(target));
        doc::PutText("   ", doc::Attr(doc_Attr_plain), doc::Color(doc_Color_default));
        doc::PutText(doc::Querytext(funcsrc.cmd), doc::Attr(doc_Attr_dim), doc::Color(doc_Color_default));
        doc::EndRow();
        doc::ParseListingText(funcsrc.text, doc::FileLang(funcsrc.src));
        doc::RenderDoc();
        doc::_db.listbase = funcsrc.first;
    } else {
        doc::PutNote(tempstr() << "no function of that name   " << doc::Querytext(funcsrc.cmd));
    }
}

// Lay the source of the function NAME onto the page, under a link to the file at the
// line the function starts on.  SRC narrows the search to one file, as ReadFuncsrc says.
void doc::RenderFuncsrc(algo::strptr name, algo::strptr src) {
    doc::ReadFuncsrc(name, src);
    doc::RenderFuncsrcText();
}

// Return the amc_vis command line that draws the access paths of the page's
// subjects.  One regx naming every subject gives one drawing and one run, and draws
// the edges between two subjects once.
static tempstr VisCmdline() {
    command::amc_vis amc_vis;
    tempstr regx;
    int i = 0;
    regx << "(";
    ind_beg(doc::_db_subject_curs, subject, doc::_db) {
        regx << (i > 0 ? "|" : "") << subject.subject;
        i++;
    }ind_end;
    regx << (doc::_db.subjectns ? ").%" : ")");
    amc_vis.in = doc::_db.cmdline.in;
    (void)command::ctype_ReadStrptrMaybe(amc_vis, regx);
    return command::amc_vis_ToCmdline(amc_vis);
}

// Read what the page at LOC is about and return amc_vis's drawing of the access
// paths of those ctypes, with CMD set to the command line that produced it.  A word
// naming a ctype is a link to its page, so the graph is a way in.  The drawing is
// empty when the records name no ctype or namespace, which says there are no access
// paths to show.
tempstr doc::VisOut(algo::strptr loc, algo::cstring &cmd) {
    if (doc::CtypeQ(loc)) {
        doc::SubjectOne(Pathcomp(loc, ":LR"));
    } else {
        doc::SubjectRead(doc::AcrFlat(doc::SectionQuery(loc)));
    }
    bool have = doc::subject_N() > 0;
    tempstr ret;
    if (have) {
        cmd << VisCmdline();
        ret << doc::ToolOut(cmd);
    }
    return ret;
}

// Lay the access paths of the ctypes the page at LOC is about onto the page.  The
// drawing is preformatted, so it is poured line for line without wrapping.  A page
// about no ctype says so, because an empty drawing and an unasked one look alike.
void doc::RenderVis(algo::strptr loc) {
    tempstr cmd;
    tempstr out(doc::VisOut(loc, cmd));
    doc::EndRow();
    if (ch_N(out) > 0) {
        doc::PutNote(doc::Querytext(cmd));
        ind_beg(algo::Line_curs, line, out) {
            int i = 0;
            while (i < ch_N(line)) {
                int end = doc::WordEnd(line, i);
                algo::strptr word(line.elems + i, i32_Max(0, end - i));
                doc::FCtype *ctype = end > i ? doc::ind_ctype_Find(word) : NULL;
                algo::strptr text(end > i ? word : algo::strptr(line.elems + i, 1));
                int link = ctype ? doc::NewLink(tempstr() << "ctype:" << ctype->ctype) : 0;
                doc::Attr attr(link > 0 ? doc_Attr_underline : doc_Attr_plain);
                doc::PutText(text, attr, doc::Color(doc_Color_default), link);
                i += i32_Max(1, end - i);
            }
            doc::EndRow();
        }ind_end;
    } else {
        doc::PutNote("the records on this page name no ctype and no namespace");
    }
}

// Lay the two sections every page of records carries onto the page: the access paths
// of the ctypes it is about, and the code amc generated for them.  They are laid out
// once after every body that selects records.  A heading is drawn open or shut,
// because a reader who cannot see the code has no reason to open it.  A comptest's
// row brings its transcript, the file the test is checked against, beside the row
// (when it runs and costs) and the function (what it does).  A page of a whole table
// ends with the table and then its ctype, because the reader asked what is in the
// table and reaches for the schema second.  The prose a person wrote about the
// table opens the first of the two, then the table's ssimfile record, asked plainly because its
// closure would drag in the namespace, license and nstype.  Both folds start closed,
// because amc_vis and src_ed are the slow questions on a page of records.
void doc::RenderSection(algo::strptr loc) {
    tempstr query(doc::SectionQuery(loc));
    tempstr table(doc::Datassimfile(loc));
    if (doc::SectionQ(loc)) {
        doc::EndRow();
        doc::PutFoldhead("Access Paths", "access-paths", "-vis", doc::_db.vis);
        if (doc::_db.vis) {
            doc::RenderVis(loc);
        }
        doc::EndRow();
        doc::PutFoldhead(ch_N(doc::Sectionns(loc)) > 0 ? "Functions" : "Code", "code", "-code", doc::_db.code);
        if (doc::_db.code) {
            doc::SubjectRead(doc::AcrFlat(query));
            ind_beg(doc::_db_subject_curs, subject, doc::_db) {
                if (doc::_db.subjectns) {
                    PutCodefile(subject.subject);
                } else {
                    doc::RenderCodeOne(subject.subject);
                }
                doc::EndRow();
            }ind_end;
            doc::RenderFuncset(query);
        }
    }
    if (ch_N(table) > 0) {
        doc::EndRow();
        doc::PutFoldhead("Data", "data", "-data", doc::_db.data);
        if (doc::_db.data) {
            doc::RenderQuery(tempstr() << table << ":%");
        }
    }
    tempstr transcript(doc::Rectranscript(loc));
    if (ch_N(transcript) > 0) {
        doc::EndRow();
        doc::PutFoldhead("Transcript", "transcript", "", true);
        if (algo::FileQ(transcript)) {
            doc::ParseListingText(algo::FileToString(transcript, algo::FileFlags()), "text");
            doc::RenderDoc();
        } else {
            doc::PutNote(tempstr() << transcript << " has not been captured");
        }
    }
    if (doc::ReadRecfunc(loc)) {
        doc::EndRow();
        doc::PutFoldhead(doc::Rechead(loc), doc::Recanchor(loc), "", true);
        doc::RenderFuncsrcText();
    }
    tempstr whole(doc::Wholetable(doc::LocQuery(loc)));
    if (ch_N(whole) > 0) {
        tempstr prose(doc::Ssimdoc(whole));
        doc::EndRow();
        doc::PutFoldhead("Ssimfile", "ssimfile", "", true);
        if (ch_N(prose) > 0) {
            doc::ParseText(prose);
            doc::RenderDoc();
            doc::EndRow();
        }
        doc::RenderFlat(tempstr() << "dmmeta.ssimfile:" << whole);
    }
}

// Lay the access paths of the ctypes REGX names onto the page.  It is a page of its
// own, because a reader sometimes wants the drawing alone, such as a whole
// namespace's paths.
void doc::RenderAccesspath(algo::strptr regx) {
    command::amc_vis amc_vis;
    amc_vis.in = doc::_db.cmdline.in;
    (void)command::ctype_ReadStrptrMaybe(amc_vis, regx);
    tempstr cmd(command::amc_vis_ToCmdline(amc_vis));
    tempstr out(doc::ToolOut(cmd));
    doc::PutNote(doc::Querytext(cmd));
    ind_beg(algo::Line_curs, line, out) {
        doc::PutText(line, doc::Attr(doc_Attr_plain), doc::Color(doc_Color_default));
        doc::EndRow();
    }ind_end;
}
