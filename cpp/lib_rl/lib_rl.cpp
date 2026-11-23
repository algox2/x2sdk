// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Target: lib_rl (lib) -- Line editor for interactive tools: history, search and completion
// Exceptions: yes
// Source: cpp/lib_rl/lib_rl.cpp
//
// The editor is a state machine over the line in _db.edit.  In state idle the
// terminal belongs to the app.  In state edit the terminal is in raw mode, the
// prompt and line are drawn, and each key edits the line.  In state search each
// key extends a reverse search of history.  A decoder turns the bytes of a key
// into one lib_rl.Key, and _db.keystate says how far into a multi-byte key it is.
// GetLine reads every waiting byte, then redraws once.  SetState makes every
// transition, so raw mode and the prlog route are set and undone in one place.

#include "include/algo.h"
#include "include/lib_rl.h"
#include <sys/ioctl.h>
#include <termios.h>

////////////////////////////////////////////////////////////////////////////////
//
//                                HISTORY
//
////////////////////////////////////////////////////////////////////////////////

// compose history file name
tempstr lib_rl::HistoryFile(strptr app) {
    tempstr ret;
    char *home = getenv(algo_lib::dev_envvar_HOME);
    if (home && home[0]) {
        ret << home;
    } else {
        ret << algo::GetCurDir();
    }
    MaybeDirSep(ret);
    ret << ".";
    if (ch_N(app)) {
        ret << app << "_";
    }
    ret << "history";
    return ret;
}

//------------------------------------------------------------------------------

// Load history from the history file, keeping its last max_history lines.  A file
// that holds more is rewritten with the kept lines.
void lib_rl::InitHistory() {
    hist_RemoveAll();
    if (_db.isatty) {
        _db.history_file = HistoryFile(_db.cmdline.app);
        tempstr text(algo::FileToString(_db.history_file, algo::FileFlags()));
        int nline = 0;
        ind_beg(algo::Line_curs, line, text) {
            nline += ch_N(line) > 0;
        }ind_end;
        int skip = i32_Max(nline - _db.cmdline.max_history, 0);
        ind_beg(algo::Line_curs, line, text) {
            if (ch_N(line) > 0 && skip > 0) {
                skip--;
            } else if (ch_N(line) > 0) {
                hist_Alloc() = line;
            }
        }ind_end;
        if (nline > hist_N()) {
            tempstr kept;
            ind_beg(_db_hist_curs, hist, _db) {
                kept << hist << eol;
            }ind_end;
            (void)algo::SafeStringToFile(kept, _db.history_file);
        }
    }
    _db.hist_pos = hist_N();
}

//------------------------------------------------------------------------------

// get last history line, empty if none
strptr lib_rl::LastHistory() {
    strptr ret;
    if (hist_N() > 0) {
        ret = hist_qFind(hist_N() - 1);
    }
    return ret;
}

//------------------------------------------------------------------------------

// Add LINE to history and append it to the history file, unless it is empty or
// repeats the last line.
void lib_rl::AddHistory(strptr line) {
    if (ch_N(line) && line != LastHistory() && _db.isatty) {
        hist_Alloc() = line;
        tempstr text;
        text << line << eol;
        (void)algo::StringToFile(text, _db.history_file, algo_FileFlags_append);
    }
    _db.hist_pos = hist_N();
}

////////////////////////////////////////////////////////////////////////////////
//
//                                TERMINAL
//
////////////////////////////////////////////////////////////////////////////////

// Write TEXT to the terminal.  Off a terminal nothing is drawn, so a test can
// drive the editor through ApplyByte.
static void Out(strptr text) {
    if (lib_rl::_db.isatty) {
        algo::WriteFile(algo::Fildes(1), (u8*)text.elems, text.n_elems);
    }
}

//------------------------------------------------------------------------------

// Return the width of the terminal in columns, 80 when it does not say.
static int GetCols() {
    struct winsize winsize;
    winsize.ws_col = 0;
    (void)ioctl(1, TIOCGWINSZ, &winsize);
    return winsize.ws_col > 0 ? winsize.ws_col : 80;
}

//------------------------------------------------------------------------------

// Return the number of columns TEXT takes on the terminal: one per character,
// zero for a color or other CSI escape sequence, which a prompt may carry.
static int GetWidth(strptr text) {
    int ret = 0;
    int i = 0;
    while (i < ch_N(text)) {
        u8 c = text.elems[i];
        if (c == 27 && i + 1 < ch_N(text) && text.elems[i + 1] == '[') {
            i += 2;
            while (i < ch_N(text) && !(u8(text.elems[i]) >= 0x40 && u8(text.elems[i]) <= 0x7e)) {
                i++;
            }
            i++;
        } else {
            ret += (c & 0xc0) != 0x80 && c >= 0x20;
            i++;
        }
    }
    return ret;
}

//------------------------------------------------------------------------------

// Put the terminal in raw mode: a key arrives as it is typed, and the editor
// echoes it.  Signals stay on, so ^C still reaches the app as SIGINT.  The prior
// terminal state is kept on _db for RawEnd.
static void RawBegin() {
    struct termios tio;
    if (tcgetattr(0, &tio) == 0) {
        lib_rl::_db.tio_lflag = tio.c_lflag;
        lib_rl::_db.tio_vmin = tio.c_cc[VMIN];
        lib_rl::_db.tio_vtime = tio.c_cc[VTIME];
        tio.c_lflag &= ~tcflag_t(ICANON | ECHO);
        tio.c_cc[VMIN] = 1;
        tio.c_cc[VTIME] = 0;
        (void)tcsetattr(0, TCSADRAIN, &tio);
    }
}

//------------------------------------------------------------------------------

