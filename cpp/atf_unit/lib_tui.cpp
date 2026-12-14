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
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Source: cpp/atf_unit/lib_tui.cpp
//

#include "include/algo.h"
#include "include/atf_unit.h"
#include "include/lib_tui.h"
#include "include/lib_rl.h"

// Return the rows of the painted frame, one per line, trailing spaces cut.
static tempstr Screen() {
    tempstr ret;
    for (int y = 0; y < lib_tui::_db.rows; y++) {
        tempstr row(lib_tui::BackRow(y));
        int n = ch_N(row);
        while (n > 0 && row.ch_elems[n - 1] == ' ') {
            n--;
        }
        ret << ch_FirstN(row, n) << "\n";
    }
    return ret;
}

// Lay out and paint a two-pane scene, then zoom:
// 1. Build a row box: a bordered sidebar of fixed width with three lines, the
//    second selected and holding a bold word that ends in a reset escape,
//    and a bordered right pane holding a text of six lines over the input
//    line.
// 2. Render it at 7 by 30, and check that the sidebar's frame and title
//    surround its lines, the text shows its last four lines (it follows its
//    end), and the input line below them shows the prompt and the line being
//    edited; check that every cell of the selected line has background
//    lib_tui.FDb.selbg and no reverse, past the reset, and the line below it
//    has neither.
// 3. Scroll the text to its top, render again, and check that its first lines
//    show.
// 4. Zoom with the focus on the input line, and check that its target, the
//    text, fills the screen with no border, under its head row naming the
//    keys of zoom.
// 5. Show the input line in zoom too (zoomwith), and check that it takes the
//    bottom row, below the first lines of the text, which stays scrolled to its top.
void atf_unit::unittest_lib_tui_Render() {
    lib_rl::_db.cmdline.prompt = "> ";
    lib_rl::_db.edit = "go";
    lib_rl::_db.point = 2;
    lib_tui::_db.focus = "cmd";
    lib_tui::SetZoom(false);
    for (int pass = 0; pass < 4; pass++) {
        lib_tui::BeginFrame();
        lib_tui::FNode &root = lib_tui::Box(-1, "root", true);
        int r = lib_tui::NodeIndex(root);
        lib_tui::FNode &side = lib_tui::Box(r, "sidepane", false);
        side.size = 10;
        side.border = true;
        side.title = "s";
        lib_tui::FNode &list = lib_tui::Text(lib_tui::NodeIndex(side), "side", "one\n\033[1mtw\033[0mo\nthree");
        list.sel = 1;
        lib_tui::FNode &right = lib_tui::Box(r, "right", false);
        right.border = true;
        int rp = lib_tui::NodeIndex(right);
        lib_tui::Text(rp, "main", "l1\nl2\nl3\nl4\nl5\nl6");
        lib_tui::FNode &cmd = lib_tui::Input(rp, "cmd");
        cmd.target = "main";
        if (pass == 1) {
            lib_tui::Scroll("main", INT_MIN);
        }
        if (pass == 2) {
            lib_tui::SetZoom(true);
        }
        if (pass == 3) {
            lib_tui::_db.zoomwith = "cmd";
        }
        lib_tui::Render(7, 30);
        tempstr want;
        if (pass == 0) {
            want << "╭─ s ────╮╭──────────────────╮\n"
                 << "│one     ││l3                │\n"
                 << "│two     ││l4                │\n"
                 << "│three   ││l5                │\n"
                 << "│        ││l6                │\n"
                 << "│        ││> go              │\n"
                 << "╰────────╯╰──────────────────╯\n";
        }
        if (pass == 1) {
            want << "╭─ s ────╮╭──────────────────╮\n"
                 << "│one     ││l1                │\n"
                 << "│two     ││l2                │\n"
                 << "│three   ││l3                │\n"
                 << "│        ││l4                │\n"
                 << "│        ││> go              │\n"
                 << "╰────────╯╰──────────────────╯\n";
        }
        if (pass == 2) {
            want << "back:\"Esc C-f\"  edit:v\nl1\nl2\nl3\nl4\nl5\nl6\n";
        }
        if (pass == 3) {
            want << "back:\"Esc C-f\"  edit:v\nl1\nl2\nl3\nl4\nl5\n> go\n";
        }
        vrfyeq_(Screen(), want);
        if (pass == 0) {
            for (int x = 1; x < 9; x++) {
                vrfyeq_(bg_Get(lib_tui::back_qFind(2 * 30 + x).attr), lib_tui::_db.selbg);
                vrfyeq_(reverse_Get(lib_tui::back_qFind(2 * 30 + x).attr), false);
                vrfyeq_(bg_Get(lib_tui::back_qFind(3 * 30 + x).attr), u32(0));
            }
        }
    }
    lib_tui::SetZoom(false);
    lib_tui::BeginFrame();
    lib_rl::_db.edit = "";
    lib_rl::_db.point = 0;
}

