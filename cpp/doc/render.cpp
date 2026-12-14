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
// Source: cpp/doc/render.cpp
//
// Turn the parsed blocks into cells on the page.  The layout follows a man page:
// headings at the left margin, body text indented under them, and a measure narrow
// enough to read in one eye movement.  It adds color, which roff cannot carry, for a
// code span, a link and a listing.  Everything works in cells, so a column is a cell
// and wrapping needs no notion of escapes or utf-8 tails, which stop at canvas.cpp.

#include "include/algo.h"
#include "include/doc.h"

// Return the substring of TEXT beginning at byte POS.
algo::strptr doc::RestFrom(algo::strptr text, int pos) {
    return algo::strptr(text.elems + pos, i32_Max(0, ch_N(text) - pos));
}

// Return the byte offset of the next MARK in IN at or after POS, or the length of IN
// when there is none, so an unterminated span renders as plain text to the end of the
// block and swallows no more of the document.
int doc::FindClose(algo::strptr in, int pos, algo::strptr mark) {
    int ret = ch_N(in);
    int i = pos;
    while (i + ch_N(mark) <= ch_N(in) && ret == ch_N(in)) {
        if (algo::strptr(in.elems + i, ch_N(mark)) == mark) {
            ret = i;
        }
        i++;
    }
    return ret;
}

// Record a link on TARGET and return its one-based index, or zero when a reader at a
// terminal cannot be taken to the target.  An http target is not recorded, because
// following it would launch a browser from a documentation reader.
int doc::NewLink(algo::strptr target) {
    bool external = StartsWithQ(target, "http:") || StartsWithQ(target, "https:") || StartsWithQ(target, "mailto:");
    int ret = 0;
    if (!external && ch_N(target) > 0) {
        doc::FLink &link = doc::link_Alloc();
        link.target = target;
        ret = i32(doc::link_N());
    }
    return ret;
}

// Render the markdown inline markup of IN into RUN, every cell carrying ATTR, COLOR and
// LINK unless the markup changes them.  The terminal's vocabulary applies: bold and
// emphasis are attributes, a code span is cyan, and a link is underlined text pointing
// at a record the reader can follow.  A link is one record however many spans its text
// has, and the span's own number marks a new link, which two adjacent links to the
// same target would not.
void doc::RenderInline(algo::strptr in, doc::Attr attr, doc::Color color, int link, doc::FRun &run) {
    doc::ReadInline(in);
    int ilink = 0;
    int idx = link;
    ind_beg(doc::_db_span_curs, span, doc::_db) {
        if (span.ilink != ilink) {
            ilink = span.ilink;
            idx = ilink > 0 ? doc::NewLink(span.target) : link;
        }
        doc::Attr spanattr(attr);
        spanattr.value |= span.bold ? doc_Attr_bold : 0;
        spanattr.value |= span.italic ? doc_Attr_italic : 0;
        spanattr.value |= ilink > 0 ? doc_Attr_underline : 0;
        doc::Color spancolor(span.code ? doc::Color(doc_Color_cyan) : color);
        doc::PutRunText(run, span.br ? algo::strptr("\n") : algo::strptr(span.text), spanattr, spancolor, idx);
    }ind_end;
}

// Work out where RUN breaks into lines of at most WIDTH cells, recording each line's
// first cell in RUN's break array.  A newline cell is an author's break and is always
// taken.  Other breaks go at a blank, and a word longer than the measure, a path or a
// long option, overhangs so a reader can still copy it.
void doc::WrapCompute(doc::FRun &run, int width) {
    brk_RemoveAll(run);
    brk_Alloc(run) = 0;
    int col = 0;
    int word = -1;
    frep_(i, ary_N(run)) {
        doc::Cell &cell = ary_qFind(run, i);
        bool blank = cell.ch == ' ';
        bool brk = cell.ch == '\n';
        word = blank || brk ? -1 : (word < 0 ? i32(i) : word);
        bool over = col >= width && !blank && !brk;
        bool cutable = over && word > brk_qFind(run, brk_N(run) - 1);
        if (brk) {
            brk_Alloc(run) = i32(i) + 1;
            col = 0;
            word = -1;
        } else if (cutable) {
            brk_Alloc(run) = word;
            col = i32(i) - word + 1;
        } else {
            col++;
        }
    }
}

