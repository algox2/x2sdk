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
// Source: cpp/doc/browse.cpp
//
// Reading the page: scrolling, following a link, searching, going back.  The tool
// pages its own output, because a link cannot be selected from outside the program
// that owns the screen.  The page is a grid of cells laid out once, and moving the
// selection or typing into a search repaints at most a screenful, with the highlight
// applied by the painter, so an incremental search stays cheap on thousands of rows.

#include "include/algo.h"
#include "include/doc.h"

#include <sys/ioctl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

// Put the terminal into the state a full-screen reader needs, and remember enough
// to undo it: no echo and no line buffering, so a keystroke arrives as typed; the
// alternate screen, so the shell's scrollback returns on quit; and a hidden cursor.
static void RawBegin(struct termios &saved) {
    struct termios raw;
    bool ok = tcgetattr(STDIN_FILENO, &saved) == 0;
    raw = saved;
    raw.c_lflag &= ~tcflag_t(ECHO | ICANON);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    ok = ok && tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == 0;
    if (ok) {
        prlog_("\033[?1049h\033[?25l\033[2J");
    }
    doc::screenrow_RemoveAll();
    doc::_db.quit = !ok;
}

// Undo RawBegin: leave the alternate screen, show the cursor, and put the
// terminal back the way it was found.
static void RawEnd(struct termios &saved) {
    prlog_("\033[?25h\033[?1049l");
    (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved);
}

// Read the size of the terminal into _db, leaving the previous values when the
// terminal does not answer.  A resize drops the remembered screen, because the
// painter skips lines the screen already carries and a resize reflows or discards
// them.
static void ReadSize() {
    struct winsize winsize;
    winsize.ws_row = 0;
    winsize.ws_col = 0;
    (void)ioctl(STDOUT_FILENO, TIOCGWINSZ, &winsize);
    int rows = winsize.ws_row > 2 ? winsize.ws_row : doc::_db.rows;
    int cols = winsize.ws_col > 0 ? winsize.ws_col : doc::_db.cols;
    bool resized = rows != doc::_db.rows || cols != doc::_db.cols;
    doc::_db.rows = rows;
    doc::_db.cols = cols;
    doc::_db.width = winsize.ws_col > 0 ? i32_Min(100, winsize.ws_col) : doc::_db.width;
    if (resized) {
        doc::screenrow_RemoveAll();
    }
}

// Return the number of page rows that fit above the status line.
static int PageRows() {
    return i32_Max(1, doc::_db.rows - 1);
}

// Scroll so that row WANT is the first one showing, refusing to go past either
// end of the page.
static void ScrollTo(int want) {
    int last = i32_Max(0, i32(doc::row_N()) - PageRows());
    doc::_db.top = i32_Max(0, i32_Min(want, last));
}

// Scroll the least amount that brings row WANT onto the screen.  A row already
// showing leaves the page where it is.
static void ScrollOnto(int want) {
    bool above = want < doc::_db.top;
    bool below = want >= doc::_db.top + PageRows();
    if (above) {
        ScrollTo(want);
    } else if (below) {
        ScrollTo(want - PageRows() + 1);
    }
}

// Return true when link ISEL is one of those now on the screen.
static bool ShowingQ(int isel) {
    doc::FLink *link = isel > 0 && isel <= i32(doc::link_N()) ? doc::link_Find(isel - 1) : NULL;
    return link && link->row >= doc::_db.top && link->row < doc::_db.top + PageRows();
}

// Select a link on the screen, walking from the selection in the direction DELTA
// the page last moved, and select nothing when the screen carries no link.  The
// selection is a link the reader can see or nothing, because Enter opens the
// selection and one off screen would open a page the reader did not choose.  Coming
// down a page the first link on the new screen is the target, and going up it is the
// last.  A selection already showing stays, so a one-line scroll keeps the link the
// reader aimed at.
static void SelectShowing(int delta) {
    int step = delta < 0 ? -1 : 1;
    int want = doc::_db.sel;
    while (!ShowingQ(want) && want + step >= 1 && want + step <= i32(doc::link_N())) {
        want += step;
    }
    doc::_db.sel = ShowingQ(want) ? want : 0;
}

