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
// Source: cpp/doc/canvas.cpp
//
// The page as a grid of cells, and the one place that turns cells into escapes.  A
// cell carries a character, a style, a color and its link.  The painter emits a
// sequence only where the style changes, so no code tracks which off-code cancels
// which.  A column is a cell, so widths are exact by counting.  An overlay (the
// selected link, search hits) is a style applied at paint time and stored nowhere.

#include "include/algo.h"
#include "include/doc.h"

// Drop the page: its cells, its rows and its links.
void doc::CanvasClear() {
    doc::cell_RemoveAll();
    doc::row_RemoveAll();
    doc::link_RemoveAll();
    doc::anchor_RemoveAll();
    doc::_db.rowbegin = 0;
    doc::_db.listtop = -1;
    doc::_db.listbase = 1;
}

// Append one cell to the row being built.
void doc::PutCell(u32 ch, doc::Attr attr, doc::Color color, int link) {
    doc::Cell &cell = doc::cell_Alloc();
    cell.ch = ch;
    cell.attr = attr;
    cell.color = color;
    cell.link = link;
}

// Close the row being built and start the next one.  Trailing blanks are dropped,
// because table padding would otherwise leave trailing whitespace in a capture and a
// wide selection on screen.
void doc::EndRow() {
    while (doc::cell_N() > doc::_db.rowbegin && doc::cell_qFind(doc::cell_N() - 1).ch == ' ') {
        doc::cell_RemoveLast();
    }
    doc::Row &row = doc::row_Alloc();
    row.begin = doc::_db.rowbegin;
    row.n = i32(doc::cell_N() - doc::_db.rowbegin);
    doc::_db.rowbegin = i32(doc::cell_N());
}

// Return the number of cells already in the row being built.
int doc::RowWidth() {
    return i32(doc::cell_N() - doc::_db.rowbegin);
}

// Append N blank cells to the row being built.
void doc::PutSpace(int n) {
    frep_(i, n) {
        doc::PutCell(' ', doc::Attr(doc_Attr_plain), doc::Color(doc_Color_default), 0);
    }
}

// Append blanks until the row being built is COL cells wide.
void doc::PadTo(int col) {
    doc::PutSpace(i32_Max(0, col - doc::RowWidth()));
}

// Decode the utf-8 sequence of TEXT at POS into CH and return the offset just past
// it.  A byte that starts no valid sequence passes through as itself, so malformed
// input garbles one character and keeps the scan in step.
int doc::Utf8Get(algo::strptr text, int pos, u32 &ch) {
    int len = algo::Utf8SeqLen(text, pos);
    int ret = pos + i32_Max(1, len);
    ch = u8(text.elems[pos]);
    if (len == 2) {
        ch = ((ch & 0x1f) << 6) | (u8(text.elems[pos + 1]) & 0x3f);
    } else if (len == 3) {
        ch = ((ch & 0x0f) << 12) | ((u8(text.elems[pos + 1]) & 0x3f) << 6) | (u8(text.elems[pos + 2]) & 0x3f);
    } else if (len == 4) {
        ch = ((ch & 0x07) << 18) | ((u8(text.elems[pos + 1]) & 0x3f) << 12)
            | ((u8(text.elems[pos + 2]) & 0x3f) << 6) | (u8(text.elems[pos + 3]) & 0x3f);
    }
    return i32_Min(ret, ch_N(text));
}

// Append the characters of TEXT to RUN, all carrying the same style.
void doc::PutRunText(doc::FRun &run, algo::strptr text, doc::Attr attr, doc::Color color, int link) {
    int i = 0;
    while (i < ch_N(text)) {
        u32 ch = 0;
        i = doc::Utf8Get(text, i, ch);
        doc::Cell &cell = ary_Alloc(run);
        cell.ch = ch;
        cell.attr = attr;
        cell.color = color;
        cell.link = link;
    }
}

// Append cells BEGIN through BEGIN+N of RUN to the row being built.
void doc::PutRun(doc::FRun &run, int begin, int n) {
    frep_(i, n) {
        doc::Cell &src = ary_qFind(run, begin + i);
        doc::PutCell(src.ch, src.attr, src.color, src.link);
    }
}

// Encode the code point CH as utf-8 and append it to OUT.
void doc::PrintUtf8(u32 ch, algo::cstring &out) {
    if (ch < 0x80) {
        out << char(ch);
    } else if (ch < 0x800) {
        out << char(0xc0 | (ch >> 6)) << char(0x80 | (ch & 0x3f));
    } else if (ch < 0x10000) {
        out << char(0xe0 | (ch >> 12)) << char(0x80 | ((ch >> 6) & 0x3f)) << char(0x80 | (ch & 0x3f));
    } else {
        out << char(0xf0 | (ch >> 18)) << char(0x80 | ((ch >> 12) & 0x3f));
        out << char(0x80 | ((ch >> 6) & 0x3f)) << char(0x80 | (ch & 0x3f));
    }
}