// Return the number of cells on line ILINE of RUN.
static int LineN(doc::FRun &run, int iline) {
    i64 end = iline + 1 < brk_N(run) ? brk_qFind(run, iline + 1) : ary_N(run);
    return i32(end - brk_qFind(run, iline));
}

// Put line ILINE of RUN onto the page at column INDENT, without closing the row.
// Leading blanks of a wrapped line are dropped, since they are the space the
// line was broken at.
static void PutLine(doc::FRun &run, int iline, int indent) {
    int begin = brk_qFind(run, iline);
    int n = LineN(run, iline);
    while (n > 0 && (ary_qFind(run, begin).ch == ' ' || ary_qFind(run, begin).ch == '\n')) {
        begin++;
        n--;
    }
    while (n > 0 && ary_qFind(run, begin + n - 1).ch == '\n') {
        n--;
    }
    doc::PadTo(indent);
    doc::PutRun(run, begin, n);
}

// Lay RUN onto the page wrapped to WIDTH, with MARKER at INDENT on the first line and
// later lines starting under the marker's text.  With REPEAT the marker is drawn on
// every line.  A list bullet names the item once and continuation lines hang under
// its words.  A quotation's bar is an edge, and one that stopped after the first line
// would leave the rest looking like the prose around it.
void doc::WrapRun(doc::FRun &run, int indent, algo::strptr marker, int width, bool repeat DFLTVAL(false)) {
    doc::WrapCompute(run, width);
    frep_(iline, brk_N(run)) {
        doc::PadTo(indent);
        if (iline == 0 || repeat) {
            doc::PutRunOwn(marker);
        } else {
            doc::PutSpace(doc::MarkerWidth(marker));
        }
        PutLine(run, i32(iline), doc::RowWidth());
        doc::EndRow();
    }
}

// Put the plain text MARKER onto the page as unstyled cells.
void doc::PutRunOwn(algo::strptr marker) {
    int i = 0;
    while (i < ch_N(marker)) {
        u32 ch = 0;
        i = doc::Utf8Get(marker, i, ch);
        doc::PutCell(ch, doc::Attr(doc_Attr_plain), doc::Color(doc_Color_default), 0);
    }
}

// Return the number of cells the plain text MARKER occupies.
int doc::MarkerWidth(algo::strptr marker) {
    int ret = 0;
    int i = 0;
    while (i < ch_N(marker)) {
        u32 ch = 0;
        i = doc::Utf8Get(marker, i, ch);
        ret++;
    }
    return ret;
}

// Lay RUN onto the page at column INDENT, breaking only where the run itself carries a
// newline.  A code listing is poured and not wrapped, because rewrapping would change
// what the code means.
// Return the target of the heading of this page anchored at NAME, and the empty string
// when no heading of it is.  It answers about the page being drawn and not the tree, so
// a page documenting its flags under flag anchors links its usage block to them, and
// says nothing about a word that merely looks like a flag.
tempstr doc::Headanchor(algo::strptr name) {
    bool found = false;
    ind_beg(doc::_db_block_curs, block, doc::_db) {
        found = found || (block.blocktype == doc_Blocktype_heading && block.anchor == name);
    }ind_end;
    tempstr ret;
    if (found) {
        ret << "#" << name;
    }
    return ret;
}

void doc::PourRun(doc::FRun &run, int indent) {
    doc::PadTo(indent);
    frep_(i, ary_N(run)) {
        doc::Cell &cell = ary_qFind(run, i);
        if (cell.ch == '\n') {
            doc::EndRow();
            doc::PadTo(indent);
        } else {
            doc::PutCell(cell.ch, cell.attr, cell.color, cell.link);
        }
    }
    doc::EndRow();
}

// Drop the empty rows at the end of the page.
static void Trim() {
    while (doc::row_N() > 0 && doc::row_qFind(doc::row_N() - 1).n == 0) {
        doc::row_RemoveLast();
    }
}

// Leave exactly one empty row at the end of the page, and none while the page is still
// empty.  Blocks are separated by one blank line and each emits none of its own, so the
// separation is decided here.  Two headings in a row would otherwise take a blank line
// from the block above and another from the block below.
static void Gap() {
    Trim();
    if (doc::row_N() > 0) {
        doc::EndRow();
    }
}