// Select the first link on the screen, or nothing when the screen carries none.
// This is where a fresh page and a jump to a heading start from.
static void SelectVisible() {
    doc::_db.sel = 0;
    SelectShowing(1);
}

// Return the link n or p moves from when nothing is selected: the first one at or
// after the row showing when moving on, the last one before it when moving back.
// Nothing is selected when the screen has no link, and the reader is mid-document,
// so the move continues from the edge of what they see.
static int NearLink(int delta) {
    int ret = 0;
    frep_(i, doc::link_N()) {
        bool below = doc::link_qFind(i).row >= doc::_db.top;
        bool take = delta > 0 ? (ret == 0 && below) : !below;
        ret = take ? i32(i) + 1 : ret;
    }
    return ret;
}

// Move the selection DELTA links along the page and scroll to whatever it lands
// on.  The ends do not wrap, so a held n stops at the last link.
static void SelectLink(int delta) {
    int want = doc::_db.sel > 0 ? doc::_db.sel + delta : NearLink(delta);
    doc::_db.sel = i32_Max(1, i32_Min(want, i32(doc::link_N())));
    if (doc::link_N() > 0) {
        ScrollOnto(doc::link_qFind(doc::_db.sel - 1).row);
    }
}

// Move the selection to a link on the nearest row DELTA-wards that carries one,
// keeping as close to the column it was in as that row allows, and bring the page
// to it.  A record page is a grid of one row per record and one link per attribute,
// so stepping in document order would walk off the row's end.  A direction with no
// link left scrolls the page a line, so the arrows work at the ends of a document
// and on a page with no links.
static void SelectRow(int delta) {
    doc::FLink *at = doc::_db.sel > 0 ? doc::link_Find(doc::_db.sel - 1) : NULL;
    int row = at ? at->row : doc::_db.top;
    int col = at ? at->col : 0;
    int want_row = -1;
    ind_beg(doc::_db_link_curs, link, doc::_db) {
        bool ahead = delta > 0 ? link.row > row : link.row < row;
        bool nearer = want_row < 0 || (delta > 0 ? link.row < want_row : link.row > want_row);
        if (ahead && nearer) {
            want_row = link.row;
        }
    }ind_end;
    int want = 0;
    int best = 0;
    int i = 0;
    ind_beg(doc::_db_link_curs, link, doc::_db) {
        i++;
        int dist = link.col > col ? link.col - col : col - link.col;
        if (link.row == want_row && (want == 0 || dist < best)) {
            want = i;
            best = dist;
        }
    }ind_end;
    doc::_db.sel = want > 0 ? want : doc::_db.sel;
    if (want > 0) {
        ScrollOnto(doc::link_qFind(want - 1).row);
    } else {
        ScrollTo(doc::_db.top + delta);
    }
}

// Put the selected link halfway down the screen, and paint every line again.
// Centering shows where the reader is, with the explaining text in view.
// Repainting forgets the screen, because the painter writes only lines it believes
// changed and a stray message or unseen resize leaves that belief false.  Emacs
// spells both Ctrl-L.
static void Recenter() {
    doc::FLink *link = doc::_db.sel > 0 ? doc::link_Find(doc::_db.sel - 1) : NULL;
    if (link) {
        ScrollTo(link->row - PageRows() / 2);
    }
    doc::screenrow_RemoveAll();
}

// Move to the hit DELTA places along from the one the reader is standing on,
// scroll it onto the screen, and select the link it falls inside when there is one.
// Searching then reaches a link directly, without n passing every link on the way.
static void NextHit(int delta) {
    int atrow = doc::_db.hitrow;
    int atcol = doc::_db.hitcol + delta;
    bool found = false;
    while (!found && atrow >= 0 && atrow < doc::row_N()) {
        doc::Row &row = doc::row_qFind(atrow);
        while (!found && atcol >= 0 && atcol < row.n) {
            found = doc::HitStartQ(atrow, atcol);
            atcol += found ? 0 : delta;
        }
        if (!found) {
            atrow += delta;
            atcol = delta > 0 ? 0 : (atrow >= 0 && atrow < doc::row_N() ? doc::row_qFind(atrow).n - 1 : 0);
        }
    }
    if (found) {
        doc::_db.hitrow = atrow;
        doc::_db.hitcol = atcol;
        doc::Cell &cell = doc::cell_qFind(doc::row_qFind(atrow).begin + atcol);
        doc::_db.sel = cell.link > 0 ? cell.link : doc::_db.sel;
        ScrollOnto(atrow);
    }
}