// Paint the text node ANCHOR, wrapped, with TEXT on a screen of 3 rows by 10
// columns, and return the screen (Screen).
static tempstr PaintAnchor(strptr text) {
    lib_tui::BeginFrame();
    lib_tui::FNode &root = lib_tui::Box(-1, "root", false);
    lib_tui::FNode &node = lib_tui::Text(lib_tui::NodeIndex(root), "anchor", text);
    node.wrap = true;
    lib_tui::Render(3, 10);
    return Screen();
}

// Keep the line at the top of a scrolled text node while its text changes:
// 1. Paint ten one-row lines l0..l9 over 3 rows, scroll to the top and 4 rows
//    down, and check that l4, l5 and l6 show.
// 2. Insert two lines before l0, and check that l4, l5 and l6 still show.
// 3. Make l1 wrap over 3 rows, and check that the rows shown stay.
// 4. Rewrite l5 in place as L5, and check that L5 shows in its row.
// 5. Delete the first four lines, then append one, and check after each that
//    the rows shown stay.
// 6. Make l4, the line at the top, wrap over 2 rows, and check that its
//    first row stays at the top.
// 7. Scroll to the end, append a line, and check that the text follows its
//    end to the new line.
void atf_unit::unittest_lib_tui_Anchor() {
    lib_tui::SetZoom(false);
    strptr tail("l4\nl5\nl6\nl7\nl8\nl9");
    (void)PaintAnchor(tempstr() << "l0\nl1\nl2\nl3\n" << tail);
    lib_tui::Scroll("anchor", INT_MIN);
    lib_tui::Scroll("anchor", 4);
    vrfyeq_(PaintAnchor(tempstr() << "l0\nl1\nl2\nl3\n" << tail), tempstr("l4\nl5\nl6\n"));
    vrfyeq_(PaintAnchor(tempstr() << "n0\nn1\nl0\nl1\nl2\nl3\n" << tail), tempstr("l4\nl5\nl6\n"));
    vrfyeq_(PaintAnchor(tempstr() << "n0\nn1\nl0\nl1xxxxxxxxxxxxxxxxxx\nl2\nl3\n" << tail), tempstr("l4\nl5\nl6\n"));
    vrfyeq_(PaintAnchor(tempstr() << "n0\nn1\nl0\nl1xxxxxxxxxxxxxxxxxx\nl2\nl3\nl4\nL5\nl6\nl7\nl8\nl9"), tempstr("l4\nL5\nl6\n"));
    vrfyeq_(PaintAnchor("l2\nl3\nl4\nL5\nl6\nl7\nl8\nl9"), tempstr("l4\nL5\nl6\n"));
    vrfyeq_(PaintAnchor("l2\nl3\nl4\nL5\nl6\nl7\nl8\nl9\nla"), tempstr("l4\nL5\nl6\n"));
    vrfyeq_(PaintAnchor("l2\nl3\nl4yyyyyyyyyy\nL5\nl6\nl7\nl8\nl9\nla"), tempstr("l4yyyyyyyy\nyy\nL5\n"));
    lib_tui::Scroll("anchor", INT_MAX);
    vrfyeq_(PaintAnchor("l2\nl3\nl4yyyyyyyyyy\nL5\nl6\nl7\nl8\nl9\nla\nlb"), tempstr("l9\nla\nlb\n"));
    lib_tui::BeginFrame();
}

// Paint the Lines node SPLICE, its lines spliced in before, on a screen of
// 3 rows by 10 columns, and return the screen (Screen).
static tempstr PaintSplice() {
    lib_tui::BeginFrame();
    lib_tui::FNode &root = lib_tui::Box(-1, "root", false);
    lib_tui::Lines(lib_tui::NodeIndex(root), "splice");
    lib_tui::Render(3, 10);
    return Screen();
}