// Return true when CELL is a column separator of a pipe table: dashes, with an
// optional colon at either end to state the column's justification.
static bool SepCellQ(algo::strptr cell) {
    algo::strptr trim = algo::Trimmed(cell);
    int ndash = 0;
    frep_(i, ch_N(trim)) {
        ndash += trim.elems[i] == '-' ? 1 : 0;
    }
    bool colon = ch_N(trim) > 0 && (trim.elems[0] == ':' || trim.elems[ch_N(trim) - 1] == ':');
    return ndash > 0 && ndash + (colon ? 1 : 0) >= ch_N(trim);
}

// Return the byte offset of the first cell of the table row LINE, past the pipe
// that opens it when the author wrote one.
int doc::RowBegin(algo::strptr line) {
    return ch_N(line) > 0 && line.elems[0] == '|' ? 1 : 0;
}

// Return the byte offset just past the last cell of the table row LINE, before the
// pipe that closes it when the author wrote one.
int doc::RowEnd(algo::strptr line) {
    return ch_N(line) > 0 && line.elems[ch_N(line) - 1] == '|' ? ch_N(line) - 1 : ch_N(line);
}

// Return true when byte offset I of the table row LINE ends a cell: the row's end,
// or a pipe that no backslash escapes.
bool doc::CellEndQ(algo::strptr line, int i) {
    bool escaped = i > 0 && line.elems[i - 1] == '\\';
    return i == doc::RowEnd(line) || (line.elems[i] == '|' && !escaped);
}

// Return the text of the table cell CELL as the reader sees it: trimmed, and each
// escaped pipe a plain pipe.  GFM unescapes a pipe in a cell before any inline
// parsing, so the rule holds inside a code span too.
tempstr doc::CellText(algo::strptr cell) {
    algo::strptr trim = algo::Trimmed(cell);
    tempstr ret;
    frep_(i, ch_N(trim)) {
        bool drop = trim.elems[i] == '\\' && i + 1 < ch_N(trim) && trim.elems[i + 1] == '|';
        if (!drop) {
            ret << trim.elems[i];
        }
    }
    return ret;
}

// Return true when every cell of the pipe table row LINE is a separator, which
// marks the row above as the header.  The row is dropped after that.
bool doc::SepRowQ(algo::strptr line) {
    int i = doc::RowBegin(line);
    int cell = i;
    bool ret = doc::RowEnd(line) > i;
    while (i <= doc::RowEnd(line)) {
        bool split = doc::CellEndQ(line, i);
        if (split) {
            ret = ret && SepCellQ(algo::strptr(line.elems + cell, i - cell));
            cell = i + 1;
        }
        i++;
    }
    return ret;
}

// Render every cell of the pipe table row LINE into its own run, tagged with its
// row and column.  The header row sets NCOL and later rows are cut to it, because a
// wider row would squeeze the named columns unreadably.
static void RenderRow(algo::strptr line, int irow, int &ncol) {
    int i = doc::RowBegin(line);
    int cell = i;
    int icol = 0;
    doc::Attr attr(irow == 0 ? doc_Attr_bold : doc_Attr_plain);
    while (i <= doc::RowEnd(line)) {
        bool split = doc::CellEndQ(line, i);
        if (split) {
            if (irow == 0 || icol < ncol) {
                doc::FRun &run = doc::run_Alloc();
                run.irow = irow;
                run.icol = icol;
                doc::RenderInline(doc::CellText(algo::strptr(line.elems + cell, i - cell)), attr, doc::Color(doc_Color_default), 0, run);
            }
            cell = i + 1;
            icol++;
        }
        i++;
    }
    ncol = irow == 0 ? icol : ncol;
}