// Move to the first hit at or after the row the search started from, so that each
// character typed lands on the nearest match.
static void FirstHit() {
    doc::_db.hitcol = -1;
    NextHit(1);
}

// Ask the terminal to scroll the page area by DELTA lines, and rotate the remembered
// screen with it, so that only the exposed lines count as damaged.  A scroll changes
// every line, so comparing alone would repaint the screen, and the terminal moves
// lines far more cheaply.  The page area becomes a scrolling region for the scroll
// and the status line sits outside it.  The memory must match the glass exactly,
// including the blank lines the scroll exposed, because a line it wrongly believes
// current stays wrong.  OUT collects the escape sequences.
static void ScrollScreen(int delta, algo::cstring &out) {
    int n = delta > 0 ? delta : -delta;
    out << "\033[1;" << PageRows() << "r";
    out << "\033[" << n << (delta > 0 ? "S" : "T");
    out << "\033[r";
    frep_(i, PageRows()) {
        int to = delta > 0 ? i32(i) : PageRows() - 1 - i32(i);
        int from = to + delta;
        tempstr text;
        if (from >= 0 && from < PageRows()) {
            text = doc::screenrow_qFind(from).text;
        }
        doc::screenrow_qFind(to).text = text;
    }
}

// Put LINE on screen row IROW, writing nothing when that row already carries it.
// This is the damage tracking, derived from the last write to the row, so no caller
// has to know which rows its action disturbed.  This assumes nothing else writes to
// the terminal, so entering the alternate screen and a resize clear the memory.
static void PutScreenrow(int irow, algo::strptr line, algo::cstring &out) {
    while (i32(doc::screenrow_N()) <= irow) {
        doc::FScreenrow &blank = doc::screenrow_Alloc();
        blank.text = "";
    }
    doc::FScreenrow &screenrow = doc::screenrow_qFind(irow);
    if (screenrow.text != line) {
        screenrow.text = line;
        out << "\033[" << irow + 1 << ";1H\033[K" << line;
    }
}

// Paint the screen: the visible rows of the page, then the status line.  A frame is
// as tall as the screen, because a taller one scrolls the window on every paint.  A
// row wider than the window wraps, as does a status line that reaches the last
// column, so every row and the status line are cut at the edge and automatic
// wrapping is off.  Only rows that changed are written, so a selection move costs
// three lines.  A scroll goes to the terminal first and the screen memory rotates to
// match, which is what makes j cost one line; it applies only when the page and
// window match the remembered screen.  Output goes in one call inside the
// synchronized-update mode, so the terminal holds the erase until the text lands.
static void Draw() {
    algo::tempstr out;
    out << "\033[?2026h\033[?7l";
    int delta = doc::_db.top - doc::_db.screentop;
    int moved = delta > 0 ? delta : -delta;
    bool same = doc::_db.screenpage == algo::strptr(doc::_db.page) && i32(doc::screenrow_N()) == PageRows() + 1;
    if (same && moved > 0 && moved < PageRows()) {
        ScrollScreen(delta, out);
    }
    doc::_db.screentop = doc::_db.top;
    doc::_db.screenpage = doc::_db.page;
    frep_(i, PageRows()) {
        algo::tempstr line;
        int irow = doc::_db.top + i32(i);
        if (irow < doc::row_N()) {
            doc::PaintRow(irow, doc::_db.sel, line, doc::_db.cols);
        }
        PutScreenrow(i32(i), line, out);
    }
    algo::tempstr bar;
    if (doc::_db.searching) {
        bar << "/" << doc::_db.find;
    } else {
        int pct = doc::row_N() > 0 ? i32((doc::_db.top + PageRows()) * 100 / doc::row_N()) : 100;
        bar << doc::PageText(doc::_db.page);
        bar << "  " << i32_Min(100, pct) << "%";
        if (doc::_db.sel > 0) {
            bar << "  link " << doc::_db.sel << " of " << doc::link_N();
        } else if (doc::link_N() > 0) {
            bar << "  " << doc::link_N() << " links";
        }
        bar << "   ? for keys";
    }
    int nbar = i32_Min(ch_N(bar), i32_Max(0, doc::_db.cols - 2));
    algo::tempstr status;
    status << "\033[7m " << ch_GetRegion(bar, 0, nbar) << " \033[0m";
    PutScreenrow(PageRows(), status, out);
    out << "\033[?7h\033[?2026l";
    prlog_(out);
}