// Give the terminal back the modes RawBegin found.
static void RawEnd() {
    struct termios tio;
    if (tcgetattr(0, &tio) == 0) {
        tio.c_lflag = tcflag_t(lib_rl::_db.tio_lflag);
        tio.c_cc[VMIN] = lib_rl::_db.tio_vmin;
        tio.c_cc[VTIME] = lib_rl::_db.tio_vtime;
        (void)tcsetattr(0, TCSADRAIN, &tio);
    }
}

////////////////////////////////////////////////////////////////////////////////
//
//                                DISPLAY
//
////////////////////////////////////////////////////////////////////////////////

// Append to OUT what erases the drawn prompt and line: the cursor climbs to the
// first row they took, and everything below it is cleared.
static void Erase(cstring &out) {
    if (lib_rl::_db.cursor_row > 0) {
        out << "\033[" << lib_rl::_db.cursor_row << "A";
    }
    out << "\r\033[J";
    lib_rl::_db.cursor_row = 0;
}

//------------------------------------------------------------------------------

// Return TEXT, a line or a search string the user edits, as the terminal shows it: each
// control byte in caret notation (^A, ^[, ^?), so a byte that a pasted line or a completed
// entry name carries never moves the cursor or hides the words after it.
tempstr lib_rl::ShownText(strptr text) {
    tempstr ret;
    for (int i = 0; i < ch_N(text); i++) {
        u8 c = text.elems[i];
        if (c < 0x20 || c == 0x7f) {
            ret << '^' << char(c ^ 0x40);
        } else {
            ret << char(c);
        }
    }
    return ret;
}

// Append to OUT the prompt and the line, with the cursor left at byte POS of the
// line.  The line goes out as ShownText shows it.  In search the prompt shows the search string, and says when no history
// line matches.
// A line longer than the terminal wraps, so the cursor may stand rows below the
// prompt.  _db.cursor_row records where the cursor ends, so Erase can find the
// first row again.  A line that ends exactly at the right margin leaves the
// terminal waiting to wrap, so the cursor is moved to the next row by hand.
static void Draw(cstring &out, int pos) {
    tempstr prompt;
    if (lib_rl::_db.state.value == lib_rl_State_search) {
        bool fail = lib_rl::_db.search_pos < 0 || algo::FindStr(lib_rl::_db.edit, lib_rl::_db.search_str) < 0;
        prompt << (fail ? "(failed reverse-i-search)`" : "(reverse-i-search)`")
               << lib_rl::ShownText(lib_rl::_db.search_str) << "': ";
    } else {
        prompt << lib_rl::_db.cmdline.prompt;
    }
    int cols = GetCols();
    int width = GetWidth(prompt);
    tempstr shown(lib_rl::ShownText(lib_rl::_db.edit));
    int endcol = width + GetWidth(shown);
    int curcol = width + GetWidth(lib_rl::ShownText(ch_FirstN(lib_rl::_db.edit, pos)));
    out << prompt << shown;
    if (endcol > 0 && endcol % cols == 0) {
        out << "\r\n";
    }
    int uprow = endcol / cols - curcol / cols;
    if (uprow > 0) {
        out << "\033[" << uprow << "A";
    }
    out << "\r";
    if (curcol % cols > 0) {
        out << "\033[" << curcol % cols << "C";
    }
    lib_rl::_db.cursor_row = curcol / cols;
}

//------------------------------------------------------------------------------

// Redraw the prompt and the line where they stand, cursor at the point.
static void Redisplay() {
    tempstr out;
    Erase(out);
    Draw(out, lib_rl::_db.point);
    Out(out);
}

//------------------------------------------------------------------------------

// Leave the drawn line on the screen, with the cursor after its end, and start a
// new row below it.  MARK is written at the end of the line first, as ^C marks an
// abandoned one.
static void Finish(strptr mark) {
    tempstr out;
    Erase(out);
    Draw(out, ch_N(lib_rl::_db.edit));
    out << mark << "\r\n";
    lib_rl::_db.cursor_row = 0;
    Out(out);
}

////////////////////////////////////////////////////////////////////////////////
//
//                                SAFE PRLOG
//
////////////////////////////////////////////////////////////////////////////////

// prlog handler: erase the prompt and line, print STR through the app's handler,
// and draw them again below it, so a log line never lands in the middle of what
// the user is typing.  LOGCAT and TIME pass through.
void lib_rl::Prlog(algo_lib::FLogcat *logcat, algo::SchedTime time, strptr str) {
    tempstr out;
    Erase(out);
    Out(out);
    _db.Prlog(logcat, time, str);
    ch_RemoveAll(out);
    Draw(out, _db.point);
    Out(out);
}

//------------------------------------------------------------------------------

// setup own prlog function
void lib_rl::RedirectPrlog() {
    if (algo_lib::_db.Prlog != lib_rl::Prlog) {
        lib_rl::_db.Prlog = algo_lib::_db.Prlog;
        algo_lib::_db.Prlog = lib_rl::Prlog;
    }
}

//------------------------------------------------------------------------------

// restore prlog function
void lib_rl::RestorePrlog() {
    if (algo_lib::_db.Prlog == lib_rl::Prlog) {
        algo_lib::_db.Prlog = lib_rl::_db.Prlog;
    }
}

////////////////////////////////////////////////////////////////////////////////
//
//                                EDITING
//
////////////////////////////////////////////////////////////////////////////////

// Return the byte offset of the character before byte POS of the line.
static int PrevPos(int pos) {
    int ret = i32_Max(pos - 1, 0);
    while (ret > 0 && (u8(lib_rl::_db.edit.ch_elems[ret]) & 0xc0) == 0x80) {
        ret--;
    }
    return ret;
}

//------------------------------------------------------------------------------

// Return the byte offset of the character after byte POS of the line.
static int NextPos(int pos) {
    int ret = i32_Min(pos + 1, ch_N(lib_rl::_db.edit));
    while (ret < ch_N(lib_rl::_db.edit) && (u8(lib_rl::_db.edit.ch_elems[ret]) & 0xc0) == 0x80) {
        ret++;
    }
    return ret;
}