// Choose how wide each column of the table prints so it fits AVAIL cells, and record
// the width on every run of the column.  Narrow columns keep their natural width
// while the widest wraps.
static void FitColumn(int ncol, int avail, doc::WidthAry &width) {
    frep_(icol, ncol) {
        ary_Alloc(width) = 1;
    }
    ind_beg(doc::_db_run_curs, run, doc::_db) {
        i32 &want = ary_qFind(width, run.icol);
        want = i32_Max(want, i32(ary_N(run)));
    }ind_end;
    int budget = avail - 3 * (ncol - 1);
    int total = 0;
    frep_(icol, ncol) {
        total += ary_qFind(width, icol);
    }
    int floor_w = i32_Min(8, i32_Max(1, budget / i32_Max(1, ncol)));
    bool progress = true;
    while (total > budget && progress) {
        int worst = -1;
        frep_(icol, ncol) {
            bool better = ary_qFind(width, icol) > floor_w && (worst < 0 || ary_qFind(width, icol) > ary_qFind(width, worst));
            worst = better ? i32(icol) : worst;
        }
        progress = worst >= 0;
        if (progress) {
            ary_qFind(width, worst) -= 1;
            total -= 1;
        }
    }
    ind_beg(doc::_db_run_curs, run, doc::_db) {
        run.width = ary_qFind(width, run.icol);
    }ind_end;
}

// Lay the pipe table TEXT onto the page, indented by INDENT and fitted to the
// measure.  The header separator row is dropped.
void doc::RenderTable(algo::strptr text, int indent) {
    doc::run_RemoveAll();
    int ncol = 0;
    int nrow = 0;
    ind_beg(algo::Line_curs, line, text) {
        algo::strptr body = algo::Trimmed(line);
        if (!doc::SepRowQ(body)) {
            RenderRow(body, nrow, ncol);
            nrow++;
        }
    }ind_end;
    doc::WidthAry width;
    if (ncol > 0 && nrow > 0) {
        FitColumn(ncol, doc::_db.width - indent, width);
        frep_(irow, nrow) {
            int depth = 1;
            ind_beg(doc::_db_run_curs, run, doc::_db) if (run.irow == irow) {
                doc::WrapCompute(run, run.width);
                depth = i32_Max(depth, i32(brk_N(run)));
            }ind_end;
            frep_(iline, depth) {
                int col = indent;
                frep_(icol, ncol) {
                    ind_beg(doc::_db_run_curs, run, doc::_db) if (run.irow == irow && run.icol == icol) {
                        if (iline < brk_N(run)) {
                            PutLine(run, i32(iline), col);
                        }
                    }ind_end;
                    col += ary_qFind(width, icol) + 3;
                }
                doc::EndRow();
            }
            if (irow == 0) {
                int col = indent;
                frep_(icol, ncol) {
                    doc::PadTo(col);
                    frep_(i, ary_qFind(width, icol)) {
                        doc::PutCell(0x2500, doc::Attr(doc_Attr_dim), doc::Color(doc_Color_default), 0);
                    }
                    col += ary_qFind(width, icol) + 3;
                }
                doc::EndRow();
            }
        }
    }
    doc::run_RemoveAll();
}

