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
// Target: lib_tui (lib) -- Full-screen terminal scenes: a tree of boxes and text rebuilt each frame, laid out, and painted as a cell diff
// Exceptions: yes
// Source: cpp/lib_tui/lib_tui.cpp
//
// An app draws a frame the way a React component renders: it builds the whole
// scene again from its state, and the library works out what changed on the
// screen.  The scene is a tree of nodes in _db.node, index 0 the root, built
// between BeginFrame and EndFrame:
//   box    lays out its children left to right (row) or top to bottom; a child
//          takes size cells along that axis, or a flex share of what is left
//          any node may draw a border, a frame with its title in the top
//          edge, or a rule, a line along its top edge with its title at
//          the left, and a separator, a line down its right edge, and a
//          head row (head), hint items painted gray on its first row inside,
//          above what it holds
//   text   lines with SGR escapes for color, wrapped or cut, scrolled so that
//          its selected line (sel) shows, or following its end; its hot line
//          paints as the selected one wherever it scrolls, and the text its
//          mark matches (FindMatch) on a background of its own
//          (LineShownQ tells whether a line shows, LineRow where a line
//          starts, TopRow and EdgeLine where the node shows); its lines
//          come as a whole text each frame (Text), or as splices that
//          outlive frames (Lines, SpliceLines), for a text of many lines
//   input  the line lib_rl edits, with its prompt and the cursor, on one row
//          scrolled sideways, or wrapped over its rows
// EndFrame lays the tree out over the terminal, paints it into back, a grid of
// cells, writes to the terminal each run of cells that differs from front,
// what the terminal shows, and copies back to front.  A text node's scroll
// state keeps its lines, the rows each takes and their running sum
// (MeasureLines); a splice measures again only the lines it put in, a paint
// finds its top line by a binary search of the sum and walks only the lines
// it shows, so a frame costs the screen and the lines changed, never the
// length of the text.  A Text node's text is spliced in by the lines it
// starts and ends with in common with the last one (SetScrollText).  A text
// node that follows no end keeps the line at its top across a splice, so a
// change above the rows shown moves none of them.
// Node ids stay the same from frame to frame, so state that outlives a frame
// hangs on them: the focus (_db.focus) and where each text node is scrolled
// (_db.scroll).  The app holds every other state, so a frame is a function of
// the app's state.
// Keys: Begin puts the terminal in raw mode, with signals off, and registers
// standard input, and a pipe its SIGWINCH handler writes (_db.winch), whose
// report calls the input hook too, so a resize wakes the app as a key does
// (ResizedQ then says so); the app sets _db.iohook.callback, calls ReadInput from a
// step, takes each key with NextKey, keeps the keys it binds, and gives the
// rest to HandleKey: Ctrl-F zooms the focused node to the whole screen with no
// border, so the terminal selects its text, its head row naming the keys;
// in zoom Esc or Ctrl-F returns, v opens the text in the editor, the scroll
// keys scroll it (Up, Down, PgUp or M-v, PgDn or C-v or Space, Home or ^,
// End or $),
// and no other key acts; an app that binds its own keys names them in
// _db.zoomhint, which then heads zoom, and moves with ScrollFocus
// and EditFocus.  An app may show one more node in
// zoom, below the zoomed one (_db.zoomwith), such as its command window, and
// give it the focus; then keys go to that node, and Esc hides it.  Out of zoom, v opens a focused text
// in the editor too, Ctrl-L repaints every cell, the scroll keys scroll the
// focused text node, or the node an input names in target, and any other key
// goes to lib_rl, which edits the input line.  A lone Esc is a key once no
// byte follows it within 30 ms.  Begin turns bracketed paste on: a paste comes
// as one paste key, never as keys, and its text (PasteText) goes into the
// input line sanitized (lib_rl::ApplyPaste).  A terminal that sends a paste
// unmarked sends it in one read, and a read holding a line break among text
// is one paste_bare key too (TakeChunk).
// prlog lines go to _db.logline while the library holds the terminal, or
// runs headless: BeginHeadless takes no terminal, EndFrame paints back alone,
// which BackRow reads, and the app queues the keys itself (QueueKey).
// A cell's attr, a lib_tui.Attr, holds its colors and flags; 0 is the
// terminal's default.

#include "include/algo.h"
#include "include/lib_tui.h"
#include "include/lib_rl.h"
#include <sys/ioctl.h>
#include <termios.h>
#include <poll.h>
#include <signal.h>
#include <fcntl.h>


// -----------------------------------------------------------------------------

// Append code point CP to OUT as UTF-8.
static void AppendUtf8(cstring &out, u32 cp) {
    if (cp < 0x80) {
        out << char(cp);
    } else if (cp < 0x800) {
        out << char(0xc0 | (cp >> 6)) << char(0x80 | (cp & 0x3f));
    } else if (cp < 0x10000) {
        out << char(0xe0 | (cp >> 12)) << char(0x80 | ((cp >> 6) & 0x3f)) << char(0x80 | (cp & 0x3f));
    } else {
        out << char(0xf0 | (cp >> 18)) << char(0x80 | ((cp >> 12) & 0x3f)) << char(0x80 | ((cp >> 6) & 0x3f))
            << char(0x80 | (cp & 0x3f));
    }
}

// Return the attribute of foreground color FG and background BG, each 0 for
// the terminal's default or 1 + a 256-color index, bold when BOLD, reversed
// when REVERSE.
lib_tui::Attr lib_tui::MakeAttr(u32 fg, u32 bg, bool bold, bool reverse) {
    lib_tui::Attr ret;
    fg_Set(ret, fg);
    bg_Set(ret, bg);
    bold_Set(ret, bold);
    reverse_Set(ret, reverse);
    return ret;
}

// Append to OUT the SGR parameter that sets color COLOR (1 + an index, never 0)
// as a foreground (BASE 30) or a background (BASE 40).  One of the 16 ANSI
// colors paints as the 256-color index lib_tui.FDb.xterm gives it, when not 0.
static void AppendColor(cstring &out, u32 color, int base) {
    u32 index = color - 1;
    if (index < 16 && lib_tui::_db.xterm_elems[index] != 0) {
        index = lib_tui::_db.xterm_elems[index];
    }
    if (index < 8) {
        out << ";" << base + int(index);
    } else if (index < 16) {
        out << ";" << base + 60 + int(index) - 8;
    } else {
        out << ";" << base + 8 << ";5;" << index;
    }
}

// Return the SGR escape that sets ATTR, from the terminal's default.
static tempstr SgrText(lib_tui::Attr attr) {
    tempstr ret;
    ret << "\033[0";
    if (bold_Get(attr)) {
        ret << ";1";
    }
    if (dim_Get(attr)) {
        ret << ";2";
    }
    if (underline_Get(attr)) {
        ret << ";4";
    }
    if (reverse_Get(attr)) {
        ret << ";7";
    }
    if (fg_Get(attr)) {
        AppendColor(ret, fg_Get(attr), 30);
    }
    if (bg_Get(attr)) {
        AppendColor(ret, bg_Get(attr), 40);
    }
    ret << "m";
    return ret;
}

// Apply the parameters PARAMS of an SGR escape to ATTR.  A reset (0, 22, 24,
// 27, 39, 49) restores the field of BASE, the attribute the text is painted
// on, so a highlighted line stays highlighted past a reset.  A 24-bit color is
// skipped; the color before it stands.
static void ApplySgr(strptr params, lib_tui::Attr &attr, lib_tui::Attr base) {
    int vals[32];
    int n = 0;
    int cur = 0;
    bool any = false;
    for (int i = 0; i <= ch_N(params) && n < 32; i++) {
        char c = i < ch_N(params) ? params.elems[i] : ';';
        if (c == ';' || c == ':') {
            vals[n++] = any ? cur : 0;
            cur = 0;
            any = false;
        } else if (c >= '0' && c <= '9') {
            cur = cur * 10 + (c - '0');
            any = true;
        }
    }
    for (int i = 0; i < n; i++) {
        int v = vals[i];
        if (v == 0) {
            attr = base;
        } else if (v == 1) {
            bold_Set(attr, true);
        } else if (v == 2) {
            dim_Set(attr, true);
        } else if (v == 4) {
            underline_Set(attr, true);
        } else if (v == 7) {
            reverse_Set(attr, true);
        } else if (v == 22) {
            bold_Set(attr, bold_Get(base));
            dim_Set(attr, dim_Get(base));
        } else if (v == 24) {
            underline_Set(attr, underline_Get(base));
        } else if (v == 27) {
            reverse_Set(attr, reverse_Get(base));
        } else if (v >= 30 && v <= 37) {
            fg_Set(attr, v - 30 + 1);
        } else if (v == 39) {
            fg_Set(attr, fg_Get(base));
        } else if (v >= 40 && v <= 47) {
            bg_Set(attr, v - 40 + 1);
        } else if (v == 49) {
            bg_Set(attr, bg_Get(base));
        } else if (v >= 90 && v <= 97) {
            fg_Set(attr, v - 90 + 8 + 1);
        } else if (v >= 100 && v <= 107) {
            bg_Set(attr, v - 100 + 8 + 1);
        } else if ((v == 38 || v == 48) && i + 1 < n) {
            if (vals[i + 1] == 5 && i + 2 < n) {
                u32 color = u32(vals[i + 2] & 0xff) + 1;
                if (v == 38) {
                    fg_Set(attr, color);
                } else {
                    bg_Set(attr, color);
                }
                i += 2;
            } else if (vals[i + 1] == 2) {
                i += 4;
            }
        }
    }
}

// -----------------------------------------------------------------------------

