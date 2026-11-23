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
// Source: cpp/atf_unit/lib_rl.cpp
//

#include "include/algo.h"
#include "include/atf_unit.h"
#include "include/lib_rl.h"

// Offer CANDS (a |-separated list) as the answer to a completion query, as the
// h_compl hook does, and report what a Tab would insert.
static tempstr Complete(strptr cands) {
    lib_rl::cand_RemoveAll();
    ind_beg(algo::Sep_curs, cand, cands, '|') {
        lib_rl::AddCandidate(cand);
    }ind_end;
    tempstr ret(lib_rl::CommonPrefix());
    lib_rl::cand_RemoveAll();
    return ret;
}

// Tab inserts what every candidate agrees on.  One candidate completes the word, and
// several advance as far as they are alike.  An empty answer inserts nothing, which
// keeps a mistyped verb on the line.
void atf_unit::unittest_lib_rl_CommonVerbPrefix() {
    // one candidate: the whole word
    vrfyeq_(Complete("path"), "path");
    vrfyeq_(Complete("-ssim"), "-ssim");
    // several: only the part they share
    vrfyeq_(Complete("part|passwd|path"), "pa");
    vrfyeq_(Complete("-ssim|-stop"), "-s");
    // one word that is a prefix of another stops at the shorter
    vrfyeq_(Complete("read|readonly"), "read");
    // an unrelated neighbour drags the shared prefix back to nothing
    vrfyeq_(Complete("read|node"), "");
    // nothing offered, nothing inserted
    vrfyeq_(Complete(""), "");
    lib_rl::cand_RemoveAll();
}

// Offer CANDS (a |-separated list) for WORD and report what a Tab puts in place of the word.
static tempstr ComplText(strptr word, strptr cands) {
    lib_rl::cand_RemoveAll();
    ind_beg(algo::Sep_curs, cand, cands, '|') {
        lib_rl::AddCandidate(cand);
    }ind_end;
    tempstr ret(lib_rl::ComplText(word));
    lib_rl::cand_RemoveAll();
    return ret;
}

// A name that needs quotes completes as a plain one does:
// 1. Check that a unique plain entry completes with a blank, and a directory without one.
// 2. Check that a directory whose name holds a blank completes quoted, its quote left open for
//    the name typed next, and that the next Tab reads the open word back as the directory
//    (LastWord).
// 3. Check that two entries sharing a blank complete their shared prefix as one open word,
//    which the next Tab reads back whole.
// 4. Check that a plain and a quoted candidate still advance by their shared prefix.
void atf_unit::unittest_lib_rl_ComplQuoted() {
    vrfyeq_(ComplText("/public/or", "/public/orders"), "/public/orders ");
    vrfyeq_(ComplText("/public/d", "/public/dir/"), "/public/dir/");
    tempstr dir = ComplText("/public/my", "/public/my dir/");
    vrfyeq_(dir, "\"/public/my dir/");
    vrfyeq_(lib_rl::LastWord(tempstr() << "ls " << dir), "/public/my dir/");
    tempstr shared = ComplText("/public/a", "/public/a b1|/public/a b2");
    vrfyeq_(shared, "\"/public/a b");
    vrfyeq_(lib_rl::LastWord(tempstr() << "ls " << shared), "/public/a b");
    vrfyeq_(ComplText("/public/", "/public/ab|/public/a b"), "/public/a");
    vrfyeq_(ComplText("/public/a b", "/public/a b1|/public/a b2"), "");
}


