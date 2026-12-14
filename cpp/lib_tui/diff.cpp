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
// Source: cpp/lib_tui/diff.cpp
//
// A line diff marks each line of two texts: kept by both, removed from the
// old, or added in the new.  The shared lines are the longest common
// subsequence of the lines between the texts' shared head and tail, so a
// diff costs the product of the changed spans alone; within a run of changes
// the removed lines come before the added ones, as diff -u prints them.
//

#include "include/algo.h"
#include "include/lib_tui.h"

// Append each line of TEXT to LINES, without its newline.
static void SplitLines(strptr text, algo::StringAry &lines) {
    ind_beg(algo::Line_curs, line, text) {
        algo::ary_Alloc(lines) = line;
    }ind_end;
}

// Set OPS to one character per line of the diff of A against B, from line
// HEAD of each through line N-TAIL: '=' a line both keep, '-' one only A
// holds, '+' one only B holds; a run of changes lists its '-' before its '+'.
// The kept lines are the longest common subsequence (a table of the span's
// cells); a span over 4M cells reads as all removed, then all added.
static void DiffSpan(algo::StringAry &a, algo::StringAry &b, i64 head, i64 tail, cstring &ops) {
    i64 n = algo::ary_N(a) - head - tail;
    i64 m = algo::ary_N(b) - head - tail;
    algo::U32Ary lcs;
    bool table = n * m <= 4 * 1024 * 1024;
    if (table) {
        algo::aryptr<u32> cells(algo::ary_AllocN(lcs, (n + 1) * (m + 1)));
        for (i64 k = 0; k < elems_N(cells); k++) {
            cells[k] = 0;
        }
        for (i64 i = n - 1; i >= 0; i--) {
            for (i64 j = m - 1; j >= 0; j--) {
                u32 down = algo::ary_qFind(lcs, i32((i + 1) * (m + 1) + j));
                u32 right = algo::ary_qFind(lcs, i32(i * (m + 1) + j + 1));
                bool same = algo::ary_qFind(a, i32(head + i)) == algo::ary_qFind(b, i32(head + j));
                algo::ary_qFind(lcs, i32(i * (m + 1) + j)) = same ? algo::ary_qFind(lcs, i32((i + 1) * (m + 1) + j + 1)) + 1 : u32_Max(down, right);
            }
        }
    }
    tempstr del;
    tempstr add;
    i64 i = 0;
    i64 j = 0;
    // each pass takes one line of A, of B or of both; a kept line ends the run of changes before it
    while (i < n || j < m) {
        bool same = table && i < n && j < m && algo::ary_qFind(a, i32(head + i)) == algo::ary_qFind(b, i32(head + j));
        bool takea = !same && i < n && (j == m || !table || algo::ary_qFind(lcs, i32((i + 1) * (m + 1) + j)) >= algo::ary_qFind(lcs, i32(i * (m + 1) + j + 1)));
        if (same) {
            ops << del << add << '=';
            del = "";
            add = "";
        } else if (takea) {
            del << '-';
        } else {
            add << '+';
        }
        i += same || takea;
        j += same || !takea;
    }
    ops << del << add;
}

// Append to OUT hunk header "@@ -<a>,<n> +<b>,<m> @@" of a hunk whose first
// line follows old line OLDAT and new line NEWAT and that spans OLDN old and
// NEWN new lines, as diff -u numbers them: from 1, a count of 1 left out, and
// an empty side at the line before it.
static void AppendHunkHead(cstring &out, i64 oldat, i64 oldn, i64 newat, i64 newn) {
    out << "@@ -" << (oldn > 0 ? oldat + 1 : oldat);
    if (oldn != 1) {
        out << "," << oldn;
    }
    out << " +" << (newn > 0 ? newat + 1 : newat);
    if (newn != 1) {
        out << "," << newn;
    }
    out << " @@" << eol;
}

// Append to OUT a line diff of texts OLD and NEW_TEXT, a line each: a space
// then a line both keep, - then a line only OLD holds, + then a line only
// NEW_TEXT holds; a run of changes lists its - lines before its + lines.  With
// CONTEXT 0 or more, only the CONTEXT shared lines on each side of a change
// show, and each hunk opens with a line "@@ -<a>,<n> +<b>,<m> @@" as diff -u
// writes it; nothing shows when the texts are equal.  A negative CONTEXT shows
// every line and no hunk line.  The kept lines are the longest common
// subsequence of the lines between the shared head and tail; past 4M cells
// of its table, those lines read as all removed, then all added.
void lib_tui::AppendLineDiff(strptr old, strptr new_text, int context, cstring &out) {
    algo::StringAry a;
    algo::StringAry b;
    SplitLines(old, a);
    SplitLines(new_text, b);
    i64 na = algo::ary_N(a);
    i64 nb = algo::ary_N(b);
    i64 head = 0;
    while (head < na && head < nb && algo::ary_qFind(a, i32(head)) == algo::ary_qFind(b, i32(head))) {
        head++;
    }
    i64 tail = 0;
    while (tail < na - head && tail < nb - head && algo::ary_qFind(a, i32(na - 1 - tail)) == algo::ary_qFind(b, i32(nb - 1 - tail))) {
        tail++;
    }
    tempstr ops;
    for (i64 k = 0; k < head; k++) {
        ops << '=';
    }
    DiffSpan(a, b, head, tail, ops);
    for (i64 k = 0; k < tail; k++) {
        ops << '=';
    }
    i64 nop = ch_N(ops);
    // SHOW marks each op within CONTEXT ops of a change, from a walk each way
    tempstr show;
    show << ops;
    i64 last = -1;
    for (i64 k = 0; k < nop; k++) {
        last = ops.ch_elems[k] != '=' ? k : last;
        show.ch_elems[k] = context < 0 || (last >= 0 && k - last <= context) ? 'Y' : 'N';
    }
    last = -1;
    for (i64 k = nop - 1; k >= 0; k--) {
        last = ops.ch_elems[k] != '=' ? k : last;
        show.ch_elems[k] = show.ch_elems[k] == 'Y' || (last >= 0 && last - k <= context) ? 'Y' : 'N';
    }
    // each pass prints op K when shown, after a hunk line when it opens a run of shown ops
    i64 ia = 0;
    i64 ib = 0;
    for (i64 k = 0; k < nop; k++) {
        char op = ops.ch_elems[k];
        bool shown = show.ch_elems[k] == 'Y';
        if (shown && context >= 0 && (k == 0 || show.ch_elems[k - 1] == 'N')) {
            i64 oldn = 0;
            i64 newn = 0;
            for (i64 e = k; e < nop && show.ch_elems[e] == 'Y'; e++) {
                oldn += ops.ch_elems[e] != '+';
                newn += ops.ch_elems[e] != '-';
            }
            AppendHunkHead(out, ia, oldn, ib, newn);
        }
        if (shown) {
            out << (op == '=' ? ' ' : op) << (op == '+' ? algo::ary_qFind(b, i32(ib)) : algo::ary_qFind(a, i32(ia))) << eol;
        }
        ia += op != '+';
        ib += op != '-';
    }
}