// The ranges of code points two columns wide, a pair each, lowest first: the
// East Asian Wide and Fullwidth characters of Unicode 15 (EastAsianWidth.txt
// W and F), which is what wcwidth and the common terminals draw two wide.  An
// emoji the table leaves out (U+1F321, U+2600) draws one wide there too.
static const u32 wide_range[] = {
    0x1100, 0x115f, 0x231a, 0x231b, 0x2329, 0x232a, 0x23e9, 0x23ec, 0x23f0, 0x23f0, 0x23f3, 0x23f3,
    0x25fd, 0x25fe, 0x2614, 0x2615, 0x2648, 0x2653, 0x267f, 0x267f, 0x2693, 0x2693, 0x26a1, 0x26a1,
    0x26aa, 0x26ab, 0x26bd, 0x26be, 0x26c4, 0x26c5, 0x26ce, 0x26ce, 0x26d4, 0x26d4, 0x26ea, 0x26ea,
    0x26f2, 0x26f3, 0x26f5, 0x26f5, 0x26fa, 0x26fa, 0x26fd, 0x26fd, 0x2705, 0x2705, 0x270a, 0x270b,
    0x2728, 0x2728, 0x274c, 0x274c, 0x274e, 0x274e, 0x2753, 0x2755, 0x2757, 0x2757, 0x2795, 0x2797,
    0x27b0, 0x27b0, 0x27bf, 0x27bf, 0x2b1b, 0x2b1c, 0x2b50, 0x2b50, 0x2b55, 0x2b55, 0x2e80, 0x2e99,
    0x2e9b, 0x2ef3, 0x2f00, 0x2fd5, 0x2ff0, 0x2ffb, 0x3000, 0x303e, 0x3041, 0x3096, 0x3099, 0x30ff,
    0x3105, 0x312f, 0x3131, 0x318e, 0x3190, 0x31e3, 0x31f0, 0x321e, 0x3220, 0x3247, 0x3250, 0x4dbf,
    0x4e00, 0xa48c, 0xa490, 0xa4c6, 0xa960, 0xa97c, 0xac00, 0xd7a3, 0xf900, 0xfaff, 0xfe10, 0xfe19,
    0xfe30, 0xfe52, 0xfe54, 0xfe66, 0xfe68, 0xfe6b, 0xff01, 0xff60, 0xffe0, 0xffe6, 0x16fe0, 0x16fe4,
    0x16ff0, 0x16ff1, 0x17000, 0x187f7, 0x18800, 0x18cd5, 0x18d00, 0x18d08, 0x1aff0, 0x1aff3,
    0x1aff5, 0x1affb, 0x1affd, 0x1affe, 0x1b000, 0x1b122, 0x1b132, 0x1b132, 0x1b150, 0x1b152,
    0x1b155, 0x1b155, 0x1b164, 0x1b167, 0x1b170, 0x1b2fb, 0x1f004, 0x1f004, 0x1f0cf, 0x1f0cf,
    0x1f18e, 0x1f18e, 0x1f191, 0x1f19a, 0x1f200, 0x1f202, 0x1f210, 0x1f23b, 0x1f240, 0x1f248,
    0x1f250, 0x1f251, 0x1f260, 0x1f265, 0x1f300, 0x1f320, 0x1f32d, 0x1f335, 0x1f337, 0x1f37c,
    0x1f37e, 0x1f393, 0x1f3a0, 0x1f3ca, 0x1f3cf, 0x1f3d3, 0x1f3e0, 0x1f3f0, 0x1f3f4, 0x1f3f4,
    0x1f3f8, 0x1f43e, 0x1f440, 0x1f440, 0x1f442, 0x1f4fc, 0x1f4ff, 0x1f53d, 0x1f54b, 0x1f54e,
    0x1f550, 0x1f567, 0x1f57a, 0x1f57a, 0x1f595, 0x1f596, 0x1f5a4, 0x1f5a4, 0x1f5fb, 0x1f64f,
    0x1f680, 0x1f6c5, 0x1f6cc, 0x1f6cc, 0x1f6d0, 0x1f6d2, 0x1f6d5, 0x1f6d7, 0x1f6dc, 0x1f6df,
    0x1f6eb, 0x1f6ec, 0x1f6f4, 0x1f6fc, 0x1f7e0, 0x1f7eb, 0x1f7f0, 0x1f7f0, 0x1f90c, 0x1f93a,
    0x1f93c, 0x1f945, 0x1f947, 0x1f9ff, 0x1fa70, 0x1fa7c, 0x1fa80, 0x1fa88, 0x1fa90, 0x1fabd,
    0x1fabf, 0x1fac5, 0x1face, 0x1fadb, 0x1fae0, 0x1fae8, 0x1faf0, 0x1faf8, 0x20000, 0x2fffd,
    0x30000, 0x3fffd
};