// Record where the reader is standing, so Back can bring them to it.  The stack
// holds a document and the row it was scrolled to, because a jump to a heading
// moves the reader as a citation does, and Backspace would otherwise leave the
// document.
static void Push() {
    doc::FHist &hist = doc::hist_Alloc();
    hist.page = doc::_db.page;
    hist.top = doc::_db.top;
    hist.sel = doc::_db.sel;
}

// Lay the location the reader is on out again, with the query flags as they now
// stand, and leave them looking at the row they were looking at.  A toggle asks
// acr a different question of the same records, and keeping the row makes t and l
// feel like a change of view.
static void Reload() {
    int top = doc::_db.top;
    doc::RenderPage(doc::_db.page);
    ScrollTo(top);
    SelectVisible();
}

static void Enter(algo::strptr path) {
    doc::RenderPage(path);
    doc::_db.top = 0;
    SelectVisible();
}

// Return to the document the reader came from, at the row and link they left.
// Going back from the first document does nothing.
static void Back() {
    doc::FHist *hist = doc::hist_N() > 0 ? &doc::hist_qFind(doc::hist_N() - 1) : NULL;
    if (hist) {
        tempstr page(hist->page);
        int top = hist->top;
        int sel = hist->sel;
        bool same = page == algo::strptr(doc::_db.page);
        doc::hist_RemoveLast();
        if (!same) {
            doc::RenderPage(page);
        }
        doc::_db.top = top;
        doc::_db.sel = sel;
    }
}

// Scroll to the heading NAME anchors, and return whether the page carried one.
static bool JumpAnchor(algo::strptr name) {
    int row = doc::AnchorRow(name);
    if (row >= 0) {
        ScrollTo(row);
        doc::_db.sel = 0;
        SelectVisible();
    }
    return row >= 0;
}

// Select the link whose target is TARGET, and bring the page onto it.  A fold
// heading opens by being followed, and the new page carries the same heading and
// target, so landing back on it lets a second Enter close what the first opened.
// The pane's entry for the section has the same target and comes earlier, so the
// heading to land on is the link on the row its own anchor names.
static void SelectTarget(algo::strptr target) {
    int row = doc::AnchorRow(Pathcomp(target, "#LR"));
    int want = 0;
    int first = 0;
    int i = 0;
    ind_beg(doc::_db_link_curs, link, doc::_db) {
        i++;
        bool same = link.target == target;
        first = first == 0 && same ? i : first;
        want = want == 0 && same && link.row == row ? i : want;
    }ind_end;
    want = want > 0 ? want : first;
    if (want > 0) {
        doc::_db.sel = want;
        ScrollOnto(doc::link_qFind(want - 1).row);
    }
}

// Open whatever the selected link points at.  A target is a path, an anchor naming
// a heading inside it, or both.  A table of contents entry is all anchor and
// scrolls this page; a bare path opens the document at its top; both open the
// document and then scroll it.  An anchor the page lacks falls back to a search for
// its text, because documents also anchor by hand.  One Enter pushes the location
// once, so one Backspace undoes it.  The target is copied out of the link first,
// because opening the document lays out a new page and frees the old links.
static void Follow() {
    doc::FLink *link = doc::_db.sel > 0 ? doc::link_Find(doc::_db.sel - 1) : NULL;
    tempstr target(link ? algo::strptr(link->target) : algo::strptr());
    bool fold = doc::Foldflip(Pathcomp(target, "#LL"));
    tempstr next(fold ? tempstr() : doc::ResolveTarget(doc::_db.page, target));
    tempstr name(Pathcomp(target, "#LR"));
    bool named = link && !fold && name != target && ch_N(name) > 0;
    bool open = ch_N(next) > 0 && (doc::QueryQ(next) || algo::FileQ(next));
    bool here = named && ch_N(next) == 0;
    if (fold) {
        Reload();
        SelectTarget(target);
    }
    if (open || here) {
        Push();
    }
    if (open) {
        Enter(next);
    }
    if (named && (open || here)) {
        bool jumped = JumpAnchor(name);
        if (!jumped) {
            doc::_db.find = name;
            doc::_db.hitrow = 0;
            doc::_db.hitcol = -1;
            NextHit(1);
            doc::_db.find = "";
        }
    }
}