//------------------------------------------------------------------------------

// Return the offset where the word before byte POS begins: blanks are skipped
// back, then the word.
static int WordBack(int pos) {
    int ret = pos;
    while (ret > 0 && lib_rl::_db.edit.ch_elems[ret - 1] == ' ') {
        ret--;
    }
    while (ret > 0 && lib_rl::_db.edit.ch_elems[ret - 1] != ' ') {
        ret--;
    }
    return ret;
}

//------------------------------------------------------------------------------

// Return the offset where the word after byte POS ends: blanks are skipped,
// then the word.
static int WordFwd(int pos) {
    int ret = pos;
    while (ret < ch_N(lib_rl::_db.edit) && lib_rl::_db.edit.ch_elems[ret] == ' ') {
        ret++;
    }
    while (ret < ch_N(lib_rl::_db.edit) && lib_rl::_db.edit.ch_elems[ret] != ' ') {
        ret++;
    }
    return ret;
}

//------------------------------------------------------------------------------

// Replace bytes BEG to END of the line with TEXT, and put the cursor after it.
// With KILL, the replaced bytes go to the kill buffer.  Every key that edits the
// line's text calls it (insertion, deletion, kill, yank, history recall, search,
// completion), so the kill buffer has one writer.  Accept and KillBuffer empty the line.
static void Replace(int beg, int end, strptr text, bool kill) {
    tempstr edit;
    edit << ch_FirstN(lib_rl::_db.edit, beg) << text << ch_RestFrom(lib_rl::_db.edit, end);
    if (kill) {
        lib_rl::_db.killbuf = ch_GetRegion(lib_rl::_db.edit, beg, end - beg);
    }
    lib_rl::_db.edit = edit;
    lib_rl::_db.point = beg + ch_N(text);
}

//------------------------------------------------------------------------------

// Show history line POS, or the new line when POS is hist_N().  Stepping away
// from the new line keeps it, so stepping back finds it as it was.
static void HistMove(int pos) {
    if (pos >= 0 && pos <= lib_rl::hist_N() && pos != lib_rl::_db.hist_pos) {
        if (lib_rl::_db.hist_pos == lib_rl::hist_N()) {
            lib_rl::_db.hist_edit = lib_rl::_db.edit;
        }
        lib_rl::_db.hist_pos = pos;
        strptr text = pos == lib_rl::hist_N() ? strptr(lib_rl::_db.hist_edit) : strptr(lib_rl::hist_qFind(pos));
        Replace(0, ch_N(lib_rl::_db.edit), text, false);
    }
}

//------------------------------------------------------------------------------

// Read LINE up to END as the command tokenizer reads it (algo::cstring_ReadCmdarg), and return where
// the last word begins: past the last blank no quote holds, or at a byte right after a closing
// quote, where the tokenizer starts a new word, unless it is the `:` after a quoted name; a cursor
// right after the closing quote is still in the quoted word.  A quote opens at the start of a word, and at the start of its value, right
// after the first `:` of a word whose name is bare (`-dir:"a b"`).  A backslash inside a quote
// escapes the next byte.  QUOTE receives the quote still open at END, or 0.
static int WordScan(strptr line, int end, char &quote) {
    int beg = 0;
    int closed = -1;
    int valbeg = -1;
    bool esc = false;
    quote = 0;
    for (int i = 0; i < end && i < ch_N(line); i++) {
        char c = line.elems[i];
        if (i == closed && c != ' ' && !(c == ':' && valbeg <= beg)) {
            beg = i;
        }
        if (esc) {
            esc = false;
        } else if (quote && c == '\\') {
            esc = true;
        } else if (quote && c == quote) {
            quote = 0;
            closed = i + 1;
        } else if (!quote && c == ' ') {
            beg = i + 1;
        } else if (!quote && (i == beg || i == valbeg) && (c == '\'' || c == '"')) {
            quote = c;
        } else if (!quote && c == ':' && valbeg <= beg) {
            valbeg = i + 1;
        }
    }
    return beg;
}

// Return where the word that ends at END of LINE begins (WordScan).
static int WordBeg(strptr line, int end) {
    char quote = 0;
    return WordScan(line, end, quote);
}

// Return the name WORD spells: a quoted word read as the command tokenizer reads it (algo::cstring_ReadCmdarg),
// one whose closing quote is not typed yet up to its end, and a bare word as it is.
static tempstr WordPlain(strptr word) {
    tempstr ret;
    if (ch_N(word) > 0 && (word.elems[0] == '\'' || word.elems[0] == '"')) {
        algo::StringIter iter(word);
        (void)algo::cstring_ReadCmdarg(ret, iter, true);
    } else {
        ret = word;
    }
    return ret;
}

//------------------------------------------------------------------------------

// Return the candidates as rows of columns that fit in COLS columns, each row ended by CR LF,
// each name as ShownText shows it, so a control byte an entry name carries (ESC[2K) prints in
// caret notation and never moves the cursor or clears a row.
tempstr lib_rl::CandListText(int cols) {
    int width = 0;
    ind_beg(lib_rl::_db_cand_curs, cand, lib_rl::_db) {
        width = i32_Max(width, GetWidth(lib_rl::ShownText(cand)) + 2);
    }ind_end;
    int ncol = i32_Max(cols / i32_Max(width, 1), 1);
    tempstr out;
    int col = 0;
    ind_beg(lib_rl::_db_cand_curs, cand, lib_rl::_db) {
        tempstr shown(lib_rl::ShownText(cand));
        col++;
        out << shown;
        if (col == ncol || ind_curs(cand).index == lib_rl::cand_N() - 1) {
            out << "\r\n";
            col = 0;
        } else {
            char_PrintNTimes(' ', out, width - GetWidth(shown));
        }
    }ind_end;
    return out;
}