// Show the lines spliced into a Lines node, its top line kept:
// 1. Splice in 1000 lines l0..l999, scroll to the top and 500 rows down, and
//    check that l500, l501 and l502 show, and that LineN counts 1000 and
//    EdgeLine names lines 500 and 502.
// 2. Replace line 10 with two lines, and check that l500 stays at the top.
// 3. Remove lines 0 to 99, and check that l500 stays at the top.
// 4. Replace l501 in place, and check that the new line shows in its row.
// 5. Append a line past the end, scroll to the end, append another, and
//    check that the node follows its end to the new line.
void atf_unit::unittest_lib_tui_Splice() {
    lib_tui::SetZoom(false);
    tempstr text;
    for (int i = 0; i < 1000; i++) {
        text << "l" << i << "\n";
    }
    lib_tui::SpliceLines("splice", 0, 0, text);
    (void)PaintSplice();
    lib_tui::Scroll("splice", INT_MIN);
    lib_tui::Scroll("splice", 500);
    vrfyeq_(PaintSplice(), tempstr("l500\nl501\nl502\n"));
    vrfyeq_(lib_tui::LineN("splice"), 1000);
    vrfyeq_(lib_tui::EdgeLine("splice", false), 500);
    vrfyeq_(lib_tui::EdgeLine("splice", true), 502);
    lib_tui::SpliceLines("splice", 10, 1, "n10\nn10b\n");
    vrfyeq_(PaintSplice(), tempstr("l500\nl501\nl502\n"));
    lib_tui::SpliceLines("splice", 0, 100, "");
    vrfyeq_(PaintSplice(), tempstr("l500\nl501\nl502\n"));
    lib_tui::SpliceLines("splice", lib_tui::EdgeLine("splice", false) + 1, 1, "L501\n");
    vrfyeq_(PaintSplice(), tempstr("l500\nL501\nl502\n"));
    lib_tui::SpliceLines("splice", INT_MAX, 0, "la\n");
    lib_tui::Scroll("splice", INT_MAX);
    lib_tui::SpliceLines("splice", INT_MAX, 0, "lb\n");
    vrfyeq_(PaintSplice(), tempstr("l999\nla\nlb\n"));
    lib_tui::BeginFrame();
}

// Paint windows under rules, and a separator:
// 1. Build a column: a row of a sidebar 5 wide, with a rule titled s and a
//    separator, holding one line, beside a text of three lines; below it a
//    box with a rule titled dir, which holds a text of one line and the
//    input line.
// 2. Render it at 5 by 20, and check that the sidebar's rule meets its
//    separator in a tee, the separator runs down its right edge, the text
//    beside it shows its last two lines, the rule of the box spans the width
//    with its title at the left, and the box's text and input line take the
//    rows below it, with no side or bottom edge.
void atf_unit::unittest_lib_tui_Rule() {
    lib_rl::_db.cmdline.prompt = "> ";
    lib_rl::_db.edit = "go";
    lib_rl::_db.point = 2;
    lib_tui::_db.focus = "";
    lib_tui::SetZoom(false);
    lib_tui::BeginFrame();
    lib_tui::FNode &root = lib_tui::Box(-1, "root", false);
    int r = lib_tui::NodeIndex(root);
    lib_tui::FNode &top = lib_tui::Box(r, "top", true);
    int t = lib_tui::NodeIndex(top);
    lib_tui::FNode &side = lib_tui::Box(t, "sidepane", false);
    side.size = 5;
    side.rule = true;
    side.sep = true;
    side.title = "s";
    lib_tui::Text(lib_tui::NodeIndex(side), "side", "a");
    lib_tui::Text(t, "main", "l1\nl2\nl3");
    lib_tui::FNode &pane = lib_tui::Box(r, "cmdpane", false);
    pane.size = 3;
    pane.rule = true;
    pane.title = "dir";
    int p = lib_tui::NodeIndex(pane);
    lib_tui::Text(p, "said", "ok");
    lib_tui::FNode &cmd = lib_tui::Input(p, "cmd");
    cmd.size = 1;
    lib_tui::Render(5, 20);
    tempstr want;
    want << "─ s─┬l2\n"
         << "a   │l3\n"
         << "─ dir ──────────────\n"
         << "ok\n"
         << "> go\n";
    vrfyeq_(Screen(), want);
    lib_tui::BeginFrame();
    lib_rl::_db.edit = "";
    lib_rl::_db.point = 0;
}