// Return true when a byte is already waiting to be read, allowing MSEC for it to
// arrive.  A terminal sends a real escape sequence in one go, so a wait that finds
// nothing means the reader pressed Esc, and the read would otherwise block until
// two more keys.
static bool PendingQ(int msec) {
    struct pollfd pfd;
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;
    pfd.revents = 0;
    return poll(&pfd, 1, msec) > 0;
}

// Read the tail of a control sequence, the escape and the bracket that opened it
// already gone, and return the key it names or a bare Esc when it names none.
static int ReadCsi() {
    char code = 0;
    int got = read(STDIN_FILENO, &code, 1);
    int ret = 27;
    if (got == 1 && code == 'A') {
        ret = doc_Key_up;
    } else if (got == 1 && code == 'B') {
        ret = doc_Key_down;
    } else if (got == 1 && code == 'C') {
        ret = doc_Key_right;
    } else if (got == 1 && code == 'D') {
        ret = doc_Key_left;
    } else if (got == 1 && (code == '5' || code == '6')) {
        char tilde = 0;
        int eaten = read(STDIN_FILENO, &tilde, 1);
        ret = eaten == 1 ? (code == '5' ? doc_Key_pgup : doc_Key_pgdn) : doc_Key_esc;
    } else if (got == 1 && code == 'H') {
        ret = doc_Key_home;
    } else if (got == 1 && code == 'F') {
        ret = doc_Key_end;
    }
    return ret;
}

// Read one keystroke, decoding what a terminal sends for the arrow and page keys
// and for a meta key into the single values the rest of this file uses.  An escape
// that begins no recognized sequence returns as itself, so a bare Esc goes back a
// document and cancels a search.  A terminal sends an arrow key as an escape and two
// more bytes, so an escape waits 50 ms for a next byte (PendingQ), and a test driver
// writes each sequence in one call.  Bytes after an escape
// are read one at a time, because M-v is escape, v and a two-byte read would eat the
// letter.  Arrow and page keys return values above 255, so no typed character can
// collide with one.
static int ReadKey() {
    char ch = 0;
    int n = read(STDIN_FILENO, &ch, 1);
    int ret = n == 1 ? u8(ch) : 'q';
    if (ret == doc_Key_esc && PendingQ(50)) {
        char lead = 0;
        int got = read(STDIN_FILENO, &lead, 1);
        ret = got == 1 && lead == 'v' ? doc_Key_pgup : ret;
        if (got == 1 && lead == '[') {
            ret = ReadCsi();
        }
    }
    return ret;
}

// Take one keystroke while the search prompt is open.  The search is incremental:
// each character re-runs the match and the page jumps to the first row carrying it.
// Enter leaves the prompt and keeps the highlight, so the next `.` continues; Esc
// leaves and drops it.
static void SearchKey(int key) {
    if (key == doc_Key_right) {
        NextHit(1);
    } else if (key == doc_Key_left) {
        NextHit(-1);
    } else if (key == doc_Key_up) {
        ScrollTo(doc::_db.top - 1);
    } else if (key == doc_Key_down) {
        ScrollTo(doc::_db.top + 1);
    } else if (key == doc_Key_esc) {
        doc::_db.find = "";
        doc::_db.searching = false;
    } else if (key == doc_Key_cr || key == doc_Key_lf) {
        doc::_db.searching = false;
    } else if ((key == doc_Key_del || key == doc_Key_bs) && ch_N(doc::_db.find) > 0) {
        doc::_db.find.ch_n--;
        FirstHit();
    } else if (key >= ' ' && key < 127) {
        doc::_db.find << char(key);
        FirstHit();
    }
}