// Print the candidates below the line in columns (CandListText), then draw the line again
// under them.
static void ListCandidates() {
    Finish("");
    Out(lib_rl::CandListText(GetCols()));
}

//------------------------------------------------------------------------------

// Return where the word that begins at BEG of LINE ends: at the first blank no quote holds, or
// past the closing quote of a quoted word.
static int WordEnd(strptr line, int beg) {
    int i = beg;
    char quote = 0;
    bool esc = false;
    bool done = false;
    if (i < ch_N(line) && (line.elems[i] == '\'' || line.elems[i] == '"')) {
        quote = line.elems[i];
        i++;
    }
    while (!done && i < ch_N(line)) {
        char c = line.elems[i];
        done = !esc && (quote ? c == quote : c == ' ');
        esc = !esc && quote && c == '\\';
        i += done && !quote ? 0 : 1;
    }
    return i;
}

// Complete the word before the cursor.  The app's h_compl hook gets the word as
// the name it spells, its quotes read (WordPlain), and offers plain names; the
// word goes back quoted where it needs to be (ComplText).  When nothing is added,
// a second TAB in a row lists the candidates.  The word starts where the command tokenizer
// starts it (WordScan).  With the cursor before a word, the completed name goes in as a
// word of its own, closed and a blank apart from the word after it.  With the cursor inside a word, quoted or
// bare, the take replaces the whole word: the name it spells after the cursor stays after the completed text,
// in the same word (inside the same quotes), and the cursor stops after the completed text.
static void Complete() {
    strptr edit = lib_rl::_db.edit;
    int point = lib_rl::_db.point;
    int beg = WordBeg(edit, point);
    // the take replaces the rest of the word the cursor is inside: a quoted word, or a bare word
    // holding no quote after the cursor; before a word or before a quoted word's opening quote,
    // the completed name goes in as a word of its own
    bool inquote = point > beg && (edit.elems[beg] == '\'' || edit.elems[beg] == '"');
    int end = inquote ? i32_Max(WordEnd(edit, beg), point) : point;
    if (!inquote && point > beg) {
        int rest = WordEnd(edit, beg);
        bool bare = true;
        for (int i = point; i < rest; i++) {
            bare = bare && edit.elems[i] != '\'' && edit.elems[i] != '"';
        }
        end = bare ? i32_Max(rest, point) : point;
    }
    lib_rl::Compl compl_;
    compl_.line = edit;
    compl_.word = WordPlain(ch_GetRegion(edit, beg, point - beg));
    compl_.wordbeg = beg;
    tempstr full(WordPlain(ch_GetRegion(edit, beg, end - beg)));
    tempstr after(ch_RestFrom(full, i32_Min(ch_N(compl_.word), ch_N(full))));
    lib_rl::cand_RemoveAll();
    lib_rl::h_compl_Call(compl_);
    tempstr text(lib_rl::ComplText(compl_.word));
    if (ch_N(text) > 0 && ch_N(after) > 0) {
        // the word goes on past the cursor: one closed word, the cursor after the completed name
        tempstr name(lib_rl::CommonPrefix());
        tempstr word(lib_rl::CandWord(tempstr() << name << after));
        int cursor = ch_N(name);
        if (ch_N(word) > 0 && (word.ch_elems[0] == '"' || word.ch_elems[0] == '\'')) {
            tempstr head;
            algo::strptr_PrintCppQuoted(name, head, word.ch_elems[0]);
            cursor = ch_N(head) - 1;
        }
        Replace(beg, end, word, false);
        lib_rl::_db.point = beg + cursor;
    } else if (ch_N(text) > 0 && end < ch_N(edit)) {
        // text follows the word: the name goes in closed, one blank apart from the next word; a
        // finished name puts the cursor past the blank, and a directory or shared prefix inside its
        // closing quote, so the next Tab goes on with the name
        tempstr word(lib_rl::CandWord(lib_rl::CommonPrefix()));
        bool done = text.ch_elems[ch_N(text) - 1] == ' ';
        bool quoted = word.ch_elems[0] == '"' || word.ch_elems[0] == '\'';
        int cursor = done ? ch_N(word) + 1 : ch_N(word) - (quoted ? 1 : 0);
        Replace(beg, end, tempstr() << word << (edit.elems[end] == ' ' ? "" : " "), false);
        lib_rl::_db.point = beg + cursor;
    } else if (ch_N(text) > 0) {
        Replace(beg, end, text, false);
    } else if (lib_rl::cand_N() > 1 && lib_rl::_db.tab_last) {
        ListCandidates();
    }
    lib_rl::cand_RemoveAll();
}

//------------------------------------------------------------------------------

// Return the quote left open at the end of LINE, or 0 (WordScan).
static char OpenQuote(strptr line) {
    char quote = 0;
    (void)WordScan(line, ch_N(line), quote);
    return quote;
}

// Hand the line to the app: it stays on the screen, the cursor moves to a new
// row, and the history gets it.  A quote left open at the end of the line, as
// the completion of a directory leaves it, is closed first, so what an app
// appends to the line stays outside it.  A backslash at the end of the line
// would escape the closing quote, so it goes first: the tokenizer drops a
// backslash with nothing after it, so the word names the same name either way.
static void Accept() {
    char quote = OpenQuote(lib_rl::_db.edit);
    if (quote) {
        lib_rl::_db.edit << quote;
    }
    while (quote && OpenQuote(lib_rl::_db.edit)) {
        // the closing quote went in escaped: drop it and the backslash before it, and close again
        ch_RemoveLast(lib_rl::_db.edit);
        ch_RemoveLast(lib_rl::_db.edit);
        lib_rl::_db.edit << quote;
    }
    Finish("");
    lib_rl::_db.line = lib_rl::_db.edit;
    lib_rl::_db.line_valid = true;
    if (lib_rl::_db.cmdline.add_history) {
        lib_rl::AddHistory(lib_rl::_db.line);
    }
    lib_rl::_db.hist_pos = lib_rl::hist_N();
    ch_RemoveAll(lib_rl::_db.edit);
    lib_rl::_db.point = 0;
}