// A completed name lands as one word, and a line shows its control bytes:
// 1. Check that a plain name stays as it is, a '|' or '%' in it included, and that names holding
//    a blank (one of them a regx with '|' and '%'), a bracket, a quote, a backslash, a '#', a ':' or a
//    control byte come back quoted, and that each
//    quoted name reads back as one word of the command tokenizer (algo::CmdlineToArgv) and of the
//    tuple reader (algo::Tuple_ReadStrptr), which reads a command's at and verb.
// 2. Check that the shown line carries each control byte in caret notation.
// 3. Check that the candidate list a second Tab prints carries an entry name's control bytes in
//    caret notation, its columns padded by the width shown.
void atf_unit::unittest_lib_rl_CandWord() {
    vrfyeq_(lib_rl::CandWord("/public/orders"), "/public/orders");
    vrfyeq_(lib_rl::CandWord("/public/-x"), "/public/-x");
    vrfyeq_(lib_rl::CandWord("/public/a|b%"), "/public/a|b%");
    vrfyeq_(lib_rl::CandWord("/public/a -del b"), "\"/public/a -del b\"");
    algo::StringAry names;
    ind_beg(algo::Word_curs, name, "/public/x(y) /public/x{y} /public/x]y /public/x#y") {
        ary_Alloc(names) = name;
    }ind_end;
    ary_Alloc(names) = "/public/it's";
    ary_Alloc(names) = "/public/a\x01" "b";
    ary_Alloc(names) = "junk|txn-% path |";
    ary_Alloc(names) = "/public/a:b";
    ary_Alloc(names) = "gw-0-0:x";
    ind_beg(algo::StringAry_ary_curs, name, names) {
        vrfy_(lib_rl::CandWord(name) != name);
        algo::StringAry words;
        algo::CmdlineToArgv(tempstr() << "path " << lib_rl::CandWord(name) << " -del", words);
        vrfyeq_(ary_N(words), 3);
        vrfyeq_(ary_qFind(words, 1), name);
        algo::Tuple tuple;
        vrfy_(algo::Tuple_ReadStrptr(tuple, tempstr() << "at " << lib_rl::CandWord(name) << " path", false));
        vrfyeq_(attrs_N(tuple), 2);
        vrfyeq_(attrs_qFind(tuple, 0).value, name);
    }ind_end;
    vrfyeq_(lib_rl::ShownText("ls /a\x1b[2Kb"), "ls /a^[[2Kb");
    vrfyeq_(lib_rl::ShownText("x\x7fy\x01"), "x^?y^A");
    vrfyeq_(lib_rl::ShownText("plain"), "plain");
    lib_rl::cand_RemoveAll();
    lib_rl::AddCandidate("/public/a\x1b[2Kb");
    lib_rl::AddCandidate("/public/c");
    vrfyeq_(lib_rl::CandListText(80), "/public/a^[[2Kb  /public/c\r\n");
    lib_rl::cand_RemoveAll();
}

// A path completion offers an entry of the cwd that starts with a dash as ./<entry>:
// 1. Check that the cwd's entries -r and -del become ./-r and ./-del, and that ./-r reads back
//    from a command line as a word a verb takes for no option.
// 2. Check that an entry below a named directory, and a plain cwd entry, keep their spelling.
void atf_unit::unittest_lib_rl_PathCand() {
    vrfyeq_(lib_rl::PathCand("", "-r"), "./-r");
    vrfyeq_(lib_rl::PathCand("", "-del"), "./-del");
    algo::StringAry words;
    algo::CmdlineToArgv(tempstr() << "path " << lib_rl::CandWord(lib_rl::PathCand("", "-r")), words);
    vrfyeq_(ary_N(words), 2);
    vrfyeq_(StartsWithQ(ary_qFind(words, 1), "-"), false);
    vrfyeq_(lib_rl::PathCand("/public/", "-r"), "/public/-r");
    vrfyeq_(lib_rl::PathCand("./", "-r"), "./-r");
    vrfyeq_(lib_rl::PathCand("", "orders"), "orders");
}

