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
// Header: include/lib_tui.h
//

#include "include/gen/lib_tui_gen.h"
#include "include/gen/lib_tui_gen.inl.h"

namespace lib_tui { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_tui/diff.cpp
    //

    // Append to OUT a line diff of texts OLD and NEW_TEXT, a line each: a space
    // then a line both keep, - then a line only OLD holds, + then a line only
    // NEW_TEXT holds; a run of changes lists its - lines before its + lines.  With
    // CONTEXT 0 or more, only the CONTEXT shared lines on each side of a change
    // show, and each hunk opens with a line "@@ -<a>,<n> +<b>,<m> @@" as diff -u
    // writes it; nothing shows when the texts are equal.  A negative CONTEXT shows
    // every line and no hunk line.  The kept lines are the longest common
    // subsequence of the lines between the shared head and tail; past 4M cells
    // of its table, those lines read as all removed, then all added.
    void AppendLineDiff(strptr old, strptr new_text, int context, cstring &out);

    // -------------------------------------------------------------------
    // cpp/lib_tui/lib_tui.cpp
    //

    // Return the attribute of foreground color FG and background BG, each 0 for
    // the terminal's default or 1 + a 256-color index, bold when BOLD, reversed
    // when REVERSE.
    lib_tui::Attr MakeAttr(u32 fg, u32 bg, bool bold, bool reverse);

    // Return the columns code point CP takes: 0 for a combining mark or a
    // zero-width character, 2 for a character of wide_range, else 1; a binary
    // search of the table.
    int CharWidth(u32 cp);

    // Return the columns TEXT takes, escape sequences taking none.
    int Width(strptr text);

    // Return TEXT cut or padded with spaces to exactly WIDTH columns; RIGHT
    // aligns it right.  A cut keeps the escape sequences after it, so colors
    // close.
    tempstr Fit(strptr text, int width, bool right);

    // Append to OUT the words of TEXT, text with SGR escapes, broken at spaces
    // into lines of at most WIDTH columns, and at each newline (\n or \r\n) of
    // TEXT; the first line is led by FIRST and every other by REST, each ending
    // in a reset and a newline.  Two newlines in a row leave an empty line; a
    // newline that ends TEXT adds none.  The spaces between two words on a line
    // stay as TEXT has them, so columns of a table line up; the spaces where a
    // line breaks go.  A line that starts in the middle of a style starts with
    // that style again, so bold or a color carries over every break.  A word
    // wider than the line takes a line of its own and overhangs it.
    void WrapText(strptr text, int width, strptr first, strptr rest, cstring &out);

    // Widen the first N widths of COLW, adding those it lacks, to the columns
    // the first N cells of ROW take, ROW a table row whose cells tabs separate.
    // A table's column widths are the widest of its cells: widen with each row,
    // then with the header (HeadCols), and lay each row out with TableRow.
    void WidenCols(algo::U32Ary &colw, strptr row, int n);

    // Widen each column of COLW that some row fills to its cell of HEADER, a
    // table row whose cells tabs separate; a column no row fills stays 0, so
    // TableRow leaves it out and the free text gets its room.
    void HeadCols(algo::U32Ary &colw, strptr header);

    // Append to OUT table row ROW, its cells separated by tabs: each of its
    // first ary_N(COLW) cells padded to its column's width, aligned right where
    // ALIGN holds 'r' at the column's index, two spaces after it, a column of
    // width 0 left out; then the rest of ROW, the free text, whole: broken at
    // spaces into lines of at most WIDTH columns (WrapText), each line after the
    // first indented two columns past the free text's start, at least 20
    // columns left to the text; WIDTH 0 keeps it on one line.  A row with no
    // free text ends at its last cell.
    void TableRow(strptr row, algo::U32Ary &colw, strptr align, int width, cstring &out);

    // Begin a frame: drop the scene of the last one.
    void BeginFrame();

    // Add a node of type NODETYPE with id ID to the scene, the last child of the
    // node at index PARENT, or the root when PARENT is -1, and return it.
    lib_tui::FNode &AddNode(int parent, strptr id, u8 nodetype);

    // Return the index of NODE in the scene.
    int NodeIndex(lib_tui::FNode &node);

    // Add a box that lays out its children left to right when ROW, else top to
    // bottom.
    lib_tui::FNode &Box(int parent, strptr id, bool row);

    // Add a text node that shows TEXT.  Its paint splits TEXT into the lines
    // of its scroll state, splicing only the lines that changed (SetScrollText),
    // at a cost of the length of TEXT.
    lib_tui::FNode &Text(int parent, strptr id, strptr text);

    // Add the input line: the line lib_rl edits, after lib_rl's prompt, on one
    // row, or wrapped over the node's rows when it wraps (InputRows).
    lib_tui::FNode &Input(int parent, strptr id);

    // Return the node of the scene with id ID, or NULL.
    lib_tui::FNode *FindNode(strptr id);