//------------------------------------------------------------------------------

// Look for the search string in history, from line START back to the oldest, and
// show the first line that holds it, with the cursor at the match.  When none
// does, the line shown stays and the prompt says the search failed.
static void SearchFrom(int start) {
    int found = -1;
    for (int i = i32_Min(start, lib_rl::hist_N() - 1); i >= 0 && found < 0; i--) {
        if (algo::FindStr(lib_rl::hist_qFind(i), lib_rl::_db.search_str) >= 0) {
            found = i;
        }
    }
    if (found >= 0) {
        lib_rl::_db.search_pos = found;
        Replace(0, ch_N(lib_rl::_db.edit), lib_rl::hist_qFind(found), false);
        lib_rl::_db.point = algo::FindStr(lib_rl::_db.edit, lib_rl::_db.search_str);
    }
}

////////////////////////////////////////////////////////////////////////////////
//
//                                STATE MACHINE
//
////////////////////////////////////////////////////////////////////////////////

// Move the editor to state STATE.  Every transition is made here, with what
// entering or leaving a state does to the terminal and the line:
// - entering edit from idle puts the terminal in raw mode, routes prlog through
//   the editor, and draws the prompt;
// - entering idle erases the prompt and gives the terminal back;
// - entering search keeps the line, which ^G restores;
// - leaving search for edit keeps the match, and history moves to it.
static void SetState(lib_rl::State state) {
    lib_rl::State prev = lib_rl::_db.state;
    lib_rl::_db.state = state;
    if (prev.value == lib_rl_State_idle && state.value != lib_rl_State_idle) {
        RawBegin();
        lib_rl::RedirectPrlog();
        lib_rl::_db.cursor_row = 0;
        Redisplay();
    } else if (prev.value != lib_rl_State_idle && state.value == lib_rl_State_idle) {
        tempstr out;
        Erase(out);
        Out(out);
        RawEnd();
        lib_rl::RestorePrlog();
    }
    if (state.value == lib_rl_State_search && prev.value != lib_rl_State_search) {
        // keep the line being typed as history browsing does, so ^N after the search
        // returns to it
        if (lib_rl::_db.hist_pos == lib_rl::hist_N()) {
            lib_rl::_db.hist_edit = lib_rl::_db.edit;
        }
        lib_rl::_db.search_edit = lib_rl::_db.edit;
        ch_RemoveAll(lib_rl::_db.search_str);
        lib_rl::_db.search_pos = -1;
    }
    if (prev.value == lib_rl_State_search && state.value == lib_rl_State_edit && lib_rl::_db.search_pos >= 0) {
        lib_rl::_db.hist_pos = lib_rl::_db.search_pos;
    }
}

//------------------------------------------------------------------------------

// Apply KEY in state edit.
static void OnKeyEdit(lib_rl::Key key) {
    int len = ch_N(lib_rl::_db.edit);
    int pos = lib_rl::_db.point;
    switch (key.value) {
    case lib_rl_Key_ctrl_a: case lib_rl_Key_home:
        lib_rl::_db.point = 0;
        break;
    case lib_rl_Key_ctrl_e: case lib_rl_Key_end:
        lib_rl::_db.point = len;
        break;
    case lib_rl_Key_ctrl_b: case lib_rl_Key_left:
        lib_rl::_db.point = PrevPos(pos);
        break;
    case lib_rl_Key_ctrl_f: case lib_rl_Key_right:
        lib_rl::_db.point = NextPos(pos);
        break;
    case lib_rl_Key_word_left:
        lib_rl::_db.point = WordBack(pos);
        break;
    case lib_rl_Key_word_right:
        lib_rl::_db.point = WordFwd(pos);
        break;
    case lib_rl_Key_ctrl_h: case lib_rl_Key_backspace:
        Replace(PrevPos(pos), pos, "", false);
        break;
    case lib_rl_Key_ctrl_d: case lib_rl_Key_delete:
        Replace(pos, NextPos(pos), "", false);
        break;
    case lib_rl_Key_ctrl_k:
        Replace(pos, len, "", true);
        break;
    case lib_rl_Key_ctrl_u:
        Replace(0, pos, "", true);
        break;
    case lib_rl_Key_ctrl_w:
        Replace(WordBack(pos), pos, "", true);
        break;
    case lib_rl_Key_kill_word:
        Replace(pos, WordFwd(pos), "", true);
        break;
    case lib_rl_Key_ctrl_y:
        Replace(pos, pos, lib_rl::_db.killbuf, false);
        break;
    case lib_rl_Key_ctrl_p: case lib_rl_Key_up:
        HistMove(lib_rl::_db.hist_pos - 1);
        break;
    case lib_rl_Key_ctrl_n: case lib_rl_Key_down:
        HistMove(lib_rl::_db.hist_pos + 1);
        break;
    case lib_rl_Key_ctrl_l:
        Out("\033[H\033[2J");
        lib_rl::_db.cursor_row = 0;
        break;
    case lib_rl_Key_ctrl_r:
        SetState(lib_rl::State(lib_rl_State_search));
        break;
    case lib_rl_Key_tab:
        Complete();
        break;
    case lib_rl_Key_ctrl_j: case lib_rl_Key_ctrl_m:
        Accept();
        break;
    default:
        if (key.value >= 0x20 && key.value < 0x100 && key.value != lib_rl_Key_backspace) {
            char c = char(key.value);
            Replace(pos, pos, strptr(&c, 1), false);
        }
        break;
    }
    lib_rl::_db.tab_last = key.value == lib_rl_Key_tab;
}