// Return the page of keys, as markdown.  The tool writes it for itself and both
// devices parse it, so the key list exists once.  It sits beside PageKey, so a key
// added to the reader and not here shows up as half a diff.
tempstr doc::HelpText() {
    tempstr ret;
    ret << "# doc -- the keys" << eol << eol;
    ret << "## Moving" << eol << eol;
    ret << "| key | effect |" << eol << "|---|---|" << eol;
    ret << "| `j` `k` `Ctrl-N` `Ctrl-P` | scroll a line |" << eol;
    ret << "| `Space` `b` `PgDn` `PgUp` | scroll a screen |" << eol;
    ret << "| `Ctrl-F` `Ctrl-B` `Ctrl-V` `Meta-V` | scroll a screen |" << eol;
    ret << "| `g` `^` `Home` | first row |" << eol;
    ret << "| `G` `End` | last row |" << eol;
    ret << "| `Ctrl-L` | put the selection halfway down the screen, and repaint it |" << eol << eol;
    ret << "## Following a link" << eol << eol;
    ret << "| key | effect |" << eol << "|---|---|" << eol;
    ret << "| `n` `p` `Right` `Left` | select the next or previous link |" << eol;
    ret << "| `Up` `Down` | select the link on the row above or below |" << eol;
    ret << "| `Enter` | follow the selected link |" << eol;
    ret << "| `Backspace` `Esc` `u` | back to where you came from |" << eol << eol;
    ret << "## Searching" << eol << eol;
    ret << "| key | effect |" << eol << "|---|---|" << eol;
    ret << "| `/` | search, with the page following what you type |" << eol;
    ret << "| `Right` `Left` | step between the hits, selecting a link a hit falls in |" << eol;
    ret << "| `Enter` | accept the search and keep its highlight |" << eol;
    ret << "| `Esc` | drop the search; with none showing, go back a document |" << eol;
    ret << "| `.` `,` | step the hits again once the search is accepted |" << eol << eol;
    ret << "## On a page of records" << eol << eol;
    ret << "Each of these is an option of the command line the page carries, and pressing"
        << " it puts that option on the line or takes it off." << eol << eol;
    ret << "| key | effect |" << eol << "|---|---|" << eol;
    ret << "| `m` | the schema of the selection rather than its records (`-meta`) |" << eol;
    ret << "| `v` | the access paths of the ctypes the page is about (`-vis`) |" << eol;
    ret << "| `c` | what `amc` generated for those ctypes, and their functions (`-code`) |" << eol << eol;
    ret << "A section that opens and closes is a link on its own heading, and following"
        << " that heading puts the same option on the line.  The rows of a table are"
        << " reached that way and no other, since `-data` has no key." << eol << eol;
    ret << "## And" << eol << eol;
    ret << "| key | effect |" << eol << "|---|---|" << eol;
    ret << "| `e` | open what is on the page in an editor |" << eol;
    ret << "| `?` | this page |" << eol;
    ret << "| `q` | quit |" << eol;
    return ret;
}

// Lay the page of keys onto the page.
void doc::RenderHelp() {
    doc::ParseText(doc::HelpText());
    doc::RenderDoc();
}

