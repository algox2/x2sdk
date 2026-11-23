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
// Source: cpp/doc/gist.cpp
//
// A table that a dmmeta.gstatic names is compiled into a program, and when the
// program's ctype has a hook, amc binds each row to a function: the row `gen:prep_ctype`
// of amcdb.gen is the function amc.gen_prep_ctype.  The row's author wrote one line
// and the function's author wrote the comment above it, so together they document
// the thing the row names, and the whole table is a document with a section per row.
// The gist page is that document, written as markdown and parsed like every
// document, so both devices draw the same text.

#include "include/algo.h"
#include "include/doc.h"

// Return true when LOC names the gist of a selection.
bool doc::GistQ(algo::strptr loc) {
    return doc::ViewWord(loc) == "gist";
}

// Point every ctype at its field of reftype Base, the one naming the ctype it
// projects.  A program's ctype carries the table's ctype as its Base field, whose
// name its author chose (amc.FBasepool calls it msghdr), so the reftype identifies it.
void doc::BaseRead() {
    ind_beg(doc::_db_field_curs, field, doc::_db) {
        doc::FCtype *ctype = field.reftype == "Base" ? doc::ind_ctype_Find(doc::ctype_Get(field)) : NULL;
        if (ctype) {
            ctype->c_base = &field;
        }
    }ind_end;
}

// Return the table whose rows the program ctype CTYPE holds a projection of, and NULL when
// CTYPE projects no table.
doc::FSsimfile *doc::Basessimfile(algo::strptr ctype) {
    doc::FCtype *proj = doc::ind_ctype_Find(ctype);
    doc::FField *base = proj ? proj->c_base : NULL;
    return base ? doc::ind_ssimfile_ctype_Find(base->arg) : NULL;
}

// Record, for every table whose rows a program binds to functions, the gstatic that
// binds them, and on each gstatic the hook fields of its ctype.  amc gives each row
// one function per hook field, so a table with no hook is a list of constants.  A
// gstatic names a field whose ctype is the program's projection of the table.  A
// table compiled into two programs is bound by the one with hooks.
void doc::GstaticRead() {
    ind_beg(doc::_db_field_curs, field, doc::_db) {
        bool hook = field.reftype == "Hook";
        ind_beg(doc::_db_gstatic_curs, gstatic, doc::_db) {
            doc::FField *proj = hook ? doc::ind_field_Find(gstatic.field) : NULL;
            if (proj && proj->arg == doc::ctype_Get(field)) {
                doc::c_hook_Insert(gstatic, field);
            }
        }ind_end;
    }ind_end;
    ind_beg(doc::_db_gstatic_curs, gstatic, doc::_db) {
        doc::FField *proj = doc::ind_field_Find(gstatic.field);
        doc::FSsimfile *ssimfile = proj ? doc::Basessimfile(proj->arg) : NULL;
        if (ssimfile && doc::c_hook_N(gstatic) > 0) {
            ssimfile->p_gstatic = &gstatic;
        }
    }ind_end;
}

// Return the gstatic binding the rows of the table TABLE to functions, and NULL when no
// program does.
doc::FGstatic *doc::Tablegstatic(algo::strptr table) {
    doc::FSsimfile *ssimfile = doc::ind_ssimfile_Find(table);
    return ssimfile ? ssimfile->p_gstatic : NULL;
}

// Return the gist location of the selection QUERY, and the empty string when QUERY selects
// rows of no table that a program binds to functions.
tempstr doc::Gistloc(algo::strptr query) {
    tempstr ret;
    if (doc::Tablegstatic(Pathcomp(query, ":LL"))) {
        ret << "gist:" << query;
    }
    return ret;
}

// Ask src_ed for the functions the records QUERY selects stand for, and hold each
// in doc.FDb.gist under its record, replacing an earlier selection, with the command
// line in doc.FDb.gistcmd.  src_ed reports each function with the acr key that
// caused it (`amcdb.gen:prep_ctype`), so one question answers for the whole
// selection.  A row with several hooks has several functions under one key.
void doc::GistRead(algo::strptr query) {
    command::src_ed src;
    src.in = doc::_db.cmdline.in;
    command::where_Alloc(src) << "srcblocktype:func";
    command::where_Alloc(src) << "acrkey:" << query;
    command::field_Alloc(src) << "srcblock,name,protoline,acrkey,body";
    doc::gist_RemoveAll();
    doc::gistrec_RemoveAll();
    doc::_db.gistcmd = command::src_ed_ToCmdline(src);
    tempstr out(doc::ToolOut(doc::_db.gistcmd));
    ind_beg(algo::Line_curs, line, out) {
        dev::Srcblock block;
        if (dev::Srcblock_ReadStrptrMaybe(block, line) && ch_N(block.acrkey) > 0) {
            doc::FGist &gist = doc::gist_Alloc();
            gist.gist = block.name;
            gist.src = gitfile_Get(block);
            gist.line = u32(block.protoline);
            gist.endline = u32(block.protoline + algo::NLine(block.body) - 1);
            gist.p_gistrec = &doc::ind_gistrec_GetOrCreate(block.acrkey);
            (void)doc::gist_XrefMaybe(gist);
        }
    }ind_end;
}