//------------------------------------------------------------------------------

// Apply KEY in state search.  A character extends the search string and ^R looks
// further back.  Backspace shortens the string and searches again from the newest
// line.  ^G restores the line search began with.  Enter accepts the match.  Any
// other key ends the search on the match and then acts as in state edit.
static void OnKeySearch(lib_rl::Key key) {
    bool text = key.value >= 0x20 && key.value < 0x100 && key.value != lib_rl_Key_backspace;
    if (text) {
        ch_Alloc(lib_rl::_db.search_str) = char(key.value);
        SearchFrom(lib_rl::_db.search_pos >= 0 ? lib_rl::_db.search_pos : lib_rl::hist_N() - 1);
    } else if (key.value == lib_rl_Key_ctrl_r) {
        SearchFrom(lib_rl::_db.search_pos - 1);
    } else if (key.value == lib_rl_Key_backspace || key.value == lib_rl_Key_ctrl_h) {
        int n = ch_N(lib_rl::_db.search_str);
        while (n > 0 && (u8(lib_rl::_db.search_str.ch_elems[n - 1]) & 0xc0) == 0x80) {
            n--;
        }
        lib_rl::_db.search_str.ch_n = i32_Max(n - 1, 0);
        lib_rl::_db.search_pos = -1;
        SearchFrom(lib_rl::hist_N() - 1);
    } else if (key.value == lib_rl_Key_ctrl_g) {
        Replace(0, ch_N(lib_rl::_db.edit), lib_rl::_db.search_edit, false);
        lib_rl::_db.search_pos = -1;
        SetState(lib_rl::State(lib_rl_State_edit));
    } else {
        SetState(lib_rl::State(lib_rl_State_edit));
        OnKeyEdit(key);
    }
}

//------------------------------------------------------------------------------

// Apply KEY in the current state.
static void OnKey(lib_rl::Key key) {
    if (lib_rl::_db.state.value == lib_rl_State_search) {
        OnKeySearch(key);
    } else if (lib_rl::_db.state.value == lib_rl_State_edit) {
        OnKeyEdit(key);
    }
}

//------------------------------------------------------------------------------

// Return the key that ends escape sequence ESC [ ARG FINAL or ESC O FINAL: the
// arrows, Home, End and Delete, and Ctrl with an arrow for a word.
static lib_rl::Key DecodeSeq(strptr arg, char final) {
    lib_rl::Key ret(lib_rl_Key_none);
    bool ctrl = arg == "1;5";
    switch (final) {
    case 'A':
        ret.value = lib_rl_Key_up;
        break;
    case 'B':
        ret.value = lib_rl_Key_down;
        break;
    case 'C':
        ret.value = ctrl ? lib_rl_Key_word_right : lib_rl_Key_right;
        break;
    case 'D':
        ret.value = ctrl ? lib_rl_Key_word_left : lib_rl_Key_left;
        break;
    case 'H':
        ret.value = lib_rl_Key_home;
        break;
    case 'F':
        ret.value = lib_rl_Key_end;
        break;
    case '~':
        if (arg == "1" || arg == "7") {
            ret.value = lib_rl_Key_home;
        } else if (arg == "4" || arg == "8") {
            ret.value = lib_rl_Key_end;
        } else if (arg == "3") {
            ret.value = lib_rl_Key_delete;
        }
        break;
    default:
        break;
    }
    return ret;
}

//------------------------------------------------------------------------------

// Feed byte C, read from the terminal, to the key decoder, and apply the key it
// completes in the current state.  An unfinished key is kept in _db.keystate and
// _db.keyarg.  A key that ends the line sets LineValidQ.
void lib_rl::ApplyByte(u8 c) {
    lib_rl::Key key(lib_rl_Key_none);
    bool done = false;
    switch (lib_rl::_db.keystate.value) {
    case lib_rl_Keystate_plain:
        if (c == lib_rl_Key_esc) {
            lib_rl::_db.keystate.value = lib_rl_Keystate_esc;
        } else {
            key.value = c;
            done = true;
        }
        break;
    case lib_rl_Keystate_esc:
        lib_rl::_db.keystate.value = lib_rl_Keystate_plain;
        if (c == '[') {
            lib_rl::_db.keystate.value = lib_rl_Keystate_csi;
            ch_RemoveAll(lib_rl::_db.keyarg);
        } else if (c == 'O') {
            lib_rl::_db.keystate.value = lib_rl_Keystate_ss3;
        } else {
            key.value = c == 'b' ? lib_rl_Key_word_left
                : c == 'f' ? lib_rl_Key_word_right
                : c == 'd' ? lib_rl_Key_kill_word
                : c == lib_rl_Key_backspace ? lib_rl_Key_ctrl_w
                : lib_rl_Key_none;
            done = true;
        }
        break;
    case lib_rl_Keystate_csi:
        if (c >= 0x40 && c <= 0x7e) {
            lib_rl::_db.keystate.value = lib_rl_Keystate_plain;
            key = DecodeSeq(lib_rl::_db.keyarg, c);
            done = true;
        } else if (ch_N(lib_rl::_db.keyarg) < 16) {
            ch_Alloc(lib_rl::_db.keyarg) = c;
        }
        break;
    case lib_rl_Keystate_ss3:
        lib_rl::_db.keystate.value = lib_rl_Keystate_plain;
        key = DecodeSeq("", c);
        done = true;
        break;
    default:
        break;
    }
    if (done) {
        OnKey(key);
    }
}

////////////////////////////////////////////////////////////////////////////////
//
//                                ENGINE
//
////////////////////////////////////////////////////////////////////////////////

// whether the line is valid
bool lib_rl::LineValidQ() {
    return _db.line_valid;
}