// Take one keystroke while the page is being read.  A screen moves under five
// spellings: space and b as in less, Ctrl-F and Ctrl-B, Ctrl-V and Meta-V as in
// emacs, and the Page keys.  The file's ends are g and G, Home and End, and ^.  A
// line is j and k, or Ctrl-N and Ctrl-P.  Ctrl-L centers the selection and repaints.
// The arrows move the selection and the page follows: left and right step links in
// written order, up and down step rows to the nearest column.  The keys are
// documented on the page that ? opens, so the status line names only that key.  Esc
// unwinds one thing at a time: the first clears an accepted search's highlight, and
// only then does it go back a document.  Afterward the selection is brought onto the
// screen in the direction the page moved, here and not per branch, so Enter never
// opens a link the reader cannot see.  A page showing one function is no query, so
// x, t, l, m, v and c are ignored.  Those keys reload in place without pushing the
// history, so Backspace brings back the page with its section still open.
static void PageKey(int key) {
    int top = doc::_db.top;
    bool query = doc::QueryQ(doc::_db.page) && !doc::FuncsrcQ(doc::_db.page);
    bool toggle = query && (key == 'm' || key == 'v' || key == 'c');
    bool help = key == '?' && !doc::HelpQ(doc::_db.page);
    if (help) {
        Push();
        Enter("help");
    } else if (toggle) {
        doc::_db.meta = key == 'm' ? !doc::_db.meta : doc::_db.meta;
        doc::_db.vis = key == 'v' ? !doc::_db.vis : doc::_db.vis;
        doc::_db.code = key == 'c' ? !doc::_db.code : doc::_db.code;
        Reload();
    } else if (key == 'q') {
        doc::_db.quit = true;
    } else if (key == 'j' || key == doc_Key_ctrln) {
        ScrollTo(doc::_db.top + 1);
    } else if (key == 'k' || key == doc_Key_ctrlp) {
        ScrollTo(doc::_db.top - 1);
    } else if (key == doc_Key_down) {
        SelectRow(1);
    } else if (key == doc_Key_up) {
        SelectRow(-1);
    } else if (key == ' ' || key == doc_Key_ctrlf || key == doc_Key_ctrlv || key == doc_Key_pgdn) {
        ScrollTo(doc::_db.top + PageRows());
    } else if (key == 'b' || key == doc_Key_ctrlb || key == doc_Key_pgup) {
        ScrollTo(doc::_db.top - PageRows());
    } else if (key == doc_Key_ctrll) {
        Recenter();
    } else if (key == 'g' || key == '^' || key == doc_Key_home) {
        ScrollTo(0);
    } else if (key == 'G' || key == doc_Key_end) {
        ScrollTo(i32(doc::row_N()));
    } else if (key == 'n' || key == doc_Key_right) {
        SelectLink(1);
    } else if (key == 'p' || key == doc_Key_left) {
        SelectLink(-1);
    } else if (key == doc_Key_cr || key == doc_Key_lf) {
        Follow();
    } else if (key == doc_Key_esc && ch_N(doc::_db.find) > 0) {
        doc::_db.find = "";
        doc::_db.hitcol = -1;
    } else if (key == doc_Key_del || key == doc_Key_bs || key == doc_Key_esc || key == 'u') {
        Back();
    } else if (key == '/') {
        doc::_db.searching = true;
        doc::_db.find = "";
        doc::_db.hitrow = doc::_db.top;
        doc::_db.hitcol = -1;
    } else if (key == '.') {
        NextHit(1);
    } else if (key == ',') {
        NextHit(-1);
    }
    SelectShowing(doc::_db.top - top);
}

// Open what is on the page for editing, and return once the editor has left.  A
// document goes to the editor by name.  A query goes to acr with -e added, which
// writes the selected records to a file, runs the editor, and puts back the result,
// so the ssimfile is edited in the form the page shows.  The editor is VISUAL, then
// EDITOR, then vi.  A failing editor leaves the page as it was.
static void EditPage() {
    tempstr cmd;
    if (doc::QueryQ(doc::_db.page)) {
        cmd << doc::AcrCmdline(doc::LocQuery(doc::_db.page), true);
    } else {
        tempstr editor(getenv(algo_lib::dev_envvar_VISUAL) ? strptr(getenv(algo_lib::dev_envvar_VISUAL))
                       : getenv(algo_lib::dev_envvar_EDITOR) ? strptr(getenv(algo_lib::dev_envvar_EDITOR)) : strptr("vi"));
        cmd << editor << " " << strptr_ToBash(doc::_db.page);
    }
    SysCmd(cmd, FailokQ(true));
}

// Read the page on screen until the reader quits.  The terminal is restored on every
// path out, including a failed setup, because a terminal left raw with no cursor
// needs a manual reset.  The key e leaves raw mode, runs the editor, which expects
// to own the screen, and lays the page out again.
void doc::Browse() {
    struct termios saved;
    ReadSize();
    doc::RenderPage(doc::_db.page);
    SelectVisible();
    RawBegin(saved);
    while (!doc::_db.quit) {
        ReadSize();
        Draw();
        int key = ReadKey();
        bool edit = key == 'e' && !doc::_db.searching;
        if (edit) {
            RawEnd(saved);
            EditPage();
            RawBegin(saved);
            Reload();
        } else if (doc::_db.searching) {
            SearchKey(key);
        } else {
            PageKey(key);
        }
    }
    RawEnd(saved);
}