// Return the comment above the function GIST as markdown followed by an empty line,
// or the empty string when the function has no comment.  The comment markers come
// off and the text is escaped as a row's comment is, so `<ns>` stays a name and a
// line opening with `#` stays a line.  A line indented past the marker stays
// indented, which keeps an example a listing.
static tempstr GistComment(doc::FGist &gist) {
    tempstr text(algo::FileQ(gist.src) ? algo::FileToString(gist.src, algo::FileFlags()) : tempstr());
    int top = doc::CommentTop(text, i32(gist.line));
    tempstr block(doc::Lines(text, top, i32(gist.line) - 1));
    tempstr plain;
    ind_beg(algo::Line_curs, line, block) {
        algo::strptr rest = doc::RestFrom(line, doc::SkipSpace(line, 0) + 2);
        plain << (StartsWithQ(rest, " ") ? doc::RestFrom(rest, 1) : rest) << eol;
    }ind_end;
    tempstr ret;
    doc::PutPlain(ret, plain);
    if (ch_N(ret) > 0) {
        ret << eol;
    }
    return ret;
}

// Append the section of one record to OUT.  LINE is the record as acr printed it,
// and TABLE is the table it was selected from.  The heading is the record's key,
// which the pane lists and a link carries.  The row's comment is the lead, then the
// comment of each function, each followed by the function's name leading to its
// source.
static void PutGistrec(algo::cstring &out, algo::strptr table, algo::strptr line) {
    algo::Tuple tuple;
    bool row = algo::Tuple_ReadStrptrMaybe(tuple, line) && tuple.head.value == table
        && attrs_N(tuple) > 0;
    tempstr key(row ? algo::strptr(attrs_qFind(tuple, 0).value) : algo::strptr());
    doc::FGistrec *gistrec = row ? doc::ind_gistrec_Find(tempstr() << table << ":" << key) : NULL;
    algo::strptr comment = row ? algo::attr_GetString(tuple, "comment") : algo::strptr();
    if (row) {
        doc::PutSecthead(out, key, key);
    }
    if (ch_N(comment) > 0) {
        doc::PutPlain(out, comment);
        out << eol;
    }
    if (gistrec) {
        ind_beg(doc::gistrec_zd_gist_curs, gist, *gistrec) {
            out << GistComment(gist);
            out << "[" << gist.gist << "](func:" << gist.gist << ")" << eol << eol;
        }ind_end;
    }
}

// Return the gist of the selection QUERY as markdown, and the empty string when QUERY
// selects rows of no table that a program binds to functions.  The title is the table
// and what its ctype says it is; the sections follow in the table's row order.
tempstr doc::GistText(algo::strptr query) {
    algo::strptr table = Pathcomp(query, ":LL");
    doc::FSsimfile *ssimfile = doc::Tablegstatic(table) ? doc::ind_ssimfile_Find(table) : NULL;
    doc::FCtype *ctype = ssimfile ? doc::ind_ctype_Find(ssimfile->ctype) : NULL;
    tempstr ret;
    if (ssimfile) {
        GistRead(query);
        tempstr out(doc::AcrFlat(query));
        ret << "## " << table;
        if (ctype && ch_N(ctype->comment) > 0) {
            ret << ": " << ctype->comment;
        }
        ret << eol << "<a href=\"#" << table << "\"></a>" << eol << eol;
        ind_beg(algo::Line_curs, line, out) {
            PutGistrec(ret, table, line);
        }ind_end;
    }
    return ret;
}

// Lay the gist at the location LOC onto the page.
void doc::RenderGist(algo::strptr loc) {
    tempstr text(doc::GistText(doc::LocQuery(loc)));
    if (ch_N(text) > 0) {
        doc::ParseText(text);
        doc::RenderDoc();
    } else {
        doc::PutNote(tempstr() << doc::LocQuery(loc) << " selects rows of no table a program binds to functions");
    }
}