// Return the columns code point CP takes: 0 for a combining mark or a
// zero-width character, 2 for a character of wide_range, else 1; a binary
// search of the table.
int lib_tui::CharWidth(u32 cp) {
    int ret = 1;
    if (cp < 0x20 || (cp >= 0x7f && cp < 0xa0)) {
        ret = 0;
    } else if ((cp >= 0x300 && cp <= 0x36f) || (cp >= 0x200b && cp <= 0x200f) || (cp >= 0x20d0 && cp <= 0x20ff)
               || (cp >= 0xfe00 && cp <= 0xfe0f)) {
        ret = 0;
    } else if (cp >= wide_range[0]) {
        int lo = 0;
        int hi = int(sizeof(wide_range) / sizeof(wide_range[0])) / 2;
        while (hi - lo > 1) {
            int mid = (lo + hi) / 2;
            if (wide_range[mid * 2] <= cp) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        ret = cp <= wide_range[lo * 2 + 1] ? 2 : 1;
    }
    return ret;
}

// Read the next item of TEXT at byte I, moving I past it: an escape sequence,
// which changes ATTR when it is SGR (a reset restores BASE), and gives false;
// or a character, which goes to CP, giving true.  A byte that starts no valid
// UTF-8 sequence reads as U+FFFD.
static bool NextChar(strptr text, int &i, lib_tui::Attr &attr, u32 &cp, lib_tui::Attr base = lib_tui::Attr()) {
    u8 c = text.elems[i];
    bool ret = true;
    if (c == 27) {
        ret = false;
        i++;
        if (i < ch_N(text) && text.elems[i] == '[') {
            int beg = ++i;
            while (i < ch_N(text) && !(u8(text.elems[i]) >= 0x40 && u8(text.elems[i]) <= 0x7e)) {
                i++;
            }
            if (i < ch_N(text) && text.elems[i] == 'm') {
                ApplySgr(strptr(text.elems + beg, i - beg), attr, base);
            }
            i++;
        } else if (i < ch_N(text)) {
            i++;
        }
    } else if (c < 0x80) {
        cp = c;
        i++;
    } else {
        int len = algo::Utf8SeqLen(text, i);
        if (len <= 1) {
            cp = 0xfffd;
            i++;
        } else {
            cp = c & (0xff >> (len + 1));
            for (int k = 1; k < len; k++) {
                cp = (cp << 6) | (u8(text.elems[i + k]) & 0x3f);
            }
            i += len;
        }
    }
    return ret;
}

// Return the columns TEXT takes, escape sequences taking none.
int lib_tui::Width(strptr text) {
    int ret = 0;
    lib_tui::Attr attr;
    u32 cp = 0;
    int i = 0;
    while (i < ch_N(text)) {
        if (NextChar(text, i, attr, cp)) {
            ret += cp == '\t' ? 8 - ret % 8 : CharWidth(cp);
        }
    }
    return ret;
}

// Return TEXT cut or padded with spaces to exactly WIDTH columns; RIGHT
// aligns it right.  A cut keeps the escape sequences after it, so colors
// close.
tempstr lib_tui::Fit(strptr text, int width, bool right) {
    tempstr ret;
    int w = 0;
    lib_tui::Attr attr;
    u32 cp = 0;
    int i = 0;
    while (i < ch_N(text)) {
        int beg = i;
        if (NextChar(text, i, attr, cp)) {
            int cw = cp == '\t' ? 1 : CharWidth(cp);
            if (w + cw <= width) {
                ret << (cp == '\t' ? strptr(" ") : strptr(text.elems + beg, i - beg));
                w += cw;
            }
        } else {
            ret << strptr(text.elems + beg, i - beg);
        }
    }
    tempstr pad;
    for (; w < width; w++) {
        pad << ' ';
    }
    if (right) {
        tempstr out;
        out << pad << ret;
        return out;
    }
    ret << pad;
    return ret;
}

// End LINE, a line WrapText built: append it to OUT with a reset and a
// newline, and start LINE again with REST and the SGR escape of ATTR, the
// style in force where the break falls.
static void BreakLine(cstring &out, cstring &line, strptr rest, lib_tui::Attr attr) {
    out << line << "\033[0m" << eol;
    line = rest;
    line << (attr.value != lib_tui::Attr().value ? SgrText(attr) : tempstr());
}

// Append to OUT the words of TEXT, text with SGR escapes, broken at spaces
// into lines of at most WIDTH columns, and at each newline (\n or \r\n) of
// TEXT; the first line is led by FIRST and every other by REST, each ending
// in a reset and a newline.  Two newlines in a row leave an empty line; a
// newline that ends TEXT adds none.  The spaces between two words on a line
// stay as TEXT has them, so columns of a table line up; the spaces where a
// line breaks go.  A line that starts in the middle of a style starts with
// that style again, so bold or a color carries over every break.  A word
// wider than the line takes a line of its own and overhangs it.
void lib_tui::WrapText(strptr text, int width, strptr first, strptr rest, cstring &out) {
    lib_tui::Attr attr;
    lib_tui::Attr wordattr;
    tempstr line(first);
    int col = lib_tui::Width(first);
    int lead = col;
    tempstr word;
    int ww = 0;
    int gap = 0;
    u32 cp = 0;
    int i = 0;
    while (i <= ch_N(text)) {
        char c = i < ch_N(text) ? text.elems[i] : '\0';
        bool cr = c == '\r' && i + 1 < ch_N(text) && text.elems[i + 1] == '\n';
        bool nl = c == '\n' && i + 1 < ch_N(text);
        bool end = i == ch_N(text) || c == ' ' || c == '\n' || cr;
        int space = c == ' ' ? 1 : 0;
        if (end && ww > 0) {
            if (col > lead && col + gap + ww > width) {
                BreakLine(out, line, rest, wordattr);
                col = lib_tui::Width(rest);
                lead = col;
                gap = 0;
            }
            for (int k = 0; k < gap; k++) {
                line << ' ';
            }
            line << word;
            col += gap + ww;
            word = "";
            ww = 0;
            gap = space;
            i++;
        } else if (end) {
            line << word;
            word = "";
            gap += space;
            i++;
        } else {
            int beg = i;
            if (ww == 0 && word == "") {
                wordattr = attr;
            }
            if (NextChar(text, i, attr, cp)) {
                ww += cp == '\t' ? 1 : CharWidth(cp);
            }
            word << strptr(text.elems + beg, i - beg);
        }
        if (nl) {
            BreakLine(out, line, rest, attr);
            col = lib_tui::Width(rest);
            lead = col;
            gap = 0;
        }
    }
    out << line << "\033[0m" << eol;
}

// Return the index of the tab that ends the cell of ROW starting at BEG, or
// the length of ROW when the cell is its last.
static int CellEnd(strptr row, int beg) {
    int i = beg;
    while (i < elems_N(row) && row.elems[i] != '\t') {
        i++;
    }
    return i;
}

// Return the cell of ROW from BEG to END, empty when BEG is past ROW's end.
static strptr CellText(strptr row, int beg, int end) {
    return beg < elems_N(row) ? strptr(row.elems + beg, end - beg) : strptr();
}

// Widen the first N widths of COLW, adding those it lacks, to the columns
// the first N cells of ROW take, ROW a table row whose cells tabs separate.
// A table's column widths are the widest of its cells: widen with each row,
// then with the header (HeadCols), and lay each row out with TableRow.
void lib_tui::WidenCols(algo::U32Ary &colw, strptr row, int n) {
    int beg = 0;
    for (int k = 0; k < n; k++) {
        if (k >= ary_N(colw)) {
            ary_Alloc(colw) = 0;
        }
        int end = CellEnd(row, beg);
        ary_qFind(colw, k) = u32_Max(ary_qFind(colw, k), u32(lib_tui::Width(CellText(row, beg, end))));
        beg = end + 1;
    }
}

// Widen each column of COLW that some row fills to its cell of HEADER, a
// table row whose cells tabs separate; a column no row fills stays 0, so
// TableRow leaves it out and the free text gets its room.
void lib_tui::HeadCols(algo::U32Ary &colw, strptr header) {
    algo::U32Ary head;
    lib_tui::WidenCols(head, header, ary_N(colw));
    ind_beg(algo::U32Ary_ary_curs, w, colw) {
        if (w > 0) {
            w = u32_Max(w, ary_qFind(head, ind_curs(w).index));
        }
    }ind_end;
}

// Append to OUT table row ROW, its cells separated by tabs: each of its
// first ary_N(COLW) cells padded to its column's width, aligned right where
// ALIGN holds 'r' at the column's index, two spaces after it, a column of
// width 0 left out; then the rest of ROW, the free text, whole: broken at
// spaces into lines of at most WIDTH columns (WrapText), each line after the
// first indented two columns past the free text's start, at least 20
// columns left to the text; WIDTH 0 keeps it on one line.  A row with no
// free text ends at its last cell.
void lib_tui::TableRow(strptr row, algo::U32Ary &colw, strptr align, int width, cstring &out) {
    tempstr lead;
    int beg = 0;
    ind_beg(algo::U32Ary_ary_curs, w, colw) {
        int k = ind_curs(w).index;
        int end = CellEnd(row, beg);
        if (w > 0) {
            lead << lib_tui::Fit(CellText(row, beg, end), int(w), k < elems_N(align) && align[k] == 'r') << "  ";
        }
        beg = end + 1;
    }ind_end;
    strptr text(beg < elems_N(row) ? algo::RestFrom(row, beg) : strptr());
    if (text == "") {
        out << algo::TrimmedRight(lead) << "\033[0m" << eol;
    } else {
        int lw = lib_tui::Width(lead);
        tempstr rest;
        for (int i = 0; i < lw + 2; i++) {
            rest << ' ';
        }
        lib_tui::WrapText(text, width > 0 ? i32_Max(width, lw + 20) : i32_Max(lw + lib_tui::Width(text), 1), lead, rest, out);
    }
}

// -----------------------------------------------------------------------------

// Return the cell at column X, row Y of the frame being painted.
static lib_tui::Cell &BackCell(int x, int y) {
    return lib_tui::back_qFind(u64(y) * lib_tui::_db.cols + x);
}

// Put code point CP with ATTR at column X, row Y, when both are on the screen
// and within the clip [X0, X1); a wide character that would cross X1 shows as
// a space.  Return the columns it took.
static int PutChar(int x, int y, int x1, u32 cp, lib_tui::Attr attr) {
    int w = lib_tui::CharWidth(cp);
    if (w > 0 && y >= 0 && y < lib_tui::_db.rows && x >= 0 && x < x1 && x < lib_tui::_db.cols) {
        if (x + w > x1 || x + w > lib_tui::_db.cols) {
            cp = ' ', w = 1;
        }
        lib_tui::Cell &cell = BackCell(x, y);
        cell.cp = cp;
        cell.attr = attr;
        if (w == 2) {
            lib_tui::Cell &right = BackCell(x + 1, y);
            right.cp = 0;
            right.attr = attr;
        }
    }
    return w;
}

// Walk LINE as rows of at most W columns, wrapped when WRAP, else cut to
// one row.  When PAINT, paint rows FIRST..FIRST+NROW-1 at column X from row
// Y, with base attribute BASE, which the line's escapes change; a character
// whose bytes in the line's plain text MARKS marks (MarkBytes) paints on
// background lib_tui.FDb.markbg.  Return the rows the line takes.
static int WalkLine(strptr line, int w, bool wrap, bool paint, int first, int nrow, int x, int y, lib_tui::Attr base, strptr marks = strptr()) {
    int row = 0;
    int col = 0;
    lib_tui::Attr attr = base;
    u32 cp = 0;
    int i = 0;
    int plain = 0;
    w = i32_Max(w, 1);
    while (i < ch_N(line)) {
        int beg = i;
        if (NextChar(line, i, attr, cp, base)) {
            bool marked = plain < elems_N(marks) && marks.elems[plain] == 'm';
            lib_tui::Attr cell = marked ? lib_tui::MakeAttr(1, lib_tui::_db.markbg, bold_Get(attr), false) : attr;
            plain += i - beg;
            int cw = cp == '\t' ? 8 - col % 8 : lib_tui::CharWidth(cp);
            if (col + cw > w && col > 0) {
                if (!wrap) {
                    break;
                }
                row++;
                col = 0;
                if (cp == '\t') {
                    cw = 8;
                }
            }
            if (paint && row >= first && row < first + nrow) {
                if (cp == '\t') {
                    for (int k = 0; k < cw && col + k < w; k++) {
                        PutChar(x + col + k, y + row - first, x + w, ' ', cell);
                    }
                } else {
                    PutChar(x + col, y + row - first, x + w, cp, cell);
                }
            }
            col += cw;
        }
    }
    return row + 1;
}

// -----------------------------------------------------------------------------

// Begin a frame: drop the scene of the last one.
void lib_tui::BeginFrame() {
    node_RemoveAll();
}

// Add a node of type NODETYPE with id ID to the scene, the last child of the
// node at index PARENT, or the root when PARENT is -1, and return it.
lib_tui::FNode &lib_tui::AddNode(int parent, strptr id, u8 nodetype) {
    lib_tui::FNode &node = node_Alloc();
    int index = int(node_N() - 1);
    node.id = id;
    node.nodetype = nodetype;
    node.parent = parent;
    if (parent >= 0) {
        lib_tui::FNode &up = node_qFind(parent);
        if (up.last >= 0) {
            node_qFind(up.last).next = index;
        } else {
            up.child = index;
        }
        up.last = index;
    }
    return node;
}

// Return the index of NODE in the scene.
int lib_tui::NodeIndex(lib_tui::FNode &node) {
    return int(&node - &node_qFind(0));
}

// Add a box that lays out its children left to right when ROW, else top to
// bottom.
lib_tui::FNode &lib_tui::Box(int parent, strptr id, bool row) {
    lib_tui::FNode &node = AddNode(parent, id, lib_tui_FNode_nodetype_box);
    node.row = row;
    return node;
}

// Add a text node that shows TEXT.  Its paint splits TEXT into the lines
// of its scroll state, splicing only the lines that changed (SetScrollText),
// at a cost of the length of TEXT.
lib_tui::FNode &lib_tui::Text(int parent, strptr id, strptr text) {
    lib_tui::FNode &node = AddNode(parent, id, lib_tui_FNode_nodetype_text);
    node.text = text;
    return node;
}

// Add the input line: the line lib_rl edits, after lib_rl's prompt, on one
// row, or wrapped over the node's rows when it wraps (InputRows).
lib_tui::FNode &lib_tui::Input(int parent, strptr id) {
    lib_tui::FNode &node = AddNode(parent, id, lib_tui_FNode_nodetype_input);
    node.size = 1;
    node.focusable = true;
    return node;
}

// Return the node of the scene with id ID, or NULL.
lib_tui::FNode *lib_tui::FindNode(strptr id) {
    lib_tui::FNode *ret = NULL;
    for (int i = 0; i < node_N() && !ret; i++) {
        if (node_qFind(i).id == id) {
            ret = &node_qFind(i);
        }
    }
    return ret;
}

// Return the scroll state of the text node with id ID, made when new.
static lib_tui::FScroll &GetScroll(strptr id) {
    lib_tui::FScroll *ret = lib_tui::ind_scroll_Find(id);
    if (!ret) {
        ret = &lib_tui::scroll_Alloc();
        ret->id = id;
        (void)lib_tui::scroll_XrefMaybe(*ret);
    }
    return *ret;
}

// True when the node at index I or one beneath it holds the focus.
static bool FocusWithinQ(int i) {
    bool ret = false;
    lib_tui::FNode &node = lib_tui::node_qFind(i);
    if (node.id != "" && node.id == lib_tui::_db.focus) {
        ret = true;
    }
    for (int c = node.child; c >= 0 && !ret; c = lib_tui::node_qFind(c).next) {
        ret = FocusWithinQ(c);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the rows the head row of NODE takes out of the H rows inside it:
// one when it has items and leaves the rest a row, else none.
static int HeadRows(lib_tui::FNode &node, int h) {
    return node.head != "" && h >= 2 ? 1 : 0;
}

// Paint the head row of NODE on row Y, W columns from X: its items, a line
// each, gray, two spaces apart, as many as fit whole; an item cut would
// mislead.
static void PaintHead(lib_tui::FNode &node, int x, int y, int w) {
    lib_tui::Attr gray = lib_tui::MakeAttr(8 + 1, 0, false, false);
    int col = 0;
    ind_beg(algo::Line_curs, item, node.head) if (item != "") {
        int iw = lib_tui::Width(item);
        int gap = col > 0 ? 2 : 0;
        if (col + gap + iw > w) {
            break;
        }
        col += gap;
        WalkLine(item, iw, false, true, 0, 1, x + col, y, gray);
        col += iw;
    }ind_end;
}

// Set X, Y, W, H to the rectangle inside NODE: within its border, or below
// its rule and left of its separator, and below its head row (HeadRows); set
// HEAD, when given, to the row of the head row, else -1.
static void Inside(lib_tui::FNode &node, int &x, int &y, int &w, int &h, int *head = NULL) {
    int b = node.border ? 1 : 0;
    int top = node.border || node.rule ? 1 : 0;
    int right = node.border || node.sep ? 1 : 0;
    x = node.x + b, y = node.y + top, w = i32_Max(node.w - b - right, 0), h = i32_Max(node.h - top - b, 0);
    int nhead = HeadRows(node, h);
    if (head) {
        *head = nhead ? y : -1;
    }
    y += nhead;
    h -= nhead;
}

// Give the node at index I the rectangle X, Y, W, H, and lay out its children
// inside it (Inside).
static void Layout(int i, int x, int y, int w, int h) {
    lib_tui::FNode &node = lib_tui::node_qFind(i);
    node.x = x, node.y = y, node.w = i32_Max(w, 0), node.h = i32_Max(h, 0);
    int ix, iy, iw, ih;
    Inside(node, ix, iy, iw, ih);
    int total = node.row ? iw : ih;
    int fixed = 0;
    int flexsum = 0;
    int nflex = 0;
    for (int c = node.child; c >= 0; c = lib_tui::node_qFind(c).next) {
        lib_tui::FNode &child = lib_tui::node_qFind(c);
        if (child.size > 0) {
            fixed += child.size;
        } else {
            flexsum += i32_Max(child.flex, 1);
            nflex++;
        }
    }
    int rest = i32_Max(total - fixed, 0);
    int pos = 0;
    int given = 0;
    int seen = 0;
    for (int c = node.child; c >= 0; c = lib_tui::node_qFind(c).next) {
        lib_tui::FNode &child = lib_tui::node_qFind(c);
        int len = child.size;
        if (len <= 0) {
            seen++;
            len = seen == nflex ? rest - given : rest * i32_Max(child.flex, 1) / i32_Max(flexsum, 1);
            given += len;
        }
        len = i32_Max(i32_Min(len, total - pos), 0);
        if (node.row) {
            Layout(c, ix + pos, iy, len, ih);
        } else {
            Layout(c, ix, iy + pos, iw, len);
        }
        pos += len;
    }
}

// Paint the border of NODE, its title in the top edge, bold and cyan when
// FOCUS.
static void PaintBorder(lib_tui::FNode &node, bool focus) {
    lib_tui::Attr attr = lib_tui::MakeAttr(focus ? 6 + 1 : 8 + 1, 0, focus, false);
    int x0 = node.x, y0 = node.y, x1 = node.x + node.w - 1, y1 = node.y + node.h - 1;
    int clip = lib_tui::_db.cols;
    if (node.w >= 2 && node.h >= 2) {
        for (int x = x0 + 1; x < x1; x++) {
            PutChar(x, y0, clip, 0x2500, attr);
            PutChar(x, y1, clip, 0x2500, attr);
        }
        for (int y = y0 + 1; y < y1; y++) {
            PutChar(x0, y, clip, 0x2502, attr);
            PutChar(x1, y, clip, 0x2502, attr);
        }
        PutChar(x0, y0, clip, 0x256d, attr);
        PutChar(x1, y0, clip, 0x256e, attr);
        PutChar(x0, y1, clip, 0x2570, attr);
        PutChar(x1, y1, clip, 0x256f, attr);
        if (node.title != "" && node.w > 6) {
            tempstr title;
            title << " " << node.title << " ";
            WalkLine(title, node.w - 4, false, true, 0, 1, x0 + 2, y0, attr);
        }
    }
}

// Paint the rule of NODE, a line along its top edge, its title at the left,
// bold and cyan when FOCUS, and its separator, a line down its right edge,
// joined to the rule, which the focus leaves gray.
static void PaintRule(lib_tui::FNode &node, bool focus) {
    lib_tui::Attr attr = lib_tui::MakeAttr(focus ? 6 + 1 : 8 + 1, 0, focus, false);
    lib_tui::Attr gray = lib_tui::MakeAttr(8 + 1, 0, false, false);
    int clip = lib_tui::_db.cols;
    if (node.rule && node.h >= 1) {
        for (int x = node.x; x < node.x + node.w; x++) {
            PutChar(x, node.y, clip, 0x2500, attr);
        }
        if (node.title != "" && node.w > 4) {
            tempstr title;
            title << " " << node.title << " ";
            WalkLine(title, node.w - 2 - node.sep, false, true, 0, 1, node.x + 1, node.y, attr);
        }
    }
    if (node.sep && node.w >= 1) {
        for (int y = node.y; y < node.y + node.h; y++) {
            PutChar(node.x + node.w - 1, y, clip, y == node.y && node.rule ? 0x252c : 0x2502, gray);
        }
    }
}

// Return the first row of line LINE of SCROLL, LINE one of its measured
// lines or the line after them.
static int RowBegin(lib_tui::FScroll &scroll, int line) {
    return line > 0 ? lib_tui::rowend_qFind(scroll, line - 1) : 0;
}

// Return the line of SCROLL that holds row ROW, by the rows of its measured
// lines (rowend), and set OFF to the rows of that line above ROW; -1 when
// no measured line holds ROW.  A binary search: the cost is the log of the lines.
static int LineAtRow(lib_tui::FScroll &scroll, int row, int &off) {
    int lo = 0;
    int hi = scroll.measured;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (lib_tui::rowend_qFind(scroll, mid) > row) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    int ret = lo < scroll.measured && row >= 0 ? lo : -1;
    off = ret >= 0 ? row - RowBegin(scroll, ret) : 0;
    return ret;
}

// Return the lines of TEXT as algo::Line_curs walks them: each newline ends
// one, and text after the last newline is one more.
static int LineCount(strptr text) {
    int ret = 0;
    for (int i = 0; i < ch_N(text); i++) {
        ret += text.elems[i] == '\n';
    }
    return ret + (ch_N(text) > 0 && text.elems[ch_N(text) - 1] != '\n' ? 1 : 0);
}

// Replace lines FROM through FROM+NREM-1 of SCROLL with the lines of TEXT,
// as algo::Line_curs splits it, FROM and NREM clamped to the lines held.
// The lines from FROM on lose their cumulative rows (measured), the new ones
// their rows too (linerow -1), which the next paint measures.  A node that
// follows no end keeps the line at its top (anchor): a line below the lines
// replaced moves by the lines the splice added, one among them keeps its
// index, so a change above or below the rows shown moves none of them.
static void SpliceScroll(lib_tui::FScroll &scroll, int from, int nrem, strptr text) {
    int n = i32(lib_tui::line_N(scroll));
    from = i32_Max(i32_Min(from, n), 0);
    nrem = i32_Max(i32_Min(nrem, n - from), 0);
    if (scroll.anchor < 0 && !scroll.follow) {
        scroll.anchor = LineAtRow(scroll, scroll.top, scroll.anchoroff);
    }
    int nnew = LineCount(text);
    if (scroll.anchor >= from + nrem) {
        scroll.anchor += nnew - nrem;
    }
    lib_tui::line_RemRegion(scroll, from, nrem);
    lib_tui::linerow_RemRegion(scroll, from, nrem);
    algo::aryptr<algo::cstring> lines(lib_tui::line_AllocNAt(scroll, nnew, from));
    algo::aryptr<i32> rows(lib_tui::linerow_AllocNAt(scroll, nnew, from));
    int k = 0;
    ind_beg(algo::Line_curs, line, text) {
        lines[k] = line;
        rows[k] = -1;
        k++;
    }ind_end;
    scroll.measured = i32_Min(scroll.measured, from);
    lib_tui::rowend_RemRegion(scroll, scroll.measured, lib_tui::rowend_N(scroll) - scroll.measured);
}

// Make the lines of SCROLL those of TEXT, the text Text gave its node, by
// one splice of the lines between those both start with and those both end
// with, so a frame that paints the same text, or one grown at its end,
// measures only what changed.  The cost is the length of TEXT, which a node
// with many lines avoids by being a Lines node.
static void SetScrollText(lib_tui::FScroll &scroll, strptr text) {
    int nold = i32(lib_tui::line_N(scroll));
    int nnew = 0;
    int prefix = 0;
    ind_beg(algo::Line_curs, line, text) {
        if (prefix == nnew && nnew < nold && lib_tui::line_qFind(scroll, nnew) == line) {
            prefix++;
        }
        nnew++;
    }ind_end;
    int suffix = 0;
    int i = 0;
    ind_beg(algo::Line_curs, line, text) {
        int old = i + nold - nnew;
        if (i >= prefix && old >= prefix && lib_tui::line_qFind(scroll, old) == line) {
            suffix++;
        } else {
            suffix = 0;
        }
        i++;
    }ind_end;
    tempstr middle;
    i = 0;
    ind_beg(algo::Line_curs, line, text) {
        if (i >= prefix && i < nnew - suffix) {
            middle << line << '\n';
        }
        i++;
    }ind_end;
    SpliceScroll(scroll, prefix, nold - prefix - suffix, middle);
    scroll.rowtext = text;
}

// Measure, at the width and wrap of SCROLL (roww, rowwrap), the rows of
// each line it has not measured (linerow -1), and the cumulative rows of
// each line past the measured ones (rowend): a frame costs the lines a splice
// replaced and the integer sum past them, never a walk of every line's text.
static void MeasureLines(lib_tui::FScroll &scroll) {
    int n = i32(lib_tui::line_N(scroll));
    int row = RowBegin(scroll, scroll.measured);
    for (int i = scroll.measured; i < n; i++) {
        i32 &rows = lib_tui::linerow_qFind(scroll, i);
        if (rows < 0) {
            rows = WalkLine(lib_tui::line_qFind(scroll, i), scroll.roww, scroll.rowwrap, false, 0, 0, 0, 0, lib_tui::Attr());
        }
        row += rows;
        lib_tui::rowend_Alloc(scroll) = row;
    }
    scroll.measured = n;
}

// Set SCROLL to measure its lines W columns wide, wrapped when WRAP: a new
// width or wrap measures every line again, its top line kept (anchor) while
// it follows no end.
static void SetScrollWidth(lib_tui::FScroll &scroll, int w, bool wrap) {
    if (scroll.roww != w || scroll.rowwrap != wrap) {
        if (scroll.anchor < 0 && !scroll.follow) {
            scroll.anchor = LineAtRow(scroll, scroll.top, scroll.anchoroff);
        }
        for (int i = 0; i < lib_tui::linerow_N(scroll); i++) {
            lib_tui::linerow_qFind(scroll, i) = -1;
        }
        scroll.measured = 0;
        lib_tui::rowend_RemoveAll(scroll);
        scroll.roww = w;
        scroll.rowwrap = wrap;
    }
}

// Return the byte offset in TEXT of the first match of PAT at or after byte
// FROM; -1 when there is none, or PAT is empty.  The match ignores the case
// of ASCII letters unless PAT holds an upper-case one, as an emacs search
// does.  The cost is the bytes of TEXT from FROM times those of PAT.
int lib_tui::FindMatch(strptr text, strptr pat, int from) {
    int npat = elems_N(pat);
    bool fold = true;
    for (int k = 0; k < npat; k++) {
        fold = fold && !(pat.elems[k] >= 'A' && pat.elems[k] <= 'Z');
    }
    int ret = -1;
    for (int i = i32_Max(from, 0); ret < 0 && npat > 0 && i + npat <= elems_N(text); i++) {
        bool same = true;
        for (int k = 0; same && k < npat; k++) {
            char a = text.elems[i + k];
            char b = pat.elems[k];
            same = fold ? algo::ToLower(a) == algo::ToLower(b) : a == b;
        }
        if (same) {
            ret = i;
        }
    }
    return ret;
}

// Return the bytes of the plain text of LINE (lib_tui::Plain) that a match
// of PAT covers (FindMatch), a byte each: 'm' for one a match covers, a
// space for any other; empty when PAT is.
static tempstr MarkBytes(strptr line, strptr pat) {
    tempstr ret;
    if (pat != "") {
        tempstr plain(lib_tui::Plain(line));
        ret = plain;
        for (int i = 0; i < ch_N(ret); i++) {
            ret.ch_elems[i] = ' ';
        }
        for (int at = lib_tui::FindMatch(plain, pat, 0); at >= 0; at = lib_tui::FindMatch(plain, pat, at + elems_N(pat))) {
            for (int k = at; k < at + elems_N(pat); k++) {
                ret.ch_elems[k] = 'm';
            }
        }
    }
    return ret;
}

// Paint text node NODE within rectangle X, Y, W, H: scroll it so its selected
// line shows, or to its end while it follows, and paint the selected line and
// its hot line (node.hot, which no scroll follows) on background
// lib_tui.FDb.selbg across the whole width, its text keeping its own colors;
// the text a line shown holds that matches node.mark paints on background
// lib_tui.FDb.markbg.  A node that follows no end keeps the line at its top across a
// splice or a new width (anchor).  Only the lines shown are walked, found by
// a binary search of the rows (LineAtRow).
static void PaintText(lib_tui::FNode &node, int x, int y, int w, int h) {
    lib_tui::FScroll &scroll = GetScroll(node.id);
    if (!node.lines && scroll.rowtext != node.text) {
        SetScrollText(scroll, node.text);
    }
    SetScrollWidth(scroll, w, node.wrap);
    MeasureLines(scroll);
    int n = i32(lib_tui::line_N(scroll));
    int nrow = RowBegin(scroll, n);
    if (scroll.anchor >= 0) {
        int line = i32_Min(scroll.anchor, n - 1);
        if (line >= 0) {
            scroll.top = RowBegin(scroll, line) + i32_Min(scroll.anchoroff, i32_Max(lib_tui::linerow_qFind(scroll, line) - 1, 0));
        }
        scroll.anchor = -1;
    }
    int maxtop = i32_Max(nrow - h, 0);
    if (node.sel >= 0 && node.sel < n) {
        int selrow = RowBegin(scroll, node.sel);
        int selh = lib_tui::linerow_qFind(scroll, node.sel);
        if (selrow < scroll.top) {
            scroll.top = selrow;
        } else if (selrow + selh > scroll.top + h) {
            scroll.top = selrow + selh - h;
        }
        scroll.follow = false;
    } else if (scroll.follow) {
        scroll.top = maxtop;
    }
    scroll.top = i32_Max(i32_Min(scroll.top, maxtop), 0);
    scroll.nrow = nrow;
    scroll.h = h;
    scroll.w = w;
    int off = 0;
    int line = LineAtRow(scroll, scroll.top, off);
    for (; line >= 0 && line < n && RowBegin(scroll, line) < scroll.top + h; line++) {
        int row = RowBegin(scroll, line);
        int rows = lib_tui::linerow_qFind(scroll, line);
        int first = i32_Max(scroll.top - row, 0);
        int ty = y + row + first - scroll.top;
        int nshow = i32_Min(rows - first, y + h - ty);
        bool sel = line == node.sel || line == node.hot;
        lib_tui::Attr base = lib_tui::MakeAttr(0, sel ? lib_tui::_db.selbg : 0, false, false);
        if (sel) {
            for (int r = 0; r < nshow; r++) {
                for (int k = 0; k < w; k++) {
                    PutChar(x + k, ty + r, x + w, ' ', base);
                }
            }
        }
        strptr text(lib_tui::line_qFind(scroll, line));
        WalkLine(text, w, node.wrap, true, first, nshow, x, ty, base, MarkBytes(text, node.mark));
    }
}

// Add a text node that shows the lines its scroll state holds under ID, as
// the app spliced them (SpliceLines): a frame hands it no text, so a frame
// that changes no line costs nothing per line.
lib_tui::FNode &lib_tui::Lines(int parent, strptr id) {
    lib_tui::FNode &node = AddNode(parent, id, lib_tui_FNode_nodetype_text);
    node.lines = true;
    return node;
}

// Replace lines FROM through FROM+NREM-1 of the text node with id ID, one
// Lines shows, with the lines of TEXT, a newline ending each, FROM and NREM
// clamped to the lines it holds, so a FROM past them appends.  The lines
// outlive frames; the next paint measures the new ones, and a node that
// follows no end keeps the line at its top.
void lib_tui::SpliceLines(strptr id, int from, int nrem, strptr text) {
    SpliceScroll(GetScroll(id), from, nrem, text);
}

// Return the lines the text node with id ID holds: those spliced into a Lines
// node, or those of the text a Text node had at its last paint.
int lib_tui::LineN(strptr id) {
    lib_tui::FScroll *scroll = ind_scroll_Find(id);
    return scroll ? i32(lib_tui::line_N(*scroll)) : 0;
}

// Walk TEXT, with SGR escapes, as rows W columns wide: a character that would
// cross the right edge starts the next row, and a newline ends its row.  Paint
// each character whose row lies from SKIP to SKIP+H-1 at X, Y, the row SKIP at
// Y, when PAINT; leave ROW and COL where the next character goes.
static void WalkWrapped(strptr text, int w, int x, int y, int skip, int h, bool paint, int &row, int &col) {
    lib_tui::Attr attr;
    u32 cp = 0;
    int i = 0;
    row = 0;
    col = 0;
    while (i < ch_N(text)) {
        if (!NextChar(text, i, attr, cp)) {
        } else if (cp == '\n') {
            row++;
            col = 0;
        } else {
            int cw = lib_tui::CharWidth(cp);
            if (col > 0 && col + cw > w) {
                row++;
                col = 0;
            }
            if (paint && row >= skip && row < skip + h) {
                PutChar(x + col, y + row - skip, x + w, cp, attr);
            }
            col += cw;
        }
    }
    if (col >= w) {
        row++;
        col = 0;
    }
}

// Return the rows TEXT takes as a text node W columns wide paints it: each
// line one row, or, when WRAP, the rows it wraps over.
int lib_tui::TextRows(strptr text, int w, bool wrap) {
    int ret = 0;
    ind_beg(algo::Line_curs, line, text) {
        ret += WalkLine(line, w, wrap, false, 0, 0, 0, 0, lib_tui::Attr());
    }ind_end;
    return ret;
}

// Return the first row of line LINE of text node ID, counted from the top of
// its lines in the rows its last paint measured (MeasureLines); -1 when the
// node is gone, its lines changed since that paint, or it has no such line.
int lib_tui::LineRow(strptr id, int line) {
    int ret = -1;
    lib_tui::FNode *node = FindNode(id);
    lib_tui::FScroll *scroll = ind_scroll_Find(id);
    if (node && scroll && (node->lines || scroll->rowtext == node->text) && line >= 0 && line < scroll->measured) {
        ret = RowBegin(*scroll, line);
    }
    return ret;
}

// Return the row text node ID shows at its top, as its last paint left it,
// counted as LineRow counts; 0 for a node never painted.
int lib_tui::TopRow(strptr id) {
    lib_tui::FScroll *scroll = ind_scroll_Find(id);
    return scroll ? scroll->top : 0;
}

// Return the line of text node ID that holds the row its last paint showed
// at the top, or at the bottom when BOTTOM; -1 for a node never painted or
// with no line there.  The cost is the log of its lines.
int lib_tui::EdgeLine(strptr id, bool bottom) {
    lib_tui::FScroll *scroll = ind_scroll_Find(id);
    int off = 0;
    int row = scroll ? scroll->top + (bottom ? i32_Max(i32_Min(scroll->h, scroll->nrow - scroll->top) - 1, 0) : 0) : -1;
    return scroll ? LineAtRow(*scroll, row, off) : -1;
}

// True when the first row of line LINE of text node ID lies among the rows
// the node shows: by the rows of each line its last paint measured
// (LineRow), and where it is scrolled now.
bool lib_tui::LineShownQ(strptr id, int line) {
    int row = LineRow(id, line);
    lib_tui::FScroll *scroll = ind_scroll_Find(id);
    return row >= 0 && scroll && row >= scroll->top && row < scroll->top + scroll->h;
}

// Scroll text node ID so that line LINE stands PCT percent of the way down
// the rows its last paint showed: 0 puts its first row at the top row, 50
// centers it, 100 puts its last row at the bottom row, as far as the text's
// rows reach.  Return false, scrolling nothing, when the last paint measured
// no such line (LineRow).
bool lib_tui::ScrollLineMaybe(strptr id, int line, int pct) {
    int row = LineRow(id, line);
    lib_tui::FScroll *scroll = ind_scroll_Find(id);
    bool ret = row >= 0 && scroll;
    if (ret) {
        int free = i32_Max(scroll->h - lib_tui::linerow_qFind(*scroll, line), 0);
        lib_tui::Scroll(id, INT_MIN);
        lib_tui::Scroll(id, row - free * pct / 100);
    }
    return ret;
}

// Return TEXT, the input line or a part of it, as a wrapping input node shows
// it: each line as lib_rl::ShownText shows it, a newline kept as a line break
// after a dim backslash, the mark of a line that goes on, as a typed backslash
// at the end of the line asks submit to go on.  The mark is drawn alone: the
// line holds no backslash, and the cursor stands on the mark at the end of a line.
static tempstr ShownInput(strptr text) {
    tempstr ret;
    int beg = 0;
    for (int i = 0; i <= ch_N(text); i++) {
        if (i == ch_N(text) || text.elems[i] == '\n') {
            ret << lib_rl::ShownText(strptr(text.elems + beg, i - beg));
            if (i < ch_N(text)) {
                ret << "\033[2m\\\033[22m\n";
            }
            beg = i + 1;
        }
    }
    return ret;
}

// Return the rows the input line takes, W columns wide, when it wraps: its
// prompt, its text, and the cell of the cursor after them; at least one.
int lib_tui::InputRows(int w) {
    tempstr line;
    line << lib_rl::ShownPrompt() << ShownInput(lib_rl::_db.edit);
    int row = 0, col = 0;
    WalkWrapped(line, i32_Max(w, 1), 0, 0, 0, 0, false, row, col);
    return row + 1;
}

// Paint the input line NODE within rectangle X, Y, W, H: the prompt, then the
// line lib_rl edits, wrapped over the rows when NODE wraps, else on one row;
// scrolled so the cursor shows.  Place the cursor when NODE holds the focus.
static void PaintInput(lib_tui::FNode &node, int x, int y, int w, int h) {
    if (node.wrap) {
        tempstr line, before;
        line << lib_rl::ShownPrompt() << ShownInput(lib_rl::_db.edit);
        before << lib_rl::ShownPrompt() << ShownInput(ch_FirstN(lib_rl::_db.edit, i32_Min(lib_rl::_db.point, ch_N(lib_rl::_db.edit))));
        int currow = 0, curcol = 0, row = 0, col = 0;
        WalkWrapped(before, w, x, y, 0, 0, false, currow, curcol);
        int skip = i32_Max(currow - h + 1, 0);
        WalkWrapped(line, w, x, y, skip, h, true, row, col);
        if (node.id == lib_tui::_db.focus) {
            lib_tui::_db.cur_x = x + curcol;
            lib_tui::_db.cur_y = y + currow - skip;
        }
    } else {
        tempstr prompt(lib_rl::ShownPrompt());
        int pw = lib_tui::Width(prompt);
        strptr edit(lib_rl::_db.edit);
        int point = i32_Min(lib_rl::_db.point, ch_N(edit));
        tempstr before(lib_rl::ShownText(ch_FirstN(edit, point)));
        tempstr shown(lib_rl::ShownText(edit));
        int curcol = pw + lib_tui::Width(before);
        int skip = curcol >= w ? curcol - w + 1 : 0;
        tempstr line;
        line << prompt << shown;
        int col = 0;
        lib_tui::Attr attr;
        u32 cp = 0;
        int i = 0;
        while (i < ch_N(line)) {
            if (NextChar(line, i, attr, cp)) {
                int cw = lib_tui::CharWidth(cp);
                if (col >= skip && col - skip + cw <= w) {
                    PutChar(x + col - skip, y, x + w, cp, attr);
                }
                col += cw;
            }
        }
        if (node.id == lib_tui::_db.focus) {
            lib_tui::_db.cur_x = x + curcol - skip;
            lib_tui::_db.cur_y = y;
        }
    }
}

// Paint the node at index I and the nodes beneath it.
static void Paint(int i) {
    lib_tui::FNode &node = lib_tui::node_qFind(i);
    if (node.border) {
        PaintBorder(node, FocusWithinQ(i));
    } else if (node.rule || node.sep) {
        PaintRule(node, FocusWithinQ(i));
    }
    int x, y, w, h, head;
    Inside(node, x, y, w, h, &head);
    if (head >= 0) {
        PaintHead(node, x, head, w);
    }
    if (w > 0 && h > 0) {
        if (node.nodetype == lib_tui_FNode_nodetype_text) {
            PaintText(node, x, y, w, h);
        } else if (node.nodetype == lib_tui_FNode_nodetype_input) {
            PaintInput(node, x, y, w, h);
        }
    }
    for (int c = node.child; c >= 0; c = lib_tui::node_qFind(c).next) {
        Paint(c);
    }
}

// -----------------------------------------------------------------------------

// Write TEXT to the terminal.
static void Out(strptr text) {
    algo::WriteFile(algo::Fildes(1), (u8*)text.elems, text.n_elems);
}

// Size both grids to ROWS by COLS; on a change, rewrite every cell at the
// next flush.
static void SizeGrids(int rows, int cols) {
    if (rows != lib_tui::_db.rows || cols != lib_tui::_db.cols || lib_tui::front_N() != i64(rows) * cols) {
        lib_tui::_db.rows = rows;
        lib_tui::_db.cols = cols;
        lib_tui::front_RemoveAll();
        lib_tui::back_RemoveAll();
        for (int k = 0; k < rows * cols; k++) {
            lib_tui::Cell &front = lib_tui::front_Alloc();
            lib_tui::Cell &back = lib_tui::back_Alloc();
            front.cp = back.cp = ' ';
            front.attr = back.attr = lib_tui::Attr();
        }
        lib_tui::_db.full = true;
    }
}

// Read the terminal size, and size the grids to it.
static void ReadSize() {
    struct winsize ws;
    ws.ws_row = 0, ws.ws_col = 0;
    (void)ioctl(1, TIOCGWINSZ, &ws);
    SizeGrids(ws.ws_row > 0 ? ws.ws_row : 24, ws.ws_col > 0 ? ws.ws_col : 80);
}

// Append to OUT the bytes that bring the terminal from front to back: each
// run of cells where back differs from front, inside one synchronized update,
// then the cursor; copy back to front.  After a full flush every cell is
// written.  A terminal may draw a character that is not ASCII wider or
// narrower than CharWidth says, so the cell after one starts with an absolute
// move: no width mismatch shifts a later cell off the place front records.
void lib_tui::FlushTo(algo::cstring &out) {
    out << "\033[?2026h";
    bool full = lib_tui::_db.full;
    lib_tui::_db.full = false;
    if (full) {
        out << "\033[0m\033[2J";
    }
    bool sgr = false; // the terminal's attribute is known: cur holds it
    lib_tui::Attr cur;
    for (int y = 0; y < lib_tui::_db.rows; y++) {
        int x = 0;
        while (x < lib_tui::_db.cols) {
            u64 k = u64(y) * lib_tui::_db.cols + x;
            lib_tui::Cell &b = lib_tui::back_qFind(k);
            lib_tui::Cell &f = lib_tui::front_qFind(k);
            if (!full && b.cp == f.cp && b.attr.value == f.attr.value) {
                x++;
                continue;
            }
            if (b.cp == 0 && x > 0) {
                x--;
            }
            out << "\033[" << (y + 1) << ";" << (x + 1) << "H";
            bool jump = false; // the last character written may have moved the cursor anywhere
            while (x < lib_tui::_db.cols) {
                u64 j = u64(y) * lib_tui::_db.cols + x;
                lib_tui::Cell &bc = lib_tui::back_qFind(j);
                lib_tui::Cell &fc = lib_tui::front_qFind(j);
                if (!full && bc.cp == fc.cp && bc.attr.value == fc.attr.value && bc.cp != 0) {
                    break;
                }
                if (bc.cp != 0) {
                    if (jump) {
                        out << "\033[" << (y + 1) << ";" << (x + 1) << "H";
                    }
                    if (!sgr || bc.attr.value != cur.value) {
                        out << SgrText(bc.attr);
                        cur = bc.attr;
                        sgr = true;
                    }
                    AppendUtf8(out, bc.cp);
                    jump = bc.cp >= 0x80;
                }
                fc = bc;
                x++;
            }
        }
    }
    out << "\033[0m";
    if (lib_tui::_db.cur_y >= 0) {
        out << "\033[" << (lib_tui::_db.cur_y + 1) << ";" << (lib_tui::_db.cur_x + 1) << "H\033[?25h";
    } else {
        out << "\033[?25l";
    }
    out << "\033[?2026l";
}

// Write to the terminal what changed since the last flush (FlushTo).
static void Flush() {
    tempstr out;
    lib_tui::FlushTo(out);
    Out(out);
}

// Return the node zoom shows, _db.zoomid; NULL out of zoom, or when the scene
// holds no such node.
lib_tui::FNode *lib_tui::ZoomedNode() {
    return _db.zoom ? FindNode(_db.zoomid) : NULL;
}

// Begin zoom when ON, on the focused node, or the target of a focused input;
// else end it, giving the focus back to the node that held it when it began,
// and hiding the node shown with the zoomed one.
void lib_tui::SetZoom(bool on) {
    lib_tui::FNode *node = FindNode(_db.focus);
    if (on && node) {
        _db.zoomid = node->nodetype == lib_tui_FNode_nodetype_input ? node->target : node->id;
        _db.zoomfocus = _db.focus;
    } else if (!on && _db.zoom) {
        _db.focus = _db.zoomfocus;
        _db.zoomwith = "";
    }
    _db.zoom = on && node && _db.zoomid != "";
    _db.full = true;
}

// True when the terminal's size differs from the one the last frame drew, so
// the app draws again and the layout follows the new size.  Empty the winch
// pipe, so its next resize is a new report.
bool lib_tui::ResizedQ() {
    char buf[64];
    while (ValidQ(_db.winch.fildes) && read(_db.winch.fildes.value, buf, sizeof(buf)) > 0) {
    }
    struct winsize ws;
    ws.ws_row = 0, ws.ws_col = 0;
    (void)ioctl(1, TIOCGWINSZ, &ws);
    return _db.active && ws.ws_row > 0 && ws.ws_col > 0 && (ws.ws_row != _db.rows || ws.ws_col != _db.cols);
}

// Return the hint items of zoom that the library binds, a line each, as
// HandleKey reads them; each item a keyval of its own (Keyval would join
// items on one line two spaces apart).
static tempstr ZoomKeys() {
    tempstr back, edit, scroll;
    back << Keyval("back", strptr("Esc C-f"));
    edit << Keyval("edit", strptr("v"));
    scroll << Keyval("scroll", strptr("Up Down PgUp PgDn ^ $"));
    tempstr ret;
    ret << back << eol << edit << eol << scroll << eol;
    return ret;
}

// Lay the scene out over a screen of ROWS by COLS and paint it into back.
// Under zoom the zoomed node fills the screen with no border, its head row
// naming the keys of zoom (_db.zoomhint, else ZoomKeys) in place of its own,
// since only those keys act; the node _db.zoomwith names, when the app shows one, takes
// its size at the bottom, with its border or rule; nothing else shows.
void lib_tui::Render(int rows, int cols) {
    SizeGrids(rows, cols);
    for (int k = 0; k < back_N(); k++) {
        back_qFind(k).cp = ' ';
        back_qFind(k).attr = lib_tui::Attr();
    }
    _db.cur_y = -1;
    if (node_N() > 0) {
        lib_tui::FNode *zoomed = ZoomedNode();
        if (zoomed) {
            lib_tui::FNode *with = _db.zoomwith != "" ? FindNode(_db.zoomwith) : NULL;
            int wh = with ? i32_Min(i32_Max(with->size, 1), rows - 2) : 0;
            zoomed->border = false;
            zoomed->rule = false;
            zoomed->sep = false;
            zoomed->head = _db.zoomhint != "" ? tempstr(_db.zoomhint) : ZoomKeys();
            Layout(NodeIndex(*zoomed), 0, 0, cols, rows - wh);
            Paint(NodeIndex(*zoomed));
            if (with) {
                Layout(NodeIndex(*with), 0, rows - wh, cols, wh);
                Paint(NodeIndex(*with));
            }
        } else {
            Layout(0, 0, 0, cols, rows);
            Paint(0);
        }
    }
}

// Return the characters of row Y of back, the frame painted; with SGR, each
// run of cells whose attribute differs from the cell before it (the
// terminal's default before the first) starts with the escape that sets it
// (SgrText), and a row ending off the default ends with a reset.
tempstr lib_tui::BackRow(int y, bool sgr DFLTVAL(false)) {
    tempstr ret;
    lib_tui::Attr cur;
    for (int x = 0; x < _db.cols && y >= 0 && y < _db.rows; x++) {
        lib_tui::Cell &cell = BackCell(x, y);
        if (cell.cp != 0 && sgr && cell.attr.value != cur.value) {
            ret << SgrText(cell.attr);
            cur = cell.attr;
        }
        if (cell.cp != 0) {
            AppendUtf8(ret, cell.cp);
        }
    }
    if (cur.value != lib_tui::Attr().value) {
        ret << "\033[0m";
    }
    return ret;
}

// End the frame: render the scene over the terminal and write what changed;
// headless (BeginHeadless), render it into back alone, which BackRow reads.
void lib_tui::EndFrame() {
    if (_db.active) {
        ReadSize();
        Render(_db.rows, _db.cols);
        Flush();
    } else if (_db.headless) {
        Render(_db.rows, _db.cols);
    }
}

// -----------------------------------------------------------------------------

// Scroll the text node with id ID by DELTA rows; scrolling to its end makes it
// follow new lines again.  A delta of INT_MIN goes to the top, INT_MAX to the
// end.  A scroll wins over the top line a splice kept (anchor): it starts
// from that line when the rows above it are measured, else from the top row.
void lib_tui::Scroll(strptr id, int delta) {
    lib_tui::FScroll &scroll = GetScroll(id);
    if (scroll.anchor >= 0 && scroll.anchor < scroll.measured) {
        scroll.top = RowBegin(scroll, scroll.anchor) + scroll.anchoroff;
    }
    scroll.anchor = -1;
    int maxtop = i32_Max(scroll.nrow - scroll.h, 0);
    if (scroll.follow) {
        scroll.top = maxtop;
    }
    i64 top = delta == INT_MIN ? 0 : delta == INT_MAX ? maxtop : i64(scroll.top) + delta;
    scroll.top = int(i64_Max(i64_Min(top, maxtop), 0));
    scroll.follow = delta == INT_MAX || (delta != INT_MIN && scroll.top >= maxtop);
}

// Take KEY, one the app does not bind; see the file header.  Return false
// for a key nothing took.
bool lib_tui::HandleKey(lib_rl::Key key) {
    bool ret = true;
    lib_tui::FNode *node = FindNode(_db.focus);
    lib_tui::FNode *zoomed = ZoomedNode();
    bool input = node && node->nodetype == lib_tui_FNode_nodetype_input;
    bool textfocus = !input && (zoomed || (node && node->nodetype == lib_tui_FNode_nodetype_text));
    bool scroll = input ? node->target != "" : textfocus;
    if (zoomed && key.value == lib_rl_Key_esc && _db.zoomwith != "") {
        _db.zoomwith = "";
        _db.focus = _db.zoomfocus;
        _db.full = true;
    } else if (key.value == lib_rl_Key_ctrl_f || (zoomed && key.value == lib_rl_Key_esc)) {
        SetZoom(!zoomed);
    } else if (key.value == lib_rl_Key_ctrl_l) {
        _db.full = true;
    } else if (textfocus && key.value == 'v') {
        (void)EditFocus();
    } else if (scroll && key.value == lib_rl_Key_page_up) {
        ScrollFocus(-1, true);
    } else if (scroll && (key.value == lib_rl_Key_page_down || (textfocus && key.value == ' '))) {
        ScrollFocus(1, true);
    } else if (textfocus && key.value == lib_rl_Key_up) {
        ScrollFocus(-1, false);
    } else if (textfocus && key.value == lib_rl_Key_down) {
        ScrollFocus(1, false);
    } else if (textfocus && (key.value == lib_rl_Key_home || key.value == '^')) {
        ScrollFocus(INT_MIN, false);
    } else if (textfocus && (key.value == lib_rl_Key_end || key.value == '$')) {
        ScrollFocus(INT_MAX, false);
    } else if (input && lib_rl::PasteKeyQ(key)) {
        lib_rl::ApplyPaste(key, PasteText());
    } else if (input) {
        lib_rl::ApplyKey(key);
    } else if (zoomed) {
    } else {
        ret = false;
    }
    return ret;
}

// Return the id of the text node the scroll keys move: the zoomed node, else
// the focused text node, else the node a focused input names in target;
// empty when none.
static strptr ScrollId() {
    lib_tui::FNode *node = lib_tui::FindNode(lib_tui::_db.focus);
    lib_tui::FNode *zoomed = lib_tui::ZoomedNode();
    bool input = node && node->nodetype == lib_tui_FNode_nodetype_input;
    return input ? strptr(node->target)
        : zoomed ? strptr(zoomed->id)
        : node && node->nodetype == lib_tui_FNode_nodetype_text ? strptr(node->id) : strptr();
}

// Scroll the text node the scroll keys move (ScrollId) by DELTA rows, or
// DELTA pages when PAGE (a row short of its height); INT_MIN goes to the
// top, INT_MAX to the end.  Return false when no node scrolls.
bool lib_tui::ScrollFocus(int delta, bool page) {
    strptr id(ScrollId());
    if (id != "") {
        int h = i32_Max(GetScroll(id).h - 1, 1);
        Scroll(id, page && delta != INT_MIN && delta != INT_MAX ? delta * h : delta);
    }
    return id != "";
}

// Return the text of text node NODE: the lines its scroll state holds, a
// newline ending each, for a Lines node, else the text it was given.
static tempstr NodeText(lib_tui::FNode &node) {
    tempstr ret;
    if (node.lines) {
        lib_tui::FScroll &scroll = GetScroll(node.id);
        ind_beg(lib_tui::scroll_line_curs, line, scroll) {
            ret << line << '\n';
        }ind_end;
    } else {
        ret = node.text;
    }
    return ret;
}

// Open the text of the zoomed node, else the focused text node, in the
// editor (EditText); return false when neither holds the focus.
bool lib_tui::EditFocus() {
    lib_tui::FNode *node = FindNode(_db.focus);
    lib_tui::FNode *zoomed = ZoomedNode();
    lib_tui::FNode *text = zoomed ? zoomed : node && node->nodetype == lib_tui_FNode_nodetype_text ? node : NULL;
    if (text) {
        (void)EditText(NodeText(*text));
    }
    return text != NULL;
}

// Open the text of text node ID in the editor (EditText), its lines for a
// Lines node; return false when the scene has no text node ID.
bool lib_tui::EditNode(strptr id) {
    lib_tui::FNode *node = FindNode(id);
    bool ret = node && node->nodetype == lib_tui_FNode_nodetype_text;
    if (ret) {
        (void)EditText(NodeText(*node));
    }
    return ret;
}

// Return TEXT with its escape sequences taken out.
tempstr lib_tui::Plain(strptr text) {
    tempstr ret;
    lib_tui::Attr attr;
    u32 cp = 0;
    int i = 0;
    while (i < ch_N(text)) {
        int beg = i;
        if (NextChar(text, i, attr, cp)) {
            ret << strptr(text.elems + beg, i - beg);
        }
    }
    return ret;
}

// Put the terminal in the modes the library draws in: raw, signals off, the
// alternate screen, the cursor hidden, autowrap off, bracketed paste on, so a
// paste arrives marked and never as keys; repaint every cell next.
static void TermTake() {
    struct termios tio;
    if (tcgetattr(0, &tio) == 0) {
        tio.c_iflag &= ~tcflag_t(ICRNL | IXON);
        tio.c_lflag &= ~tcflag_t(ICANON | ECHO | ISIG | IEXTEN);
        tio.c_cc[VMIN] = 1;
        tio.c_cc[VTIME] = 0;
        (void)tcsetattr(0, TCSADRAIN, &tio);
    }
    Out("\033[?1049h\033[?25l\033[?7l\033[?2004h\033[2J");
    algo::SetBlockingMode(algo::Fildes(0), false);
    lib_tui::_db.full = true;
}

// Give the terminal back the modes Begin found.
static void TermGive() {
    Out("\033[0m\033[?2004l\033[?7h\033[?25h\033[?1049l");
    struct termios tio;
    if (tcgetattr(0, &tio) == 0) {
        tio.c_iflag = tcflag_t(lib_tui::_db.tio_iflag);
        tio.c_lflag = tcflag_t(lib_tui::_db.tio_lflag);
        tio.c_cc[VMIN] = lib_tui::_db.tio_vmin;
        tio.c_cc[VTIME] = lib_tui::_db.tio_vtime;
        (void)tcsetattr(0, TCSADRAIN, &tio);
    }
    algo::SetBlockingMode(algo::Fildes(0), true);
}

// Run shell command CMD with the terminal handed to it: the screen and the
// modes the library draws in are given back first, and taken again, every
// cell repainted, when it exits.  Return its exit code.
int lib_tui::RunInTerminal(strptr cmd) {
    if (_db.active) {
        TermGive();
    }
    int ret = algo::WaitStatusToExitCode(algo::SysCmd(cmd, algo::FailokQ(true)));
    if (_db.active) {
        TermTake();
    }
    return ret;
}

// Open TEXT, its escapes taken out, in the editor (EditFile), and return the
// file as the editor left it; the file goes when it does.
tempstr lib_tui::EditText(strptr text) {
    char *dir = getenv("TMPDIR");
    tempstr file;
    tempstr ret;
    file << (dir && dir[0] ? strptr(dir) : strptr("/tmp")) << "/lib_tui." << getpid() << ".txt";
    if (algo::SafeStringToFile(Plain(text), file, 0600, false)) {
        (void)EditFile(file);
        ret = algo::FileToString(file, algo::FileFlags());
        (void)unlink(Zeroterm(file));
    }
    return ret;
}

// Open FILE itself in the editor ($VISUAL, $EDITOR, else vi), which owns the
// terminal until it exits; return its exit code.
int lib_tui::EditFile(strptr file) {
    char *visual = getenv(algo_lib::dev_envvar_VISUAL);
    char *editor = getenv(algo_lib::dev_envvar_EDITOR);
    tempstr cmd;
    cmd << (visual && visual[0] ? strptr(visual) : editor && editor[0] ? strptr(editor) : strptr("vi")) << " ";
    algo::strptr_PrintBash(file, cmd);
    return RunInTerminal(cmd);
}

// -----------------------------------------------------------------------------

// Keep the lines that prlog prints, the last _db.logcap of them.
static void Prlog(algo_lib::FLogcat *logcat, algo::SchedTime time, strptr str) {
    (void)logcat;
    (void)time;
    ind_beg(algo::Line_curs, line, str) {
        lib_tui::logline_Alloc() = line;
    }ind_end;
    int cap = lib_tui::_db.logcap;
    if (lib_tui::logline_N() > 2 * cap) {
        int drop = int(lib_tui::logline_N()) - cap;
        for (int k = 0; k < cap; k++) {
            lib_tui::logline_qFind(k) = lib_tui::logline_qFind(k + drop);
        }
        while (lib_tui::logline_N() > cap) {
            lib_tui::logline_RemoveLast();
        }
    }
}

// SIGWINCH handler: tell the event loop through the winch pipe.
static void OnWinch(int) {
    int err = errno;
    if (ValidQ(lib_tui::_db.winch_write)) {
        (void)!write(lib_tui::_db.winch_write.value, "w", 1);
    }
    errno = err;
}

// A resize was reported: call the app's input hook, which reads the size
// with ResizedQ, as it reads keys.
static void OnWinchRead() {
    algo_lib::callback_Call(lib_tui::_db.iohook, lib_tui::_db.iohook);
}

// Take the terminal for application APP with input prompt PROMPT: raw mode
// with signals off, so Ctrl-C arrives as a key; the alternate screen with the
// cursor hidden and autowrap off; standard input non-blocking in the event
// loop; prlog into _db.logline; lib_rl editing the input line.  The size
// is read at once, so the app's first frame lays out to the terminal's.
void lib_tui::Begin(strptr app, strptr prompt) {
    if (!_db.active) {
        struct termios tio;
        if (tcgetattr(0, &tio) == 0) {
            _db.tio_iflag = tio.c_iflag;
            _db.tio_lflag = tio.c_lflag;
            _db.tio_vmin = tio.c_cc[VMIN];
            _db.tio_vtime = tio.c_cc[VTIME];
        }
        TermTake();
        ReadSize();
        _db.active = true;
        _db.iohook.fildes = algo::Fildes(0);
        IOEvtFlags flags;
        read_Set(flags, true);
        algo_lib::IohookAdd(_db.iohook, flags);
        int fds[2];
        if (algo::Pipe2(fds, O_NONBLOCK | O_CLOEXEC) == 0) {
            _db.winch.fildes = algo::Fildes(fds[0]);
            _db.winch_write = algo::Fildes(fds[1]);
            callback_Set0(_db.winch, OnWinchRead);
            algo_lib::IohookAdd(_db.winch, flags);
            struct sigaction sa;
            memset(&sa, 0, sizeof(sa));
            sa.sa_handler = OnWinch;
            sa.sa_flags = SA_RESTART;
            sigemptyset(&sa.sa_mask);
            (void)sigaction(SIGWINCH, &sa, NULL);
        }
        _db.Prlog = algo_lib::_db.Prlog;
        algo_lib::_db.Prlog = ::Prlog;
        lib_rl::BeginEmbed(app, prompt);
    }
}

// Take no terminal for application APP with input prompt PROMPT: a screen
// of ROWS by COLS cells that EndFrame paints into back and writes nowhere,
// prlog into _db.logline, lib_rl editing the input line.  The app feeds the
// keys itself (QueueKey); a test drives an app so (lltui -ui -keys).
void lib_tui::BeginHeadless(strptr app, strptr prompt, int rows, int cols) {
    if (!_db.active && !_db.headless) {
        _db.headless = true;
        SizeGrids(rows, cols);
        _db.Prlog = algo_lib::_db.Prlog;
        algo_lib::_db.Prlog = ::Prlog;
        lib_rl::BeginEmbed(app, prompt);
    }
}

// In a child forked with no exec, let go of the terminal without touching it:
// give prlog its function back, so the child's lines go to its own stdout
// and stderr, and hold the terminal no more; the parent keeps drawing on it.
void lib_tui::Forget() {
    if (_db.active || _db.headless) {
        algo_lib::_db.Prlog = _db.Prlog;
    }
    _db.active = false;
    _db.headless = false;
}

// Give the terminal back as Begin found it, prlog its function, and SIGWINCH
// its default; close the winch pipe.  After BeginHeadless, give prlog back.
void lib_tui::End() {
    if (_db.headless) {
        _db.headless = false;
        algo_lib::_db.Prlog = _db.Prlog;
    }
    if (_db.active) {
        _db.active = false;
        algo_lib::_db.Prlog = _db.Prlog;
        TermGive();
        algo::Refurbish(_db.iohook);
        signal(SIGWINCH, SIG_DFL);
        algo::Refurbish(_db.winch);
        algo_lib::Close(_db.winch_write);
    }
}

// Give the terminal back when the library's state goes away.
void lib_tui::iohook_Cleanup() {
    End();
}

// Queue KEY for NextKey, and the text of a paste key beside it: ReadInput
// queues the keys a terminal sent, a headless app the keys it reads.
void lib_tui::QueueKey(lib_rl::Key key) {
    if (lib_rl::PasteKeyQ(key)) {
        lib_tui::paste_Alloc() = lib_rl::_db.paste;
    }
    lib_tui::key_Alloc() = key;
}

// Return whether a byte waits on standard input within MSEC milliseconds.  A
// signal (a child's SIGCHLD) that cuts the wait short resumes it for the time
// left, so a lone Esc never stays pending to merge with the next key.
static bool InputWithinQ(int msec) {
    algo::UnTime deadline = algo::CurrUnTime() + algo::UnDiffMsecs(msec);
    struct pollfd pfd;
    pfd.fd = 0;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int rc = poll(&pfd, 1, msec);
    while (rc < 0 && errno == EINTR) {
        i64 left = (deadline - algo::CurrUnTime()).value / (algo::UNTIME_PER_SEC / 1000);
        rc = poll(&pfd, 1, int(i64_Max(left, 0)));
    }
    return rc != 0;
}

// True when KEY, a decoded key, ends a line: CR or LF.
static bool LineBreakKeyQ(lib_rl::Key key) {
    return key.value == lib_rl_Key_ctrl_m || key.value == lib_rl_Key_ctrl_j;
}

// True when KEY, a decoded key, types a byte of text: a printable ASCII byte
// or a byte of a UTF-8 sequence.
static bool TextKeyQ(lib_rl::Key key) {
    return key.value >= 0x20 && key.value < 0x100 && key.value != lib_rl_Key_backspace;
}

// Queue for NextKey the keys BYTES complete, the bytes one read of the
// terminal returned, then the piece of an open paste they hold
// (PasteChunkMaybe).  A person types one key per read, and a terminal
// writes a paste whole, so bytes that hold a line break and text, outside
// any key or bracketed paste begun, are a paste the terminal sent unmarked:
// one paste_bare key with the bytes as its text, so no line of it submits.
// A lone Enter, or keys alone (an arrow and Enter), stay keys.
void lib_tui::TakeChunk(strptr bytes) {
    int first = key_N();
    bool bare = lib_rl::_db.keystate.value == lib_rl_Keystate_plain;
    bool brk = false;
    bool text = false;
    lib_rl::Key key;
    for (int k = 0; k < ch_N(bytes); k++) {
        if (lib_rl::DecodeByte(u8(bytes.elems[k]), key)) {
            QueueKey(key);
            brk = brk || LineBreakKeyQ(key);
            text = text || TextKeyQ(key);
            bare = bare && !lib_rl::PasteKeyQ(key);
        }
    }
    bare = bare && brk && text && lib_rl::_db.keystate.value == lib_rl_Keystate_plain;
    if (bare) {
        while (key_N() > first) {
            key_RemoveLast();
        }
        lib_rl::BarePaste(bytes, key);
        QueueKey(key);
    } else if (lib_rl::PasteChunkMaybe(key)) {
        QueueKey(key);
    }
}

// Queue the Esc the decoder holds as the Esc key, when the decoder holds a
// lone Esc: the caller knows no byte followed it in time.
void lib_tui::EndEsc() {
    lib_rl::Key key;
    if (lib_rl::EndEscMaybe(key)) {
        QueueKey(key);
    }
}

// Read every byte waiting on standard input, as one read of the terminal
// (TakeChunk), and queue the keys they complete, for NextKey; an Esc with
// no byte after it within 30 ms is the Esc key.  A paste open at the end of
// the read goes out with what it holds, so its text never waits for a key;
// one that stays open 1 s with no byte lost its end marker, and the next byte
// starts a key.  Return false at the end of input.
bool lib_tui::ReadInput() {
    u8 buf[4096];
    bool ret = true;
    bool more = true;
    tempstr bytes;
    if ((algo::CurrUnTime() - _db.paste_time).value > algo::UnDiffSecs(1).value) {
        lib_rl::EndPaste();
    }
    while (more) {
        ssize_t n = read(0, buf, sizeof(buf));
        if (n > 0) {
            bytes << strptr((char*)buf, int(n));
        } else {
            ret = !(n == 0);
            more = false;
        }
    }
    TakeChunk(bytes);
    if (lib_rl::_db.keystate.value == lib_rl_Keystate_paste) {
        _db.paste_time = algo::CurrUnTime();
    }
    if (ret && lib_rl::_db.keystate.value == lib_rl_Keystate_esc && !InputWithinQ(30)) {
        EndEsc();
    }
    return ret;
}

// Take the next key ReadInput queued into KEY; return false when none waits.
// A paste key's text is PasteText until the next call.
bool lib_tui::NextKey(lib_rl::Key &key) {
    bool ret = _db.key_pos < key_N();
    if (ret) {
        key = key_qFind(_db.key_pos++);
        _db.paste_pos += lib_rl::PasteKeyQ(key);
    } else {
        key_RemoveAll();
        paste_RemoveAll();
        _db.key_pos = 0;
        _db.paste_pos = 0;
    }
    return ret;
}

// The text of the paste key NextKey returned last, as the terminal sent it;
// empty when it returned none.
strptr lib_tui::PasteText() {
    return _db.paste_pos > 0 && _db.paste_pos <= paste_N() ? strptr(paste_qFind(_db.paste_pos - 1)) : strptr();
}