//------------------------------------------------------------------------------

// whether EOF
bool lib_rl::EofQ() {
    return !LineValidQ() && _db.eof;
}

//------------------------------------------------------------------------------

// stream error
int lib_rl::Error() {
    return !LineValidQ() ? _db.err : 0;
}

//------------------------------------------------------------------------------

// True while a key means something other than itself: a search is on, or the
// decoder is inside a multi-byte key.
bool lib_rl::SubstateQ() {
    return _db.state.value == lib_rl_State_search || _db.keystate.value != lib_rl_Keystate_plain;
}

// End a search, restoring the line it began with, and drop a half-read key.
void lib_rl::CancelSubstate() {
    _db.keystate.value = lib_rl_Keystate_plain;
    if (_db.state.value == lib_rl_State_search) {
        OnKeySearch(lib_rl::Key(lib_rl_Key_ctrl_g));
        Redisplay();
    }
}

//------------------------------------------------------------------------------

// True when the editor holds the terminal
bool lib_rl::ReadlineQ() {
    return _db.state.value != lib_rl_State_idle;
}

// -----------------------------------------------------------------------------

// Show PROMPT before the line from now on, redrawing it when the editor holds
// the terminal.
void lib_rl::SetPrompt(algo::strptr prompt) {
    _db.cmdline.prompt = prompt;
    if (ReadlineQ()) {
        Redisplay();
    }
}

//------------------------------------------------------------------------------

// switch  mode 0 - normal, 1 - readline
void lib_rl::SwitchMode(int mode) {
    if (_db.isatty) {
        if (mode && !ReadlineQ()) {
            SetState(lib_rl::State(lib_rl_State_edit));
        } else if (!mode && ReadlineQ()) {
            SetState(lib_rl::State(lib_rl_State_idle));
        }
    }
}

//------------------------------------------------------------------------------

// Read every byte waiting on standard input, and return the line once one is
// complete, or an empty strptr while it is not.  On a terminal the bytes are
// editor keys, and the line is redrawn once after them.  Otherwise a line ends at
// a newline or the end of input.  ^D on an empty line, and the end of input, set
// EofQ.  Bytes can wait in the stdio buffer after the descriptor has gone quiet,
// where the iohook never fires for them: a call that returns no line has read
// until EAGAIN, and a call that returns a line may leave bytes, so the app calls
// again from the same step.
strptr lib_rl::GetLine() {
    if (!LineValidQ() && !EofQ()) {
        SwitchMode(1);
    }
    bool more = true;
    while (more && !LineValidQ() && !EofQ()) {
        int c = getc(stdin);
        bool empty = ch_N(_db.edit) == 0 && !SubstateQ();
        if (c == EOF) {
            _db.err = errno != EAGAIN && errno != EINTR ? errno : 0;
            _db.eof = feof(stdin) || _db.err;
            more = false;
        } else if (_db.isatty && c == lib_rl_Key_ctrl_d && empty) {
            // Enter echoes a newline and ^D does not, so end the line here, or the teardown
            // clears the row the prompt stands on.  A zero-width prompt has drawn nothing.
            if (ch_N(_db.cmdline.prompt)) {
                Finish("");
            }
            _db.eof = true;
        } else if (_db.isatty) {
            ApplyByte(u8(c));
        } else if (c == '\n') {
            _db.line_valid = true;
        } else {
            ch_Alloc(_db.line) = c;
        }
    }
    if (!_db.isatty && _db.eof && ch_N(_db.line)) {
        _db.line_valid = true;
    }
    if (ReadlineQ() && !LineValidQ() && !EofQ()) {
        Redisplay();
    }
    if (LineValidQ() || EofQ()) {
        SwitchMode(0);
    }
    return LineValidQ() ? strptr(_db.line) : strptr();
}

//------------------------------------------------------------------------------

// Skip current line
void lib_rl::SkipLine() {
    _db.line_valid = false;
    ch_RemoveAll(_db.line);
}

//------------------------------------------------------------------------------

// Abandon the line being typed.  It stays on the screen marked ^C, and the prompt
// starts again on the row below with an empty line.
void lib_rl::KillBuffer() {
    SkipLine();
    if (ReadlineQ()) {
        CancelSubstate();
        Finish("^C");
    }
    ch_RemoveAll(_db.edit);
    _db.point = 0;
    _db.hist_pos = hist_N();
    if (ReadlineQ()) {
        Redisplay();
    }
}

//------------------------------------------------------------------------------

// The line as it stands in the editor, which an app reads to work ahead of a
// completion it has not been asked for yet.
strptr lib_rl::CurLine() {
    return _db.edit;
}

//------------------------------------------------------------------------------

// True when the word starting at BEG is LINE's first, the only position that
// names a command.
bool lib_rl::FirstWordQ(strptr line, int beg) {
    bool ret = true;
    for (int i = 0; i < beg && i < ch_N(line); i++) {
        if (line.elems[i] != ' ') {
            ret = false;
        }
    }
    return ret;
}

// The last word of LINE, which is the one a completion acts on, as the name it spells: a
// quoted word is read back whole (WordBeg, WordPlain), its closing quote not yet typed included.
tempstr lib_rl::LastWord(strptr line) {
    return WordPlain(ch_RestFrom(line, WordBeg(line, ch_N(line))));
}

// The directory part of WORD: everything before its last '/', with the root
// spelled "/"; empty when WORD names no directory.
strptr lib_rl::WordDir(strptr word) {
    strptr ret;
    int slash = -1;
    for (int i = 0; i < ch_N(word); i++) {
        if (word.elems[i] == '/') {
            slash = i;
        }
    }
    if (slash == 0) {
        ret = ch_FirstN(word, 1);
    } else if (slash > 0) {
        ret = ch_FirstN(word, slash);
    }
    return ret;
}