// Split a line being edited into the word being typed and, for a path, the directory
// and the name.
void atf_unit::unittest_lib_rl_Word() {
    // the first word is the one nothing but blanks precedes
    vrfyeq_(lib_rl::FirstWordQ("ls /pub", 0), true);
    vrfyeq_(lib_rl::FirstWordQ("  ls", 2), true);
    vrfyeq_(lib_rl::FirstWordQ("ls /pub", 3), false);
    vrfyeq_(lib_rl::FirstWordQ("ls -n /pub", 6), false);
    // the word a completion acts on is the last one
    vrfyeq_(lib_rl::LastWord(""), "");
    vrfyeq_(lib_rl::LastWord("ls"), "ls");
    vrfyeq_(lib_rl::LastWord("ls /pub"), "/pub");
    vrfyeq_(lib_rl::LastWord("ls -l /public/an"), "/public/an");
    vrfyeq_(lib_rl::LastWord("ls "), "");
    // a quoted word is one word, its quotes read, its closing quote typed or not
    vrfyeq_(lib_rl::LastWord("ls \"/public/a b\""), "/public/a b");
    vrfyeq_(lib_rl::LastWord("ls \"/public/my dir/"), "/public/my dir/");
    vrfyeq_(lib_rl::LastWord("ls '/public/a b' c"), "c");
    // a word with no slash names no directory, so the caller's own applies
    vrfyeq_(lib_rl::WordDir("an"), "");
    vrfyeq_(lib_rl::WordName("an"), "an");
    // one leading slash is the root, which keeps its slash
    vrfyeq_(lib_rl::WordDir("/pub"), "/");
    vrfyeq_(lib_rl::WordName("/pub"), "pub");
    vrfyeq_(lib_rl::WordDir("/"), "/");
    vrfyeq_(lib_rl::WordName("/"), "");
    // deeper, the directory is everything before the last slash
    vrfyeq_(lib_rl::WordDir("/public/an"), "/public");
    vrfyeq_(lib_rl::WordName("/public/an"), "an");
    vrfyeq_(lib_rl::WordDir("/public/"), "/public");
    vrfyeq_(lib_rl::WordName("/public/"), "");
    vrfyeq_(lib_rl::WordDir("a/b/c"), "a/b");
    vrfyeq_(lib_rl::WordName("a/b/c"), "c");
    // the two halves put back together are the word again
    vrfyeq_(lib_rl::WordName(""), "");
    vrfyeq_(lib_rl::WordDir(""), "");
}


// The app names the history file, and it sits in the user's home.
void atf_unit::unittest_lib_rl_HistoryFile() {
    tempstr named = lib_rl::HistoryFile("demo");
    vrfyeq_(algo::Pathcomp(named, "/RR"), ".demo_history");
    tempstr anon = lib_rl::HistoryFile("");
    vrfyeq_(algo::Pathcomp(anon, "/RR"), ".history");
    // both land in the same directory
    vrfyeq_(algo::Pathcomp(named, "/RL"), algo::Pathcomp(anon, "/RL"));
}

// -----------------------------------------------------------------------------

// Feed KEYS to the editor one byte at a time, as GetLine does with terminal input.
static void Type(strptr keys) {
    for (int i = 0; i < ch_N(keys); i++) {
        lib_rl::ApplyByte(u8(keys.elems[i]));
    }
}

// Offer the verbs `read` and `reset` to the completion query COMPL_ that they
// complete.  CTX is the hook's context, unused.
static void OfferRe(int &ctx, lib_rl::Compl &compl_) {
    (void)ctx;
    if (StartsWithQ("read", compl_.word)) {
        lib_rl::AddCandidate("read");
    }
    if (StartsWithQ("reset", compl_.word)) {
        lib_rl::AddCandidate("reset");
    }
}

// Put the editor in state edit with an empty line and HIST as its history, without
// touching the terminal.
static void EditBegin(strptr hist) {
    lib_rl::_db.state = lib_rl::State(lib_rl_State_edit);
    lib_rl::_db.keystate = lib_rl::Keystate(lib_rl_Keystate_plain);
    lib_rl::hist_RemoveAll();
    ind_beg(algo::Sep_curs, line, hist, '|') {
        if (ch_N(line)) {
            lib_rl::hist_Alloc() = line;
        }
    }ind_end;
    lib_rl::_db.hist_pos = lib_rl::hist_N();
    ch_RemoveAll(lib_rl::_db.edit);
    lib_rl::_db.point = 0;
    lib_rl::SkipLine();
}