    // Return the byte offset in TEXT of the first match of PAT at or after byte
    // FROM; -1 when there is none, or PAT is empty.  The match ignores the case
    // of ASCII letters unless PAT holds an upper-case one, as an emacs search
    // does.  The cost is the bytes of TEXT from FROM times those of PAT.
    int FindMatch(strptr text, strptr pat, int from);

    // Add a text node that shows the lines its scroll state holds under ID, as
    // the app spliced them (SpliceLines): a frame hands it no text, so a frame
    // that changes no line costs nothing per line.
    lib_tui::FNode &Lines(int parent, strptr id);

    // Replace lines FROM through FROM+NREM-1 of the text node with id ID, one
    // Lines shows, with the lines of TEXT, a newline ending each, FROM and NREM
    // clamped to the lines it holds, so a FROM past them appends.  The lines
    // outlive frames; the next paint measures the new ones, and a node that
    // follows no end keeps the line at its top.
    void SpliceLines(strptr id, int from, int nrem, strptr text);

    // Return the lines the text node with id ID holds: those spliced into a Lines
    // node, or those of the text a Text node had at its last paint.
    int LineN(strptr id);

    // Return the rows TEXT takes as a text node W columns wide paints it: each
    // line one row, or, when WRAP, the rows it wraps over.
    int TextRows(strptr text, int w, bool wrap);

    // Return the first row of line LINE of text node ID, counted from the top of
    // its lines in the rows its last paint measured (MeasureLines); -1 when the
    // node is gone, its lines changed since that paint, or it has no such line.
    int LineRow(strptr id, int line);

    // Return the row text node ID shows at its top, as its last paint left it,
    // counted as LineRow counts; 0 for a node never painted.
    int TopRow(strptr id);

    // Return the line of text node ID that holds the row its last paint showed
    // at the top, or at the bottom when BOTTOM; -1 for a node never painted or
    // with no line there.  The cost is the log of its lines.
    int EdgeLine(strptr id, bool bottom);

    // True when the first row of line LINE of text node ID lies among the rows
    // the node shows: by the rows of each line its last paint measured
    // (LineRow), and where it is scrolled now.
    bool LineShownQ(strptr id, int line);

    // Scroll text node ID so that line LINE stands PCT percent of the way down
    // the rows its last paint showed: 0 puts its first row at the top row, 50
    // centers it, 100 puts its last row at the bottom row, as far as the text's
    // rows reach.  Return false, scrolling nothing, when the last paint measured
    // no such line (LineRow).
    bool ScrollLineMaybe(strptr id, int line, int pct);

    // Return the rows the input line takes, W columns wide, when it wraps: its
    // prompt, its text, and the cell of the cursor after them; at least one.
    int InputRows(int w);

    // Append to OUT the bytes that bring the terminal from front to back: each
    // run of cells where back differs from front, inside one synchronized update,
    // then the cursor; copy back to front.  After a full flush every cell is
    // written.  A terminal may draw a character that is not ASCII wider or
    // narrower than CharWidth says, so the cell after one starts with an absolute
    // move: no width mismatch shifts a later cell off the place front records.
    void FlushTo(algo::cstring &out);

    // Return the node zoom shows, _db.zoomid; NULL out of zoom, or when the scene
    // holds no such node.
    lib_tui::FNode *ZoomedNode();

    // Begin zoom when ON, on the focused node, or the target of a focused input;
    // else end it, giving the focus back to the node that held it when it began,
    // and hiding the node shown with the zoomed one.
    void SetZoom(bool on);

    // True when the terminal's size differs from the one the last frame drew, so
    // the app draws again and the layout follows the new size.  Empty the winch
    // pipe, so its next resize is a new report.
    bool ResizedQ();

    // Lay the scene out over a screen of ROWS by COLS and paint it into back.
    // Under zoom the zoomed node fills the screen with no border, its head row
    // naming the keys of zoom (_db.zoomhint, else ZoomKeys) in place of its own,
    // since only those keys act; the node _db.zoomwith names, when the app shows one, takes
    // its size at the bottom, with its border or rule; nothing else shows.
    void Render(int rows, int cols);

    // Return the characters of row Y of back, the frame painted; with SGR, each
    // run of cells whose attribute differs from the cell before it (the
    // terminal's default before the first) starts with the escape that sets it
    // (SgrText), and a row ending off the default ends with a reset.
    tempstr BackRow(int y, bool sgr = false);

    // End the frame: render the scene over the terminal and write what changed;
    // headless (BeginHeadless), render it into back alone, which BackRow reads.
    void EndFrame();

    // Scroll the text node with id ID by DELTA rows; scrolling to its end makes it
    // follow new lines again.  A delta of INT_MIN goes to the top, INT_MAX to the
    // end.  A scroll wins over the top line a splice kept (anchor): it starts
    // from that line when the rows above it are measured, else from the top row.
    void Scroll(strptr id, int delta);

    // Take KEY, one the app does not bind; see the file header.  Return false
    // for a key nothing took.
    bool HandleKey(lib_rl::Key key);

