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
// Header: include/lib_rl.h
//

#include "include/gen/lib_rl_gen.h"
#include "include/gen/lib_rl_gen.inl.h"

namespace lib_rl { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_rl/lib_rl.cpp
    //

    // compose history file name
    tempstr HistoryFile(strptr app);

    // Load history from the history file, keeping its last max_history lines.  A file
    // that holds more is rewritten with the kept lines.
    void InitHistory();

    // get last history line, empty if none
    strptr LastHistory();

    // Add LINE to history and append it to the history file, unless it is empty or
    // repeats the last line.
    void AddHistory(strptr line);

    // Return TEXT, a line or a search string the user edits, as the terminal shows it: each
    // control byte in caret notation (^A, ^[, ^?), so a byte that a pasted line or a completed
    // entry name carries never moves the cursor or hides the words after it.
    tempstr ShownText(strptr text);

    // prlog handler: erase the prompt and line, print STR through the app's handler,
    // and draw them again below it, so a log line never lands in the middle of what
    // the user is typing.  LOGCAT and TIME pass through.
    void Prlog(algo_lib::FLogcat *logcat, algo::SchedTime time, strptr str);

    // setup own prlog function
    void RedirectPrlog();

    // restore prlog function
    void RestorePrlog();

    // Return the candidates as rows of columns that fit in COLS columns, each row ended by CR LF,
    // each name as ShownText shows it, so a control byte an entry name carries (ESC[2K) prints in
    // caret notation and never moves the cursor or clears a row.
    tempstr CandListText(int cols);

    // Feed byte C, read from the terminal, to the key decoder, and apply the key it
    // completes in the current state.  An unfinished key is kept in _db.keystate and
    // _db.keyarg.  A key that ends the line sets LineValidQ.
    void ApplyByte(u8 c);

    // whether the line is valid
    bool LineValidQ();

    // whether EOF
    bool EofQ();

    // stream error
    int Error();

    // True while a key means something other than itself: a search is on, or the
    // decoder is inside a multi-byte key.
    bool SubstateQ();

    // End a search, restoring the line it began with, and drop a half-read key.
    void CancelSubstate();

    // True when the editor holds the terminal
    bool ReadlineQ();

    // Show PROMPT before the line from now on, redrawing it when the editor holds
    // the terminal.
    void SetPrompt(algo::strptr prompt);

    // switch  mode 0 - normal, 1 - readline
    void SwitchMode(int mode);

    // Read every byte waiting on standard input, and return the line once one is
    // complete, or an empty strptr while it is not.  On a terminal the bytes are
    // editor keys, and the line is redrawn once after them.  Otherwise a line ends at
    // a newline or the end of input.  ^D on an empty line, and the end of input, set
    // EofQ.  Bytes can wait in the stdio buffer after the descriptor has gone quiet,
    // where the iohook never fires for them: a call that returns no line has read
    // until EAGAIN, and a call that returns a line may leave bytes, so the app calls
    // again from the same step.
    strptr GetLine();

    // Skip current line
    void SkipLine();

    // Abandon the line being typed.  It stays on the screen marked ^C, and the prompt
    // starts again on the row below with an empty line.
    void KillBuffer();

    // The line as it stands in the editor, which an app reads to work ahead of a
    // completion it has not been asked for yet.
    strptr CurLine();

    // True when the word starting at BEG is LINE's first, the only position that
    // names a command.
    bool FirstWordQ(strptr line, int beg);

    // The last word of LINE, which is the one a completion acts on, as the name it spells: a
    // quoted word is read back whole (WordBeg, WordPlain), its closing quote not yet typed included.
    tempstr LastWord(strptr line);

    // The directory part of WORD: everything before its last '/', with the root
    // spelled "/"; empty when WORD names no directory.
    strptr WordDir(strptr word);

    // The name part of WORD -- everything after its last '/'.
    strptr WordName(strptr word);

    // Return the candidate path for ENTRY, a name listed in the directory that PREFIX spells
    // (WordDir with its slash, empty for the cwd): PREFIX then ENTRY, and ./ then ENTRY when
    // PREFIX is empty and ENTRY starts with a dash, since a command reads a word that starts with
    // a dash as an option, quoted or not.  The browser client's completion offers the same ./<entry>.
    tempstr PathCand(strptr prefix, strptr entry);

    // Offer WORD as a candidate for the completion query in flight.  Call only from
    // the h_compl hook, once per word that matches what the user typed.
    void AddCandidate(strptr word);

    // Return WORD, a name the completion offers, as one word of the line: quoted as ssim
    // (strptr_ToSsimWord), which the command tokenizer and the tuple reader both read back, when it holds
    // a byte the tokenizer breaks a bare word at (algo_lib::_db.SsimBreakValue: a blank or a
    // bracket), a ':', which the tuple reader ends an attribute name at, a quote, a backslash, a
    // '#' or a control byte, and as it is otherwise.  A name
    // someone else chose then lands as one word, never as several operands of the verb typed.  A
    // leading dash stays an option of that verb, quoted or not, since a command tests for it after
    // the quotes are read; a path completion offers such an entry as ./<entry> (PathCand).
    tempstr CandWord(strptr word);

    // Return the text a Tab puts in place of WORD, the name the cursor ends: the common prefix of
    // the candidates offered, as one word of the line (CandWord), with a blank after a unique
    // candidate that is no directory, since a directory completes one component at a time.  Empty
    // when the candidates add nothing to WORD.  Quotes go around the whole word, so a prefix that
    // stops inside a quoted name reads back whole on the next Tab (LastWord).  A directory or a
    // shared prefix is a word still being typed, so its quote stays open: text typed after it
    // belongs to the same name, and both readers read an open quote to the end of the line.
    tempstr ComplText(strptr word);

    // The longest prefix every offered candidate shares, empty when none was offered.
    // For `part`, `passwd` and `path` it is `pa`; for one candidate it is that word,
    // so a unique match completes outright.
    tempstr CommonPrefix();

    // Begin reading lines for application APP with prompt PROMPT: load the history,
    // register standard input with the event loop, and, on a terminal, draw the
    // prompt.  The app sets _db.iohook.callback to learn that input is waiting, and
    // calls GetLine from a step to read it.
    void BeginReadline(strptr app, strptr prompt);

    // Stop reading lines, and give the terminal back the modes it had.
    void EndReadline();

    // restore terminal settings
    //     (user-implemented function, prototype is in amc-generated header)
    // void iohook_Cleanup(); // dmmeta.ffunc:lib_rl.FDb.iohook.Cleanup

    // flush unread input, so it will not go to shell
    void FlushInput();
}
