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

    // Return the prompt the line shows: the app's prompt, or in a search the
    // search string, saying when no history line matches.
    tempstr ShownPrompt();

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

    // Return TEXT, a paste, as a line the editor can hold: with MULTILINE, which an
    // app sets in _db.multiline when its line may span lines, each line break (LF,
    // CR LF, a lone CR, U+2028, U+2029) becomes one LF and each run of tabs one
    // space; without it each run of line breaks and tabs becomes one space.  Every
    // character the terminal would not draw drops: a C0 control, DEL, an escape
    // sequence, a C1 control, a format character (InvisibleQ), a byte of no valid
    // UTF-8 sequence.  NDROP gains the characters dropped, an escape sequence
    // counting one.
    tempstr SanitizePaste(strptr text, bool multiline, int &ndrop);

    // True when KEY carries pasted text: a paste, a later piece of one, or a
    // paste the terminal sent unmarked.
    bool PasteKeyQ(lib_rl::Key key);

    // Insert TEXT, the text of paste key KEY, sanitized (SanitizePaste, with line
    // breaks kept when _db.multiline), where the editor's keys type: at the cursor
    // in state edit, at the end of the search string in state search.  The count of
    // characters sanitizing dropped (paste_ndrop) starts at a paste key and adds up
    // over the paste_more keys of a long paste, which with it make one group of
    // edits for undo.  No byte of a paste ends the line or runs an editor command.
    void ApplyPaste(lib_rl::Key key, strptr text);

    // Insert TEXT at the cursor as typed text, a newline included, so it joins a
    // group of typing that undo (C-_) takes back whole.  An app that binds a key to
    // insert text (lltui's C-j, a newline) calls it in state edit.
    void Insert(strptr text);

    // Hand the bytes of the open paste to _db.paste as a paste key in KEY (paste
    // for its first piece, paste_more after), all but a tail that may begin the end
    // marker ESC [201~, which waits for the bytes after it; the paste stays open.
    // Return false when no byte goes.
    bool PasteChunkMaybe(lib_rl::Key &key);

    // Make BYTES, the bytes of one read of the terminal, a paste the terminal
    // sent unmarked: KEY gets a paste_bare key, and BYTES its text in _db.paste
    // until the next key.
    void BarePaste(strptr bytes, lib_rl::Key &key);

    // End the lone Esc the decoder holds, when it holds one: KEY gets the Esc
    // key.  The caller knows no byte followed the Esc in time.  Return whether
    // it ended one.
    bool EndEscMaybe(lib_rl::Key &key);

    // End the open paste whose end marker never came, so the next byte starts a
    // key; the bytes it holds back, at most a cut-off marker, drop.
    void EndPaste();

    // Return the newest entry of the kill ring, the text C-y inserts; empty when
    // nothing was killed.
    strptr LastKill();

    // True when M-y would act: the last key that edited the line was C-y or M-y
    // (the open group of edits is a yank's), and the kill-ring entry it inserted
    // (yank_pos) still stands on the line from yank_beg up to the cursor.  An app
    // asks it before it applies M-y, to say why M-y changes nothing.
    bool YankPopQ();

    // Feed byte C, read from the terminal, to the key decoder, and return true
    // when it completes a key, which goes to KEY.  An unfinished key is kept in
    // _db.keystate and _db.keyarg.  A bracketed paste, the bytes between ESC [200~
    // and ESC [201~, is one paste key, its text in _db.paste until the next call,
    // and no byte of it decodes as a key; a long paste comes in pieces of 4 KiB
    // (PasteChunkMaybe), a paste key and then paste_more keys.  C-v decodes as Page Down and M-v as Page Up,
    // as emacs scrolls.  M-DEL and M-C-h (Alt-Backspace) decode as kill_word_back,
    // not C-w, so an app that binds C-w still edits with them; ESC and any other
    // printable byte c decodes as meta + c (M-x), which the editor ignores but for
    // M-<, M->, M-y and the case keys M-c, M-u, M-l.  A library that owns the
    // terminal decodes with this, keeps the keys it binds, and gives the rest to
    // ApplyKey.
    bool DecodeByte(u8 c, lib_rl::Key &key);

    // Apply KEY in the current state.  A key that ends the line sets LineValidQ.  A
    // paste key does nothing here: its text goes in with ApplyPaste.
    void ApplyKey(lib_rl::Key key);

    // Feed byte C, read from the terminal, to the key decoder, and apply the key it
    // completes in the current state; a paste goes in as text (ApplyPaste).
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

    // Offer WORD as a candidate for the completion query in flight, once per word
    // that matches what the user typed: from the h_compl hook, or from an app that
    // fills the register itself (lltui's Tab) and empties it once it read
    // CommonPrefix or CandListText.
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

    // Begin editing lines for application APP with prompt PROMPT inside a screen
    // that another library owns and draws: load the history and enter state edit,
    // writing nothing to the terminal.  The owner feeds keys to ApplyKey, draws
    // _db.edit with the cursor at _db.point, and takes a line when LineValidQ.
    void BeginEmbed(strptr app, strptr prompt);

    // Stop reading lines, and give the terminal back the modes it had.
    void EndReadline();

    // restore terminal settings
    //     (user-implemented function, prototype is in amc-generated header)
    // void iohook_Cleanup(); // dmmeta.ffunc:lib_rl.FDb.iohook.Cleanup

    // flush unread input, so it will not go to shell
    void FlushInput();
}