// Keep a head row on a text node's first row:
// 1. A text node of 6 lines, 4 rows high, with 3 hint items, shows the hint
//    items on its first row, two spaces apart, over its first 3 lines.
// 2. Scrolled to its end, the text moves and the head row stays.
// 3. On a narrower screen, the item that does not fit and those after it go.
// 4. A node one row high shows its text and no head row.
// 5. Check that the head row paints gray.
void atf_unit::unittest_lib_tui_Head() {
    lib_tui::_db.focus = "";
    lib_tui::SetZoom(false);
    lib_tui::BeginFrame();
    lib_tui::FNode &main = lib_tui::Text(-1, "main", "l1\nl2\nl3\nl4\nl5\nl6");
    main.head = "select:s\nunselect:u\ndelete:x\n";
    lib_tui::Scroll("main", INT_MIN);
    lib_tui::Render(4, 30);
    tempstr want;
    want << "select:s  unselect:u  delete:x\n" << "l1\nl2\nl3\n";
    vrfyeq_(Screen(), want);
    lib_tui::Scroll("main", INT_MAX);
    lib_tui::Render(4, 30);
    want = "";
    want << "select:s  unselect:u  delete:x\n" << "l4\nl5\nl6\n";
    vrfyeq_(Screen(), want);
    lib_tui::Render(4, 25);
    want = "";
    want << "select:s  unselect:u\n" << "l4\nl5\nl6\n";
    vrfyeq_(Screen(), want);
    vrfyeq_(fg_Get(lib_tui::back_qFind(0).attr), u32(8 + 1));
    lib_tui::Render(1, 25);
    vrfyeq_(Screen(), tempstr("l6\n"));
    lib_tui::BeginFrame();
}

// Wrap the input line over its rows:
// 1. Edit a line of 25 characters after a prompt of 2, and check that
//    InputRows gives 3 rows at width 10.
// 2. Render an input node of 2 rows that wraps, and check that it shows the
//    last two rows, which hold the cursor at the end of the line.
// 3. Edit "ab\ncd" (a line Enter after a backslash continued), and check that
//    the newline starts a row after a dim "\" that marks the line going on: 2
//    rows, the cursor after "cd" on the second; with the cursor at the end of
//    the first line, check that it stands on the mark.
void atf_unit::unittest_lib_tui_InputWrap() {
    lib_rl::_db.cmdline.prompt = "> ";
    lib_rl::_db.edit = "abcdefghijklmnopqrstuvwxy";
    lib_rl::_db.point = 25;
    lib_tui::_db.focus = "cmd";
    lib_tui::SetZoom(false);
    vrfyeq_(lib_tui::InputRows(10), 3);
    lib_tui::BeginFrame();
    lib_tui::FNode &root = lib_tui::Box(-1, "root", false);
    lib_tui::FNode &cmd = lib_tui::Input(lib_tui::NodeIndex(root), "cmd");
    cmd.size = 2;
    cmd.wrap = true;
    lib_tui::Render(2, 10);
    vrfyeq_(Screen(), tempstr("ijklmnopqr\nstuvwxy\n"));
    vrfyeq_(lib_tui::_db.cur_y, 1);
    vrfyeq_(lib_tui::_db.cur_x, 7);
    lib_rl::_db.edit = "ab\ncd";
    lib_rl::_db.point = 5;
    vrfyeq_(lib_tui::InputRows(10), 2);
    lib_tui::Render(2, 10);
    vrfyeq_(Screen(), tempstr("> ab\\\ncd\n"));
    vrfyeq_(lib_tui::dim_Get(lib_tui::back_qFind(4).attr), true);
    vrfyeq_(lib_tui::dim_Get(lib_tui::back_qFind(3).attr), false);
    vrfyeq_(lib_tui::_db.cur_y, 1);
    vrfyeq_(lib_tui::_db.cur_x, 2);
    lib_rl::_db.point = 2;
    lib_tui::Render(2, 10);
    vrfyeq_(lib_tui::_db.cur_y, 0);
    vrfyeq_(lib_tui::_db.cur_x, 4);
    lib_tui::BeginFrame();
    lib_rl::_db.edit = "";
    lib_rl::_db.point = 0;
}

// Width and Fit count columns:
// 1. Check that a color escape takes no column and a wide character two:
//    U+2705 and U+1F680, wide emoji, take two, and U+1F321, an emoji drawn
//    narrow, and U+25CF, of ambiguous width, take one.
// 2. Check that Fit pads to the width, cuts past it, keeps the escapes after a
//    cut, and pads on the left when it aligns right.
void atf_unit::unittest_lib_tui_Fit() {
    vrfyeq_(lib_tui::Width("abc"), 3);
    vrfyeq_(lib_tui::Width("\033[1mab\033[0m"), 2);
    vrfyeq_(lib_tui::Width("日本"), 4);
    vrfyeq_(lib_tui::Width("\xe2\x9c\x85"), 2);
    vrfyeq_(lib_tui::Width("\xf0\x9f\x9a\x80"), 2);
    vrfyeq_(lib_tui::Width("\xf0\x9f\x8c\xa1"), 1);
    vrfyeq_(lib_tui::Width("\xe2\x97\x8f"), 1);
    vrfyeq_(lib_tui::Fit("ab", 4, false), "ab  ");
    vrfyeq_(lib_tui::Fit("abcdef", 3, false), "abc");
    vrfyeq_(lib_tui::Fit("\033[1mabcd\033[0m", 2, false), "\033[1mab\033[0m");
    vrfyeq_(lib_tui::Fit("7", 3, true), "  7");
    vrfyeq_(lib_tui::Fit("日本語", 5, false), "日本 ");
}