// Lay every parsed block onto the page, indented as a man page is: headings at the
// margin or inset two, body inset three, listings one step further.  Ordered items
// number from a running count, since the typed digits go stale on edits.
void doc::RenderDoc() {
    algo_lib::Regx section;
    algo_lib::Regx_ReadSql(section, doc::_db.cmdline.section, true);
    bool filter = ch_N(doc::_db.cmdline.section) > 0;
    bool show = !filter;
    int number = 0;
    bool listed = false;
    ind_beg(doc::_db_block_curs, block, doc::_db) {
        int level = block.level;
        bool heading = block.blocktype == doc_Blocktype_heading;
        bool item = block.blocktype == doc_Blocktype_bullet || block.blocktype == doc_Blocktype_number;
        if (heading && filter) {
            doc::FRun &plain = doc::run_Alloc();
            doc::RenderInline(block.text, doc::Attr(doc_Attr_plain), doc::Color(doc_Color_default), 0, plain);
            algo::tempstr flat;
            frep_(i, ary_N(plain)) {
                flat << char(ary_qFind(plain, i).ch);
            }
            show = algo_lib::Regx_Match(section, flat);
            doc::run_RemoveAll();
        }
        number = block.blocktype == doc_Blocktype_number ? number + 1 : 0;
        if (show) {
            int indent = 3 + 2 * level;
            if (item && listed) {
                Trim();
            } else {
                Gap();
            }
            listed = item;
            if (heading) {
                doc::FRun &run = doc::run_Alloc();
                doc::Attr attr(doc_Attr_bold);
                if (ch_N(block.anchor) > 0) {
                    doc::PutAnchor(block.anchor);
                }
                doc::RenderInline(block.text, attr, doc::Color(doc_Color_amber), 0, run);
                doc::WrapRun(run, level <= 2 ? 0 : 2 * (level - 2), "", doc::_db.width);
            } else if (block.blocktype == doc_Blocktype_code) {
                if (ch_N(block.cmd) > 0) {
                    doc::PutNote(doc::Querytext(block.cmd));
                }
                doc::FRun &run = doc::run_Alloc();
                doc::Highlight(block.lang, block.text, run);
                doc::_db.listtop = doc::block_N() == 1 ? i32(doc::row_N()) : doc::_db.listtop;
                doc::PourRun(run, 6);
            } else if (block.blocktype == doc_Blocktype_table) {
                doc::RenderTable(block.text, 3);
            } else if (block.blocktype == doc_Blocktype_rule) {
                doc::PadTo(3);
                frep_(i, i32_Max(1, doc::_db.width - 6)) {
                    doc::PutCell(0x2500, doc::Attr(doc_Attr_dim), doc::Color(doc_Color_default), 0);
                }
                doc::EndRow();
            } else if (block.blocktype == doc_Blocktype_figure) {
                // A terminal draws no picture, so a figure is its caption set apart as a quote.
                doc::FRun &run = doc::run_Alloc();
                tempstr caption;
                caption << "Figure: " << block.text;
                doc::RenderInline(caption, doc::Attr(doc_Attr_dim), doc::Color(doc_Color_default), 0, run);
                doc::WrapRun(run, 3, "│ ", doc::_db.width - 5, true);
            } else if (block.blocktype == doc_Blocktype_quote) {
                doc::FRun &run = doc::run_Alloc();
                doc::Attr attr(doc_Attr_dim);
                doc::RenderInline(block.text, attr, doc::Color(doc_Color_default), 0, run);
                doc::WrapRun(run, 3, "│ ", doc::_db.width - 5, true);
            } else if (item) {
                doc::FRun &run = doc::run_Alloc();
                algo::tempstr marker;
                if (block.blocktype == doc_Blocktype_number) {
                    marker << number << ". ";
                } else {
                    marker << "•  ";
                }
                doc::RenderInline(block.text, doc::Attr(doc_Attr_plain), doc::Color(doc_Color_default), 0, run);
                doc::WrapRun(run, indent, marker, doc::_db.width - indent - doc::MarkerWidth(marker));
            } else {
                doc::FRun &run = doc::run_Alloc();
                doc::RenderInline(block.text, doc::Attr(doc_Attr_plain), doc::Color(doc_Color_default), 0, run);
                doc::WrapRun(run, 3, "", doc::_db.width - 3);
            }
            doc::run_RemoveAll();
        }
    }ind_end;
    Trim();
}

// Return the line NAME names, or zero when it names none.  A line anchor is `L` and
// the number, which a browser also resolves itself, and the letter keeps `2-the-thing`
// from reading as a line.
static int NumberOf(algo::strptr name) {
    bool tagged = ch_N(name) > 1 && name.elems[0] == 'L';
    algo::strptr digit = tagged ? doc::RestFrom(name, 1) : algo::strptr();
    bool digits = ch_N(digit) > 0;
    frep_(i, ch_N(digit)) {
        digits = digits && digit.elems[i] >= '0' && digit.elems[i] <= '9';
    }
    return digits ? algo::ParseI32(digit, 0) : 0;
}

// Record the anchor SLUG at the row about to be laid out, so a link naming it can be
// followed here.  A document's headings and a generated section's pane entries both
// arrive here.
void doc::PutAnchor(algo::strptr slug) {
    doc::FAnchor &anchor = doc::anchor_Alloc();
    anchor.anchor = slug;
    anchor.row = i32(doc::row_N());
}

// Return the row the anchor NAME was laid out on, or -1 when the page carries no
// such anchor.  An `L` and a number names a line of a listing, as `listbase` says.  A
// partial match is not a number, so the anchor `2-the-thing` stays a heading.
int doc::AnchorRow(algo::strptr name) {
    int line = NumberOf(name);
    int at = doc::_db.listtop + line - i32(doc::_db.listbase);
    bool listed = line > 0 && doc::_db.listtop >= 0 && at < i32(doc::row_N());
    int ret = listed ? at : -1;
    if (line == 0) {
        ind_beg(doc::_db_anchor_curs, anchor, doc::_db) {
            if (anchor.anchor == name) {
                ret = anchor.row;
            }
        }ind_end;
    }
    return ret;
}