    // Scroll the text node the scroll keys move (ScrollId) by DELTA rows, or
    // DELTA pages when PAGE (a row short of its height); INT_MIN goes to the
    // top, INT_MAX to the end.  Return false when no node scrolls.
    bool ScrollFocus(int delta, bool page);

    // Open the text of the zoomed node, else the focused text node, in the
    // editor (EditText); return false when neither holds the focus.
    bool EditFocus();

    // Open the text of text node ID in the editor (EditText), its lines for a
    // Lines node; return false when the scene has no text node ID.
    bool EditNode(strptr id);

    // Return TEXT with its escape sequences taken out.
    tempstr Plain(strptr text);

    // Run shell command CMD with the terminal handed to it: the screen and the
    // modes the library draws in are given back first, and taken again, every
    // cell repainted, when it exits.  Return its exit code.
    int RunInTerminal(strptr cmd);

    // Open TEXT, its escapes taken out, in the editor (EditFile), and return the
    // file as the editor left it; the file goes when it does.
    tempstr EditText(strptr text);

    // Open FILE itself in the editor ($VISUAL, $EDITOR, else vi), which owns the
    // terminal until it exits; return its exit code.
    int EditFile(strptr file);

    // Take the terminal for application APP with input prompt PROMPT: raw mode
    // with signals off, so Ctrl-C arrives as a key; the alternate screen with the
    // cursor hidden and autowrap off; standard input non-blocking in the event
    // loop; prlog into _db.logline; lib_rl editing the input line.  The size
    // is read at once, so the app's first frame lays out to the terminal's.
    void Begin(strptr app, strptr prompt);

    // Take no terminal for application APP with input prompt PROMPT: a screen
    // of ROWS by COLS cells that EndFrame paints into back and writes nowhere,
    // prlog into _db.logline, lib_rl editing the input line.  The app feeds the
    // keys itself (QueueKey); a test drives an app so (lltui -ui -keys).
    void BeginHeadless(strptr app, strptr prompt, int rows, int cols);

    // In a child forked with no exec, let go of the terminal without touching it:
    // give prlog its function back, so the child's lines go to its own stdout
    // and stderr, and hold the terminal no more; the parent keeps drawing on it.
    void Forget();

    // Give the terminal back as Begin found it, prlog its function, and SIGWINCH
    // its default; close the winch pipe.  After BeginHeadless, give prlog back.
    void End();

    // Give the terminal back when the library's state goes away.
    //     (user-implemented function, prototype is in amc-generated header)
    // void iohook_Cleanup(); // dmmeta.ffunc:lib_tui.FDb.iohook.Cleanup

    // Queue KEY for NextKey, and the text of a paste key beside it: ReadInput
    // queues the keys a terminal sent, a headless app the keys it reads.
    void QueueKey(lib_rl::Key key);

    // Queue for NextKey the keys BYTES complete, the bytes one read of the
    // terminal returned, then the piece of an open paste they hold
    // (PasteChunkMaybe).  A person types one key per read, and a terminal
    // writes a paste whole, so bytes that hold a line break and text, outside
    // any key or bracketed paste begun, are a paste the terminal sent unmarked:
    // one paste_bare key with the bytes as its text, so no line of it submits.
    // A lone Enter, or keys alone (an arrow and Enter), stay keys.
    void TakeChunk(strptr bytes);

    // Queue the Esc the decoder holds as the Esc key, when the decoder holds a
    // lone Esc: the caller knows no byte followed it in time.
    void EndEsc();

    // Read every byte waiting on standard input, as one read of the terminal
    // (TakeChunk), and queue the keys they complete, for NextKey; an Esc with
    // no byte after it within 30 ms is the Esc key.  A paste open at the end of
    // the read goes out with what it holds, so its text never waits for a key;
    // one that stays open 1 s with no byte lost its end marker, and the next byte
    // starts a key.  Return false at the end of input.
    bool ReadInput();

    // Take the next key ReadInput queued into KEY; return false when none waits.
    // A paste key's text is PasteText until the next call.
    bool NextKey(lib_rl::Key &key);

    // The text of the paste key NextKey returned last, as the terminal sent it;
    // empty when it returned none.
    strptr PasteText();

    // -------------------------------------------------------------------
    // cpp/lib_tui/markdown.cpp
    //

    // Append to OUT the outline of TEXT, a text that parses whole as a JSON object or
    // array, for a text node WIDTH columns wide, every line led by REST but the first,
    // which FIRST leads (as Markdown leads them).  Return false and append nothing
    // when TEXT is no such JSON, or when every value in it is empty.
    bool JsonOutlineMaybe(strptr text, int width, strptr first, strptr rest, cstring &out);

    // Append to OUT markdown MD rendered for a text node WIDTH columns wide,
    // every line led by REST but the first, which FIRST leads; FIRST and REST
    // take the same columns, such as "● " and two spaces.  A text that parses
    // whole as a JSON object or array renders as its outline (JsonOutlineMaybe).
    void Markdown(strptr md, int width, strptr first, strptr rest, cstring &out);
}