// Lay out a table with WidenCols, HeadCols and TableRow:
// 1. Widen two columns with two rows and the header, and check that a
//    column takes its widest cell, header included, and a column no row
//    fills stays 0.
// 2. Check that a row pads each column, aligns the second right, leaves the
//    empty column out, and wraps the free text past 30 columns onto a line
//    indented two columns past the text's start.
// 3. Check that a row with no free text ends at its last cell, and that
//    width 0 keeps the free text on one line.
void atf_unit::unittest_lib_tui_Table() {
    algo::U32Ary colw;
    lib_tui::WidenCols(colw, "ab\t7\t\tone two", 3);
    lib_tui::WidenCols(colw, "abcdef\t12\t\tthree", 3);
    lib_tui::HeadCols(colw, "key\tn\tempty");
    vrfyeq_(ary_N(colw), 3);
    vrfyeq_(ary_qFind(colw, 0), u32(6));
    vrfyeq_(ary_qFind(colw, 1), u32(2));
    vrfyeq_(ary_qFind(colw, 2), u32(0));
    tempstr out;
    lib_tui::TableRow("ab\t7\t\tone two three four five six", colw, "lr", 30, out);
    vrfyeq_(out, tempstr() << "ab       7  one two three four\033[0m\n" << "              five six\033[0m\n");
    out = "";
    lib_tui::TableRow("ab\t7", colw, "lr", 30, out);
    vrfyeq_(out, tempstr() << "ab       7\033[0m\n");
    out = "";
    lib_tui::TableRow("ab\t7\t\tone two three four five six", colw, "lr", 0, out);
    vrfyeq_(out, tempstr() << "ab       7  one two three four five six\033[0m\n");
}

// Tell the lines a wrapped text node shows:
// 1. Render, 3 rows by 5 columns, a text node of four lines, the second of
//    12 characters, which wraps over 3 rows, so the text takes 6 rows and
//    follows its end.
// 2. Check that the first two lines do not show, the first row of the second
//    lying above the rows shown, and the last two lines do.
// 3. Scroll the text to its top, and check that the first two lines show and
//    the last two do not.
// 4. Check that a line past the end and a node of no frame show nothing.
void atf_unit::unittest_lib_tui_LineShown() {
    lib_tui::SetZoom(false);
    lib_tui::BeginFrame();
    lib_tui::FNode &root = lib_tui::Box(-1, "root", false);
    lib_tui::FNode &text = lib_tui::Text(lib_tui::NodeIndex(root), "shown", "a\nbbbbbbbbbbbb\nc\nd");
    text.wrap = true;
    lib_tui::Render(3, 5);
    vrfyeq_(Screen(), tempstr("bb\nc\nd\n"));
    vrfyeq_(lib_tui::LineShownQ("shown", 0), false);
    vrfyeq_(lib_tui::LineShownQ("shown", 1), false);
    vrfyeq_(lib_tui::LineShownQ("shown", 2), true);
    vrfyeq_(lib_tui::LineShownQ("shown", 3), true);
    lib_tui::Scroll("shown", INT_MIN);
    vrfyeq_(lib_tui::LineShownQ("shown", 0), true);
    vrfyeq_(lib_tui::LineShownQ("shown", 1), true);
    vrfyeq_(lib_tui::LineShownQ("shown", 2), false);
    vrfyeq_(lib_tui::LineShownQ("shown", 3), false);
    vrfyeq_(lib_tui::LineShownQ("shown", 4), false);
    vrfyeq_(lib_tui::LineShownQ("noframe", 0), false);
    lib_tui::BeginFrame();
}

// Return TEXT with each escape character shown as ^[, so a check reads the
// styles a renderer wrote.
static tempstr ShowEsc(strptr text) {
    tempstr ret;
    for (int i = 0; i < elems_N(text); i++) {
        ret << (text[i] == '\033' ? strptr("^[") : strptr(text.elems + i, 1));
    }
    return ret;
}