// Append to OUT the escape sequence that puts a terminal into style ATTR and color
// COLOR.  It opens with a reset, so the result is independent of earlier styling and
// the painter can emit one wherever two adjacent cells differ.  Emphasis paints dim
// and never italic, because SGR 3 is italic on some terminals and reverse video on
// others, and reverse reads as an error.  Colors are 256-palette indices, which give
// a record's type tag, attribute names and values distinct colors that eight cannot.
static void PrintStyle(doc::Attr attr, doc::Color color, algo::cstring &out) {
    bool faint = (attr.value & (doc_Attr_dim | doc_Attr_italic)) != 0;
    out << "\033[0";
    out << (attr.value & doc_Attr_bold ? ";1" : "");
    out << (faint ? ";2" : "");
    out << (attr.value & doc_Attr_underline ? ";4" : "");
    out << (attr.value & doc_Attr_reverse ? ";7" : "");
    if (color.value != doc_Color_default) {
        out << ";38;5;" << i32(color.value);
    }
    out << "m";
}

// Append the characters of TEXT to the row being built, all carrying the same
// style and all belonging to LINK, which defaults to no link at all.
void doc::PutText(algo::strptr text, doc::Attr attr, doc::Color color, int link DFLTVAL(0)) {
    int i = 0;
    while (i < ch_N(text)) {
        u32 ch = 0;
        i = doc::Utf8Get(text, i, ch);
        doc::PutCell(ch, attr, color, link);
    }
}

// Record where each link's first cell landed, so the reader can reach a link
// without searching the page.  Position is unknown while a link renders, because
// wrapping moves text and table cells are wrapped one at a time then printed by
// column.  Reading the finished page settles both.
void doc::LocateLink() {
    frep_(irow, doc::row_N()) {
        doc::Row &row = doc::row_qFind(irow);
        frep_(icol, row.n) {
            doc::Cell &cell = doc::cell_qFind(row.begin + icol);
            bool first = cell.link > 0 && doc::link_qFind(cell.link - 1).row == 0 && doc::link_qFind(cell.link - 1).col == 0;
            if (first) {
                doc::link_qFind(cell.link - 1).row = i32(irow);
                doc::link_qFind(cell.link - 1).col = i32(icol);
            }
        }
    }
}

// Return true when an occurrence of the searched text begins at column ICOL of row
// IROW.  The reader steps by this test, and HitQ is the painter's, which wants
// every covered cell.
bool doc::HitStartQ(int irow, int icol) {
    algo::strptr find = doc::_db.find;
    doc::Row &row = doc::row_qFind(irow);
    bool ret = ch_N(find) > 0 && icol + ch_N(find) <= row.n;
    for (int i = 0; i < ch_N(find) && ret; i++) {
        ret = doc::cell_qFind(row.begin + icol + i).ch == u32(u8(find.elems[i]));
    }
    return ret;
}

// Return true when the cell at column ICOL of row IROW falls inside an occurrence of
// the searched text.  It compares the row's characters, not the painted output, so a
// match that straddles two styles is one match.
bool doc::HitQ(int irow, int icol) {
    algo::strptr find = doc::_db.find;
    doc::Row &row = doc::row_qFind(irow);
    bool ret = false;
    int begin = i32_Max(0, icol - ch_N(find) + 1);
    for (int at = begin; at <= icol && !ret; at++) {
        bool fits = ch_N(find) > 0 && at + ch_N(find) <= row.n;
        bool same = fits;
        for (int i = 0; i < ch_N(find) && same; i++) {
            same = doc::cell_qFind(row.begin + at + i).ch == u32(u8(find.elems[i]));
        }
        ret = same;
    }
    return ret;
}

// Paint row IROW into OUT, drawing every cell of link SELECT and every search hit
// in reverse.  NCOL is the number of cells there is room for, or zero for all.
// SELECT is the one-based index of the selected link, or zero.  The hit the reader
// stands on is also bold, so four highlights show which one the arrows leave.  The
// overlay is applied here and modifies no cell, so a selection move is a repaint.
// Only the painter makes escape sequences, so no code upstream reasons about nesting.
// NCOL cuts a row at the window's edge, because a wider row wraps and a frame taller
// than the window scrolls on every paint.  The plain-text path passes zero.
void doc::PaintRow(int irow, int select, algo::cstring &out, int ncol DFLTVAL(0)) {
    doc::Row &row = doc::row_qFind(irow);
    doc::Attr attr(doc_Attr_plain);
    doc::Color color(doc_Color_default);
    bool styled = false;
    frep_(i, ncol > 0 ? i32_Min(row.n, ncol) : row.n) {
        doc::Cell &cell = doc::cell_qFind(row.begin + i);
        doc::Attr want = cell.attr;
        want.value |= (select > 0 && cell.link == select) ? doc_Attr_reverse : 0;
        bool hit = doc::HitQ(irow, i);
        bool here = hit && irow == doc::_db.hitrow && i >= doc::_db.hitcol && i < doc::_db.hitcol + ch_N(doc::_db.find);
        want.value |= hit ? doc_Attr_reverse : 0;
        want.value |= here ? doc_Attr_bold : 0;
        bool change = !styled || want != attr || cell.color != color;
        if (doc::_db.color && change) {
            attr = want;
            color = cell.color;
            styled = true;
            PrintStyle(attr, color, out);
        }
        doc::PrintUtf8(cell.ch, out);
    }
    if (doc::_db.color && styled) {
        out << "\033[0m";
    }
}

// Paint every row of the page into OUT, one line each.
void doc::PaintPage(algo::cstring &out) {
    frep_(irow, doc::row_N()) {
        doc::PaintRow(i32(irow), 0, out);
        out << eol;
    }
}