// The name part of WORD -- everything after its last '/'.
strptr lib_rl::WordName(strptr word) {
    strptr ret = word;
    for (int i = 0; i < ch_N(word); i++) {
        if (word.elems[i] == '/') {
            ret = ch_RestFrom(word, i + 1);
        }
    }
    return ret;
}

// Return the candidate path for ENTRY, a name listed in the directory that PREFIX spells
// (WordDir with its slash, empty for the cwd): PREFIX then ENTRY, and ./ then ENTRY when
// PREFIX is empty and ENTRY starts with a dash, since a command reads a word that starts with
// a dash as an option, quoted or not.  The browser client's completion offers the same ./<entry>.
tempstr lib_rl::PathCand(strptr prefix, strptr entry) {
    tempstr ret;
    if (ch_N(prefix) == 0 && StartsWithQ(entry, "-")) {
        ret << "./";
    }
    ret << prefix << entry;
    return ret;
}

//------------------------------------------------------------------------------

// Offer WORD as a candidate for the completion query in flight.  Call only from
// the h_compl hook, once per word that matches what the user typed.
void lib_rl::AddCandidate(strptr word) {
    cand_Alloc() = word;
}

// Return WORD, a name the completion offers, as one word of the line: quoted as ssim
// (strptr_ToSsimWord), which the command tokenizer and the tuple reader both read back, when it holds
// a byte the tokenizer breaks a bare word at (algo_lib::_db.SsimBreakValue: a blank or a
// bracket), a ':', which the tuple reader ends an attribute name at, a quote, a backslash, a
// '#' or a control byte, and as it is otherwise.  A name
// someone else chose then lands as one word, never as several operands of the verb typed.  A
// leading dash stays an option of that verb, quoted or not, since a command tests for it after
// the quotes are read; a path completion offers such an entry as ./<entry> (PathCand).
tempstr lib_rl::CandWord(strptr word) {
    bool plain = true;
    for (int i = 0; i < ch_N(word); i++) {
        u8 c = word.elems[i];
        plain = plain && !ch_qGetBit(algo_lib::_db.SsimBreakValue, c) && c != ':' && c != '\'' && c != '"' && c != '\\' && c != '#' && c >= 0x20 && c != 0x7f;
    }
    return plain ? tempstr(word) : algo::strptr_ToSsimWord(word);
}

//------------------------------------------------------------------------------

// Return the text a Tab puts in place of WORD, the name the cursor ends: the common prefix of
// the candidates offered, as one word of the line (CandWord), with a blank after a unique
// candidate that is no directory, since a directory completes one component at a time.  Empty
// when the candidates add nothing to WORD.  Quotes go around the whole word, so a prefix that
// stops inside a quoted name reads back whole on the next Tab (LastWord).  A directory or a
// shared prefix is a word still being typed, so its quote stays open: text typed after it
// belongs to the same name, and both readers read an open quote to the end of the line.
tempstr lib_rl::ComplText(strptr word) {
    tempstr common(lib_rl::CommonPrefix());
    bool unique = lib_rl::cand_N() == 1;
    bool dir = ch_N(common) > 0 && common.ch_elems[ch_N(common) - 1] == '/';
    tempstr ret;
    if (unique || ch_N(common) > ch_N(word)) {
        bool done = unique && !dir;
        ret << lib_rl::CandWord(common);
        bool quoted = ch_N(ret) > 1 && (ret.ch_elems[0] == '"' || ret.ch_elems[0] == '\'');
        if (!done && quoted) {
            ch_RemoveLast(ret);
        }
        ret << (done ? " " : "");
    }
    return ret;
}

// The longest prefix every offered candidate shares, empty when none was offered.
// For `part`, `passwd` and `path` it is `pa`; for one candidate it is that word,
// so a unique match completes outright.
tempstr lib_rl::CommonPrefix() {
    tempstr ret;
    bool first = true;
    ind_beg(lib_rl::_db_cand_curs, cand, lib_rl::_db) {
        if (first) {
            ret = cand;
            first = false;
        } else {
            int n = 0;
            while (n < ch_N(ret) && n < ch_N(cand) && ret.ch_elems[n] == cand.ch_elems[n]) {
                n++;
            }
            ret.ch_n = n;
        }
    }ind_end;
    return ret;
}

////////////////////////////////////////////////////////////////////////////////
//
//                                SETUP/TEARDOWN
//
////////////////////////////////////////////////////////////////////////////////

// Begin reading lines for application APP with prompt PROMPT: load the history,
// register standard input with the event loop, and, on a terminal, draw the
// prompt.  The app sets _db.iohook.callback to learn that input is waiting, and
// calls GetLine from a step to read it.
void lib_rl::BeginReadline(strptr app, strptr prompt) {
    if (!ValidQ(_db.iohook.fildes)) {
        _db.cmdline.app = app;
        _db.cmdline.prompt = prompt;
        _db.isatty = isatty(0);
        InitHistory();
        _db.iohook.fildes = algo::Fildes(0);
        algo::SetBlockingMode(_db.iohook.fildes, false);
        IOEvtFlags flags;
        read_Set(flags, true);
        algo_lib::IohookAdd(_db.iohook, flags);
        SwitchMode(1);
    }
}

//------------------------------------------------------------------------------

// Stop reading lines, and give the terminal back the modes it had.
void lib_rl::EndReadline() {
    if (ValidQ(_db.iohook.fildes)) {
        SwitchMode(0);
        algo::Refurbish(_db.iohook);
    }
}

//------------------------------------------------------------------------------

// restore terminal settings
void lib_rl::iohook_Cleanup() {
    EndReadline();
}

//------------------------------------------------------------------------------

// flush unread input, so it will not go to shell
void lib_rl::FlushInput() {
    while (getc(stdin) != EOF) {
    }
}