// Lay the pane of the page at LOC onto the page, above the body.  The pane is drawn
// before the body, so it holds what is known by then; a browser builds it later.
static void RenderNav(algo::strptr loc) {
    tempstr nav(doc::NavText(loc, false));
    if (ch_N(nav) > 0) {
        doc::ParseText(nav);
        doc::RenderDoc();
        doc::EndRow();
    }
}

// Lay the markdown document at PATH onto the page, naming the file on the first
// row.  A README ends with the listing of its directory, read off dev.gitfile.
//
// The file name is there because a key does not say what it resolved to.  Other
// documents the key matched are named at the foot, as links.
static void RenderFile(algo::strptr path) {
    doc::PutText(path, doc::Attr(doc_Attr_dim), doc::Color(doc_Color_default));
    doc::EndRow();
    doc::ParseFile(path);
    RenderNav(path);
    tempstr intro(doc::IntroText(path));
    doc::ParseFile(path);
    if (ch_N(intro) > 0) {
        doc::ParseText(doc::Withintro(algo::FileToString(path, algo::FileFlags()), intro));
    }
    doc::RenderDoc();
    if (doc::FootdirQ(path)) {
        doc::RenderDir(tempstr() << Pathcomp(path, "/RL") << "/", path);
    }
}

// Lay the foot of the page about the document at PATH onto it: the link to the
// internals of its namespace, and the other documents the key matched.
static void RenderFoot(algo::strptr path) {
    tempstr foot(doc::InternalsText(path));
    if (ch_N(foot) > 0) {
        doc::ParseText(foot);
        doc::RenderDoc();
    }
    bool head = doc::c_match_N() > 1 && path == algo::strptr(doc::c_match_qFind(0).gitfile);
    if (head) {
        int i = 0;
        ind_beg(doc::_db_c_match_curs, readmefile, doc::_db) {
            if (i == 1) {
                doc::EndRow();
                doc::PutText("   see also", doc::Attr(doc_Attr_dim), doc::Color(doc_Color_default));
                doc::EndRow();
            }
            if (i > 0) {
                tempstr target;
                target << "/" << readmefile.gitfile;
                doc::PutText("      ", doc::Attr(doc_Attr_plain), doc::Color(doc_Color_default));
                doc::PutText(readmefile.gitfile, doc::Attr(doc_Attr_underline), doc::Color(doc_Color_default), doc::NewLink(target));
                doc::EndRow();
            }
            i++;
        }ind_end;
    }
}

// Lay the page of what the key KEY could have meant onto the page, and record the key
// as the location the reader is on.  The reader picks a candidate with Enter.
void doc::RenderMatch(algo::strptr key) {
    tempstr page(key);
    doc::CanvasClear();
    ch_RemoveAll(doc::_db.navfunc);
    doc::_db.page = page;
    doc::_db.p_out = NULL;
    doc::ParseText(doc::MatchText(page));
    doc::RenderDoc();
    doc::LocateLink();
}

// Lay the location LOC onto the page, and record it as the one the reader is on.
// dev.docpage rows bind a word before the colon to the function that draws it.  The
// links are located after the layout, because wrapping moves text.  LOC may point
// into doc.FDb.page, when the reader draws the page it shows, so the function copies
// it first: a cstring assigned from a view of itself aborts with algo.tary_alias.
void doc::RenderPage(algo::strptr loc) {
    tempstr page(loc);
    doc::CanvasClear();
    doc::_db.page = page;
    doc::FDocpage *docpage = doc::Docpage(page);
    doc::_db.p_out = NULL;
    bool file = !docpage && !doc::DirQ(page);
    if (doc::RecpageQ(page) || doc::GistQ(page)) {
        RenderNav(page);
    }
    if (docpage) {
        (*docpage->step)();
    } else if (doc::DirQ(page)) {
        doc::RenderDir(page, "");
    } else {
        RenderFile(page);
    }
    if (doc::FoldQ(page)) {
        doc::RenderSection(page);
    }
    if (file) {
        RenderFoot(page);
    }
    doc::LocateLink();
}