// Leave the editor idle and empty, as the other tests expect it.
static void EditEnd() {
    EditBegin("");
    lib_rl::_db.state = lib_rl::State(lib_rl_State_idle);
}

// The editor's keys follow the emacs bindings: motion by character and word, kill
// and yank, deletion over a multi-byte character, and the escape sequences for the
// arrows, Home, End and Delete.
void atf_unit::unittest_lib_rl_EditKey() {
    EditBegin("");
    Type("hello world");
    Type("\x01X\x05!");
    vrfyeq_(lib_rl::_db.edit, "Xhello world!");
    Type("\x17");
    vrfyeq_(lib_rl::_db.edit, "Xhello ");
    vrfyeq_(lib_rl::_db.killbuf, "world!");
    Type("\x19");
    vrfyeq_(lib_rl::_db.edit, "Xhello world!");
    // meta-b twice reaches the first word, and meta-d kills it
    Type("\033b\033b\033d");
    vrfyeq_(lib_rl::_db.edit, " world!");
    // Home, then ctrl-right to the end of the next word
    Type("\033[H\033[1;5C");
    vrfyeq_(lib_rl::_db.point, 7);
    // a left arrow and Delete, then SS3 Home and Delete
    Type("\033[D\033[3~");
    vrfyeq_(lib_rl::_db.edit, " world");
    Type("\033OH\033[3~");
    vrfyeq_(lib_rl::_db.edit, "world");
    // SS3 End, two left arrows, ^K
    Type("\033OF\033[D\033[D\x0b");
    vrfyeq_(lib_rl::_db.edit, "wor");
    Type("\x15");
    vrfyeq_(lib_rl::_db.edit, "");
    // backspace takes the whole of a multi-byte character
    Type(" \xc3\xa9\xe2\x82\xac\x7f");
    vrfyeq_(lib_rl::_db.edit, " \xc3\xa9");
    Type("\x02\x02\x06");
    vrfyeq_(lib_rl::_db.point, 1);
    // a lone ESC leaves a key half read until ^C cancels it
    Type("\033");
    vrfyeq_(lib_rl::SubstateQ(), true);
    lib_rl::CancelSubstate();
    vrfyeq_(lib_rl::SubstateQ(), false);
    Type("\r");
    vrfyeq_(lib_rl::LineValidQ(), true);
    vrfyeq_(lib_rl::_db.line, " \xc3\xa9");
    vrfyeq_(lib_rl::_db.edit, "");
    EditEnd();
}

// ^P and ^N walk history and return to the line being typed.  ^R searches history
// backward; ^G restores the line the search began with; Enter accepts the match.
void atf_unit::unittest_lib_rl_EditHistory() {
    EditBegin("ls /a|pwd");
    Type("typed");
    Type("\x10");
    vrfyeq_(lib_rl::_db.edit, "pwd");
    Type("\033[A");
    vrfyeq_(lib_rl::_db.edit, "ls /a");
    Type("\033[A");
    vrfyeq_(lib_rl::_db.edit, "ls /a");
    Type("\x0e\x0e");
    vrfyeq_(lib_rl::_db.edit, "typed");
    Type("\x12l");
    vrfyeq_(lib_rl::_db.state.value, lib_rl_State_search);
    vrfyeq_(lib_rl::_db.edit, "ls /a");
    vrfyeq_(lib_rl::_db.point, 0);
    Type("\x07");
    vrfyeq_(lib_rl::_db.state.value, lib_rl_State_edit);
    vrfyeq_(lib_rl::_db.edit, "typed");
    Type("\x12w\x7fp");
    vrfyeq_(lib_rl::_db.edit, "pwd");
    // a key with no meaning in search ends it on the match
    Type("\x05X");
    vrfyeq_(lib_rl::_db.state.value, lib_rl_State_edit);
    vrfyeq_(lib_rl::_db.edit, "pwdX");
    Type("\x12zzz");
    vrfyeq_(lib_rl::_db.edit, "pwdX");
    Type("\r");
    vrfyeq_(lib_rl::LineValidQ(), true);
    vrfyeq_(lib_rl::_db.line, "pwdX");
    lib_rl::SkipLine();
    // ^N after a search comes back to the new line typed before it
    Type("fresh\x12l\x05");
    vrfyeq_(lib_rl::_db.edit, "ls /a");
    Type("\x0e\x0e");
    vrfyeq_(lib_rl::_db.edit, "fresh");
    EditEnd();
}

