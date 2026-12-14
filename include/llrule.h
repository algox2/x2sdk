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
// Target: llrule (exe) -- Select the agent rulesets of a path or target, print them, and load them into a session
// Exceptions: yes
// Header: include/llrule.h
//

#include "include/gen/llrule_gen.h"
#include "include/gen/llrule_gen.inl.h"

namespace llrule { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/llrule/hook.cpp
    //

    // Read the Claude Code hook event json on stdin into PARSER; refuse text that is no json.
    void ParseEvent(lib_json::FParser &parser);

    // Load the tables of the checkout of the event at ROOT and select the rulesets the event
    // loads: the root's, then those of the file an edit names, every link resolved.  A call
    // whose tool_input names a target selects the rulesets linked to that target, by its exact
    // name, and refuses a name no target has (llrule.nomatch).  A start selects ruleset
    // claudecode and the root's, and any other call selects nothing (see NoeditCallQ).  The checkout is the one -in names, as a harness names its own; with no
    // -in, the one that holds the edited file, else the one that holds the event's
    // directory, else _db.home, the checkout that holds the llrule binary, else the event's
    // directory, so a session that stands outside every checkout gets the rulesets of the
    // hook's own.  An edited file selects by its path in its own checkout (see SelectFile),
    // whichever checkout the tables come from.  _db.home is the checkout of the binary's real path, else
    // of the absolute path it was started by, as settings.json's $CLAUDE_PROJECT_DIR/bin/llrule;
    // a binary that neither places, as one copied out of every checkout, leaves it empty, and
    // then no tool or recipe runs.  The tools and recipes that run come from _db.home alone,
    // never the checkout of the event or of the cwd, and no PATH entry steers them (see SetToolEnv).
    void SelectEvent(lib_json::FNode *root);

    // Open session file PATH into SESSFILE, creating it, and lock it until SESSFILE closes,
    // so the runs of one session's parallel tool calls take turns.  The wait for the lock
    // lasts -lockwait seconds at most, then fails as llrule.lockwait: a holder runs src_ed
    // and a recipe per ruleset it sends, each for up to _db.timeout seconds, so the calls
    // of a batch could queue past Claude Code's hook timeout, which drops their answer
    // unannounced, where a failure reaches the model by name.  Mark each ruleset the file
    // holds as loaded, keep the row of a ruleset the loaded checkout lacks in
    // SESSFILE.other, since an event in another checkout loaded it, with each skill row
    // (llrule.Sessskill, which lltui writes), and add each file whose header comment it
    // holds to sesssrc.
    void OpenSessfile(llrule::FSessfile &sessfile, strptr path);

    // Replace the text of open session file SESSFILE with a row per ruleset loaded, the rows
    // of the rulesets the loaded checkout lacks, as read, then a row per file whose header
    // comment reached the model.  The file is rewritten in place, since a rename would leave
    // a waiting run holding the lock of a file that is gone.
    void WriteSessfile(llrule::FSessfile &sessfile);

    // Answer the Claude Code hook event on stdin: print the hook json, or nothing when the
    // session has every ruleset the event selects.  A call that loads no rules (see
    // NoeditCallQ) passes at once and leaves the session file as it was.  The hook never fails a
    // session: an error reaches the model and the user as a message that names it, and
    // llrule exits 0.
    void RunHook();

    // -------------------------------------------------------------------
    // cpp/llrule/llrule.cpp
    //

    // Return the directory that holds PATH, without a trailing slash: /a/b gives /a, /a gives
    // /, and a bare name gives "".
    tempstr GetParentDir(strptr path);

    // Return the checkout that holds directory DIR: the nearest directory at or above it with
    // data/dev/llruleset.ssim, or FALLBACK when no directory above DIR has one.
    tempstr FindTop(strptr dir, strptr fallback);

    // Return the checkout whose rules -in names, relative to the current directory: the
    // nearest directory at or above -in with data/dev/llruleset.ssim, else the directory that
    // holds -in; "" when -in is empty, so the caller finds the checkout from its own input.
    tempstr GetInTop();

    // Return whether checkout path REL is a file that a generator writes, one below a
    // directory a dev.gendir row names (lib_git::FindGendir).  Nobody edits one by hand, and
    // amc rewrites one per target at a time, so a generated file selects no target.
    bool GeneratedQ(strptr rel);

    // Load the llrule tables of checkout TOP, from TOP/data, then compute the links and the
    // levels.  Set _db.top to TOP.  The load is recursive, so lib_git gets dev.gendir.
    void LoadTables(strptr top);

    // Select ruleset RS: the ordering step adds the rulesets it depends on.
    void SelectRuleset(llrule::FLlruleset &rs);

    // Select the rulesets an edit of checkout path REL loads: those of each prefix, root
    // first, the way an ACL reads from the top: cpp/abt/main.cpp gives /, cpp/, cpp/abt/ and
    // cpp/abt/main.cpp.  A file that no link names, such as a new source file no target lists
    // yet, takes the rulesets every target with a file in its directory links, so a Write of
    // cpp/amc/new.cpp loads amc's before acr_ed -create -srcfile lists it.  With ROOT
    // false, the root's rulesets are left out.
    void SelectPath(strptr rel, bool root);