// Render markdown for a text node 30 columns wide, behind a bullet:
// 1. Check that a paragraph wraps at 30 columns under a two-column hanging
//    lead, and that bold that spans the break starts the next line again.
// 2. Check that a heading is bold, a code span cyan, a link's text underlined
//    without its target, and snake_case keeps its underscores.
// 3. Check that list items take bullets, numbers keep theirs, and a long item
//    wraps under its own text.
// 4. Check that a blank line of the source stays one blank line.
// 5. Check that fenced code shows behind a bar, unwrapped.
// 6. Check that a table aligns its columns under a bold header and a rule,
//    and that a table wider than the node shows a row a line.
// 7. Check that WrapText keeps the spaces between words on a line, and drops
//    them where it breaks.
void atf_unit::unittest_lib_tui_Markdown() {
    tempstr out;
    lib_tui::Markdown("one two three four **five six seven eight** nine", 30, "* ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("* one two three four ^[[1mfive six^[[0m\n  ^[[0;1mseven eight^[[22m nine^[[0m\n"));
    out = "";
    lib_tui::Markdown("## Head\n\nRun `ls -l` on [the doc](x.md) for my_var.", 40, "* ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("* ^[[1mHead^[[0m\n\n  Run ^[[36mls -l^[[39m on ^[[4mthe doc^[[24m for my_var.^[[0m\n"));
    out = "";
    lib_tui::Markdown("- a\n- bb cc dd ee ff gg hh ii jj kk\n1. one", 20, "* ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("* \xe2\x80\xa2 a^[[0m\n  \xe2\x80\xa2 bb cc dd ee ff^[[0m\n    gg hh ii jj kk^[[0m\n  1. one^[[0m\n"));
    out = "";
    lib_tui::Markdown("a\n\n```\nx  y\n```\nb", 20, "* ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("* a^[[0m\n\n    ^[[90m\xe2\x94\x82^[[0m x  y\n  b^[[0m\n"));
    out = "";
    lib_tui::Markdown("| k | value |\n|---|---|\n| a | 1 |", 30, "* ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("* ^[[1mk^[[0m  ^[[1mvalue^[[0m  \n  ^[[90m\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80^[[0m\n  a^[[0m  1    ^[[0m  \n"));
    out = "";
    lib_tui::Markdown("| k | value |\n|---|---|\n| a | 1 |", 8, "* ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("* k ^[[90m\xe2\x94\x82^[[0m value\n  a ^[[90m\xe2\x94\x82^[[0m 1\n"));
    out = "";
    lib_tui::WrapText("x  y   z", 20, "", "", out);
    lib_tui::WrapText("aaaa  bbbb", 6, "", "", out);
    vrfyeq_(ShowEsc(out), tempstr("x  y   z^[[0m\naaaa^[[0m\nbbbb^[[0m\n"));
}

// Paint an ANSI color as its 256-color index:
// 1. Wrap green text of two words in 3 columns with no palette, and check the
//    second line sets the color by its ANSI code 32.
// 2. Give green the index 71, wrap again, and check the second line sets it as
//    38;5;71; then clear the palette.
void atf_unit::unittest_lib_tui_Palette() {
    cstring out;
    lib_tui::WrapText("\033[32maa bb", 3, "", "", out);
    vrfyeq_(out, "\033[32maa\033[0m\n\033[0;32mbb\033[0m\n");
    lib_tui::_db.xterm_elems[2] = 71;
    out = "";
    lib_tui::WrapText("\033[32maa bb", 3, "", "", out);
    lib_tui::_db.xterm_elems[2] = 0;
    vrfyeq_(out, "\033[32maa\033[0m\n\033[0;38;5;71mbb\033[0m\n");
}

// Break a text at its newlines:
// 1. Wrap bold "ab\ncd" led by "> " and "  ", and check that both lines are
//    bold and the second starts with "  ".
// 2. Wrap "a\n\nb" and check that the empty line between stays, led by REST.
// 3. Wrap "a  \r\nb\n" and check that \r\n breaks as \n does, the spaces
//    before it go, and the newline that ends the text adds no line.
// 4. Wrap "aa bb\ncc" in 4 columns and check that the space break and the
//    newline each start one line.
void atf_unit::unittest_lib_tui_WrapBreak() {
    tempstr out;
    lib_tui::WrapText("\033[1mab\ncd", 20, "> ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("> ^[[1mab^[[0m\n  ^[[0;1mcd^[[0m\n"));
    out = "";
    lib_tui::WrapText("a\n\nb", 20, "> ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("> a^[[0m\n  ^[[0m\n  b^[[0m\n"));
    out = "";
    lib_tui::WrapText("a  \r\nb\n", 20, "> ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("> a^[[0m\n  b^[[0m\n"));
    out = "";
    lib_tui::WrapText("aa bb\ncc", 4, "", "", out);
    vrfyeq_(ShowEsc(out), tempstr("aa^[[0m\nbb^[[0m\ncc^[[0m\n"));
}

// Lay out a text node again as its text changes between frames:
// 1. Render, 4 rows by 5 columns, a text node of four one-row lines; check
//    that every line shows.
// 2. Make the last line 12 characters, which wraps over 3 rows, render, and
//    check that the text follows its end over the new rows.
// 3. Append a line, render, and check that it shows below the wrapped rows.
// 4. Make the first line wrap and the last but one short, render, and check
//    that the rows shown follow both changes.
// 5. Render the same text again, and check that the screen stays the same.
void atf_unit::unittest_lib_tui_Relayout() {
    lib_tui::SetZoom(false);
    strptr texts[5] = {"a\nb\nc\nd", "a\nb\nc\ndddddddddddd", "a\nb\nc\ndddddddddddd\ne",
                       "aaaaaaaaaaaa\nb\nc\nd\ne", "aaaaaaaaaaaa\nb\nc\nd\ne"};
    strptr screens[5] = {"a\nb\nc\nd\n", "c\nddddd\nddddd\ndd\n", "ddddd\nddddd\ndd\ne\n", "b\nc\nd\ne\n", "b\nc\nd\ne\n"};
    for (int k = 0; k < 5; k++) {
        lib_tui::BeginFrame();
        lib_tui::FNode &root = lib_tui::Box(-1, "root", false);
        lib_tui::FNode &text = lib_tui::Text(lib_tui::NodeIndex(root), "relayout", texts[k]);
        text.wrap = true;
        lib_tui::Render(4, 5);
        vrfyeq_(Screen(), tempstr(screens[k]));
    }
    lib_tui::BeginFrame();
}

// Find a pattern in a text with lib_tui::FindMatch, and check the offset of
// each match:
// 1. Check that a lower-case pattern matches either case, and that a search
//    from past the first match finds the second.
// 2. Check that a pattern holding an upper-case letter matches that case
//    alone.
// 3. Check that an empty pattern, and one longer than the text, match
//    nothing.
void atf_unit::unittest_lib_tui_FindMatch() {
    vrfyeq_(lib_tui::FindMatch("line Alpha alpha", "alpha", 0), 5);
    vrfyeq_(lib_tui::FindMatch("line Alpha alpha", "alpha", 6), 11);
    vrfyeq_(lib_tui::FindMatch("line alpha Alpha", "Alpha", 0), 11);
    vrfyeq_(lib_tui::FindMatch("line alpha", "Alpha", 0), -1);
    vrfyeq_(lib_tui::FindMatch("line alpha", "", 0), -1);
    vrfyeq_(lib_tui::FindMatch("al", "alpha", 0), -1);
}

// Flush a frame whose changed run holds a character of ambiguous width:
// 1. Render a text of one line, "a" then U+25CF then "bc", at 2 by 10, and
//    flush it all.
// 2. Change the line to "a" U+2713 "XY", render, and flush; check that the
//    output moves the cursor to row 1 column 2 to write U+2713, then moves it
//    again to column 3 before "XY", so a terminal that draws U+2713 one column
//    wider or narrower than CharWidth places "XY" in its cells all the same.
// 3. Flush again, and check that nothing changed is written.
void atf_unit::unittest_lib_tui_FlushMove() {
    lib_tui::_db.focus = "";
    lib_tui::SetZoom(false);
    strptr lines[2] = {"a\xe2\x97\x8f" "bc", "a\xe2\x9c\x93" "XY"};
    tempstr out[3];
    for (int pass = 0; pass < 3; pass++) {
        lib_tui::BeginFrame();
        lib_tui::Text(-1, "text", lines[pass < 1 ? 0 : 1]);
        lib_tui::Render(2, 10);
        lib_tui::FlushTo(out[pass]);
    }
    vrfy_(ch_N(out[1]) > 0);
    vrfy_(FindStr(out[1], "\033[1;2H") >= 0);
    vrfy_(FindStr(out[1], "\xe2\x9c\x93\033[1;3H") >= 0);
    vrfy_(FindStr(out[1], "XY") >= 0);
    vrfy_(FindStr(out[2], "XY") < 0);
    vrfy_(FindStr(out[2], "\xe2\x9c\x93") < 0);
}

// Diff two texts by lines:
// 1. Change one line in the middle of nine with context 1: check one hunk
//    with one kept line each side, its header numbered as diff -u numbers it.
// 2. Change the first and the last of nine lines with context 1: check two
//    hunks; with context 3 they join into one.
// 3. Move a line with context -1: check every line shows, the moved line
//    removed at its old place and added at its new one, and no hunk line.
// 4. Add a line to an empty text, and diff equal texts: check the hunk
//    "@@ -0,0 +1 @@" and an empty diff.
void atf_unit::unittest_lib_tui_LineDiff() {
    tempstr out;
    lib_tui::AppendLineDiff("1\n2\n3\n4\n5\n6\n7\n8\n9\n", "1\n2\n3\n4\nfive\n6\n7\n8\n9\n", 1, out);
    vrfyeq_(out, tempstr("@@ -4,3 +4,3 @@\n 4\n-5\n+five\n 6\n"));
    out = "";
    lib_tui::AppendLineDiff("1\n2\n3\n4\n5\n6\n7\n8\n9\n", "one\n2\n3\n4\n5\n6\n7\n8\nnine\n", 1, out);
    vrfyeq_(out, tempstr("@@ -1,2 +1,2 @@\n-1\n+one\n 2\n@@ -8,2 +8,2 @@\n 8\n-9\n+nine\n"));
    out = "";
    lib_tui::AppendLineDiff("1\n2\n3\n4\n5\n6\n7\n", "one\n2\n3\n4\n5\n6\nseven\n", 3, out);
    vrfyeq_(out, tempstr("@@ -1,7 +1,7 @@\n-1\n+one\n 2\n 3\n 4\n 5\n 6\n-7\n+seven\n"));
    out = "";
    lib_tui::AppendLineDiff("a\nb\nc\nd\n", "b\nc\na\nd\n", -1, out);
    vrfyeq_(out, tempstr("-a\n b\n c\n+a\n d\n"));
    out = "";
    lib_tui::AppendLineDiff("", "x\n", 3, out);
    vrfyeq_(out, tempstr("@@ -0,0 +1 @@\n+x\n"));
    out = "";
    lib_tui::AppendLineDiff("x\ny\n", "x\ny\n", 3, out);
    vrfyeq_(out, tempstr(""));
}

// Render JSON texts and other texts through Markdown.
// 1. Check that a findings array becomes numbered items: the short fields on
//    one gray line, the empty field dropped, each long field under its bold key.
// 2. Check that a text that is no JSON renders as markdown.
// 3. Check that a broken JSON text renders as markdown and outlines nothing.
void atf_unit::unittest_lib_tui_JsonOutline() {
    tempstr out;
    lib_tui::Markdown("{\"findings\":[{\"file\":\"a.cpp\",\"line\":449,\"side\":\"new\",\"where\":\"\","
                      "\"failure\":\"The log keeps no text of the **request** now.\"},"
                      "{\"file\":\"b.cpp\",\"tags\":[\"x\",\"y\"],\"evidence\":\"one\\ntwo\"}]}", 40, "* ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("* ^[[1mfindings^[[0m\n"
                                  "    1. ^[[90mfile: a.cpp  line: 449  side: new^[[0m\n"
                                  "       ^[[1mfailure^[[0m\n"
                                  "         The log keeps no text of the^[[0m\n"
                                  "         ^[[1mrequest^[[22m now.^[[0m\n"
                                  "\n"
                                  "    2. ^[[90mfile: b.cpp  tags: x, y^[[0m\n"
                                  "       ^[[1mevidence^[[0m\n"
                                  "         one two^[[0m\n"));
    out = "";
    lib_tui::Markdown("plain {text} and [x]", 40, "* ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("* plain {text} and [x]^[[0m\n"));
    out = "";
    vrfyeq_(lib_tui::JsonOutlineMaybe("{\"a\": 1", 40, "* ", "  ", out), false);
    vrfyeq_(lib_tui::JsonOutlineMaybe("[1] [2]", 40, "* ", "  ", out), false);
    vrfyeq_(lib_tui::JsonOutlineMaybe("{\"a\":1}}", 40, "* ", "  ", out), false);
    vrfyeq_(out, tempstr(""));
    lib_tui::Markdown("{\"a\": 1", 40, "* ", "  ", out);
    vrfyeq_(ShowEsc(out), tempstr("* {\"a\": 1^[[0m\n"));
}