// Offer the entries /public/my dir/ and /public/my dir/orders that start with the word of the
// completion query COMPL_.  CTX is the hook's context, unused.
static void OfferMyDir(int &ctx, lib_rl::Compl &compl_) {
    (void)ctx;
    ind_beg(algo::Sep_curs, cand, "/public/my dir/|/public/my dir/orders", '|') {
        if (StartsWithQ(cand, compl_.word)) {
            lib_rl::AddCandidate(cand);
        }
    }ind_end;
}

// Complete a quoted name across Tabs, and inside a closed quoted word:
// 1. Type `ls /public/my` and Tab, and check that the line reads `ls "/public/my dir/`, its quote
//    open.
// 2. Type `or` and Tab, and check that the typed text completes `"/public/my dir/orders" `.
// 3. On `ls "/public/my d"` with the cursor before the closing quote, Tab, and check that the
//    line holds one word, `ls "/public/my dir/`.
// 4. On `ls "/public/my d/x"` with the cursor after `my d`, Tab, and check that the rest of the
//    word stays inside the same quotes, `ls "/public/my dir//x"`, with the cursor after `dir/`.
void atf_unit::unittest_lib_rl_EditQuoted() {
    EditBegin("");
    int ctx = 0;
    lib_rl::h_compl_Set2(ctx, OfferMyDir);
    Type("ls /public/my\t");
    vrfyeq_(lib_rl::_db.edit, "ls \"/public/my dir/");
    Type("or\t");
    vrfyeq_(lib_rl::_db.edit, "ls \"/public/my dir/orders\" ");
    EditBegin("");
    Type("ls \"/public/my d\"\x02\t");
    vrfyeq_(lib_rl::_db.edit, "ls \"/public/my dir/");
    EditBegin("");
    Type("ls \"/public/my d/x\"\x02\x02\x02\t");
    vrfyeq_(lib_rl::_db.edit, "ls \"/public/my dir//x\"");
    vrfyeq_(lib_rl::_db.point, i32(ch_N(strptr("ls \"/public/my dir/"))));
    lib_rl::_db.h_compl = NULL;
    EditEnd();
}

// The word of the last completion query OfferFoo answered.
static tempstr offer_word;

// Offer the name foo to the completion query COMPL_ when it starts with the query's word, and
// note the word.  CTX is the hook's context, unused.
static void OfferFoo(int &ctx, lib_rl::Compl &compl_) {
    (void)ctx;
    offer_word = compl_.word;
    if (StartsWithQ("foo", compl_.word)) {
        lib_rl::AddCandidate("foo");
    }
}