    // Return PATH relative to checkout TOP, or "" when it lies outside TOP or is TOP.
    tempstr GetRelpath(strptr path, strptr top);

    // Return PATH, relative to directory CWD unless absolute, with every link resolved,
    // whether or not it exists (algo::GetFullPathMissing), so a Write of a new file through
    // .claude/skills reaches .agents/skills, even under directories it creates; a path
    // that a link loop leaves unresolved keeps its name.
    tempstr ResolvePath(strptr path, strptr cwd);

    // Return PATH, relative to directory CWD unless absolute, with . and .. removed and no
    // link resolved: run/<dataset>/x.ssim keeps its name, though run/<dataset> links out of
    // the checkout.
    tempstr GetLexicalPath(strptr path, strptr cwd);

    // Select the rulesets an edit of file PATH, relative to directory CWD, loads (see
    // SelectPath), by its name with every link resolved, and by its name as written: an edit
    // through .claude/skills loads the rulesets of .agents/skills, and an edit under
    // run/<dataset>/, a link to a dataset outside the checkout, those linked to run/<dataset>/.
    // The path is relative to the file's own checkout, _db.srctop, the nearest one that
    // holds it, else _db.top, so a file of one worktree selects by its path the rows of
    // the checkout whose tables loaded.  Set _db.src to the file's checkout path, links
    // resolved, whose header comment the output carries (see GetHeaderComment).
    void SelectFile(strptr path, strptr cwd);

    // Return the key under which the session file records the header comment of the
    // selected file _db.src: its absolute path, so the same checkout path in two worktrees
    // gives two keys.
    tempstr GetSrcKey();

    // Return the header comment of the selected file _db.src, read by src from its checkout:
    // the line "<path>:", then the comment lines, each indented four spaces, a blank line left
    // blank.  A file header holds the rules that govern that one file.  Return "" when no file
    // is selected, its header has no comment, or src_ed fails (a new file, which no dev.gitfile
    // row lists); with SKIPLOADED, also when the session file holds the file.  The src_ed that
    // runs is the one of checkout _db.home; it reads the tables and the file of _db.srctop and
    // writes nothing, so an edit in a foreign checkout runs none of that checkout's code.  The
    // command line quotes the program's path as it quotes the arguments, since a checkout path
    // may hold a blank.
    tempstr GetHeaderComment(bool skiploaded);

    // Prepare the process to run tools, once _db.home is known and before the first
    // RunInTop: set PATH to _db.home's bin and the system directories alone, and move to /,
    // since algo::SysEval finds bash in the current directory before PATH.  So neither the
    // PATH llrule got, whose relative entry such as bin names a directory of whichever
    // checkout the session stands in, nor the directory llrule started in, nor the checkout
    // of the edit chooses a program the hook runs.  Every path llrule reads after this call
    // is absolute.
    void SetToolEnv();

    // Run shell command CMD in checkout TOP, for _db.timeout
    // seconds at most, and return what it prints on stdout, up to 1 MB; its stderr is
    // dropped.  The limit reaches every process CMD starts, so a child that hangs ends, and
    // the hook, which holds the session file's lock, answers in time.  A command that fails
    // or times out returns what it printed, often "", as does a tool missing from the
    // checkout.  Each program that runs, the bash around CMD among them, resolves through the
    // PATH that SetToolEnv set, and GNU timeout runs by its path (algo::GnuTimeoutPath).
    // With no _db.home, a binary that places no checkout of its own, nothing runs and the
    // result is "", since a relative tool path would name the program of checkout TOP.
    tempstr RunInTop(strptr top, strptr cmd);

    // Order the selection into c_want: add the rulesets each selected ruleset depends on,
    // then list them by level, each level in selection order, so a ruleset follows every
    // ruleset it depends on: cpp, openacr, then amc.  With SKIPLOADED, leave out
    // the rulesets the session file holds as loaded.
    void OrderSelection(bool skiploaded);

    // Append ruleset RS to OUT in pc form, the text a session gets: its head (see PutHead),
    // a line `rule <name>: <text>` per rule, a line `recipe <name>: <cmd>  # <comment>` per
    // recipe, the output of the recipes that run for a namespace (see GetRunRecipes) when
    // RUN is set, then its markdown file (see PutRulefile).
    void PutPc(llrule::FLlruleset &rs, bool run, algo::cstring &out);

    // Append the rulesets of c_want to OUT in format F.  f:auto prints the same paragraphs to
    // a terminal and to a pipe, and only bold differs: -force_color, or -color at a terminal.
    void PutWant(command_llrule_f_Enum f, algo::cstring &out);

    // Select rulesets from the command line or, with -event or -hook, from the Claude Code
    // hook event on stdin, and print them.  With -hook, answer the event as its hook (see
    // RunHook).  In pc and auto formats, the header comment of the file -path or the event's
    // edit names follows the rulesets.  With -sess, print only the rulesets and the header
    // comment the session file lacks, and record them in it as loaded.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:llrule
}