// Complete at a word's edge as the command tokenizer splits the line, and close an open quote on Enter:
// 1. On `read -n` with the cursor before `-n`, Tab, and check that the name goes in as a word of
//    its own, `read foo -n`.  Do the same before `f` of `read f`.
// 2. On `ls "ab"f`, Tab, and check that the query's word is `f`, which the tokenizer reads as a
//    word of its own after the closing quote, and that the line reads `ls "ab"foo `.
// 3. Type `ls /public/my`, Tab and Enter, and check that the line handed to the app is
//    `ls "/public/my dir/"`, its quote closed, so a word the app appends stays outside it.
// 4. Type `ls "a b\` and Enter, and check that the line is `ls "a b"`: the backslash, which would
//    escape the closing quote, goes.  Do the same for `ls "a\\\`, which ends `ls "a\\"`.
// 5. Type `ls -x:"a b`, Tab, and check that the query's word is `-x:"a b`, a value's quote holding
//    the blank.  Press Enter, and check that the line is `ls -x:"a b"`, the value's quote closed.
// 6. On `ls "q"` with the cursor before `"q"`, Tab, and check that the directory the candidates
//    share goes in closed and a blank apart, `ls "/public/my dir/" "q"`, with the cursor inside
//    its closing quote.  Tab again, and check that the name goes on inside the same quotes.
// 7. On `ls /pub/x` with the cursor after `/pub`, Tab, and check that the rest of the bare word
//    stays in the same word, `ls "/public/my dir//x"`, with the cursor after `dir/`.
void atf_unit::unittest_lib_rl_EditWordEdge() {
    EditBegin("");
    int ctx = 0;
    lib_rl::h_compl_Set2(ctx, OfferFoo);
    Type("read -n\x02\x02\t");
    vrfyeq_(lib_rl::_db.edit, "read foo -n");
    EditBegin("");
    Type("read f\x02\t");
    vrfyeq_(lib_rl::_db.edit, "read foo f");
    EditBegin("");
    Type("ls \"ab\"f\t");
    vrfyeq_(offer_word, "f");
    vrfyeq_(lib_rl::_db.edit, "ls \"ab\"foo ");
    EditBegin("");
    lib_rl::h_compl_Set2(ctx, OfferMyDir);
    Type("ls /public/my\t\r");
    vrfyeq_(lib_rl::_db.line, "ls \"/public/my dir/\"");
    EditBegin("");
    Type("ls \"a b\\\r");
    vrfyeq_(lib_rl::_db.line, "ls \"a b\"");
    EditBegin("");
    Type("ls \"a\\\\\\\r");
    vrfyeq_(lib_rl::_db.line, "ls \"a\\\\\"");
    EditBegin("");
    lib_rl::h_compl_Set2(ctx, OfferFoo);
    Type("ls -x:\"a b\t");
    vrfyeq_(offer_word, "-x:\"a b");
    Type("\r");
    vrfyeq_(lib_rl::_db.line, "ls -x:\"a b\"");
    EditBegin("");
    lib_rl::h_compl_Set2(ctx, OfferMyDir);
    Type("ls \"q\"\x02\x02\x02\t");
    vrfyeq_(lib_rl::_db.edit, "ls \"/public/my dir/\" \"q\"");
    vrfyeq_(lib_rl::_db.point, i32(ch_N(strptr("ls \"/public/my dir/"))));
    Type("o\t");
    vrfyeq_(lib_rl::_db.edit, "ls \"/public/my dir/orders\" \"q\"");
    EditBegin("");
    Type("ls /pub/x\x02\x02\t");
    vrfyeq_(lib_rl::_db.edit, "ls \"/public/my dir//x\"");
    vrfyeq_(lib_rl::_db.point, i32(ch_N(strptr("ls \"/public/my dir/"))));
    lib_rl::_db.h_compl = NULL;
    EditEnd();
}

// TAB completes the word before the cursor.  A unique candidate lands with a blank
// after it.  Several candidates put in what they share, and a second TAB lists them.
void atf_unit::unittest_lib_rl_EditComplete() {
    EditBegin("");
    int ctx = 0;
    lib_rl::h_compl_Set2(ctx, OfferRe);
    Type("r\t");
    vrfyeq_(lib_rl::_db.edit, "re");
    Type("\t");
    vrfyeq_(lib_rl::_db.edit, "re");
    Type("a\t");
    vrfyeq_(lib_rl::_db.edit, "read ");
    lib_rl::_db.h_compl = NULL;
    EditEnd();
}
