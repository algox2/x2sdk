// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2018-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: src_ed (exe) -- Read, query, check and rewrite source files as blocks
// Exceptions: yes
// Header: include/src_ed.h
//

#include "include/algo.h"
#include "include/gen/src_ed_gen.h"
#include "include/gen/src_ed_gen.inl.h"

namespace src_ed { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/src_ed/check.cpp -- Checks that -check runs over the selected files
    //

    // Run the checks -check names, in dev.srccheck order, each over the files holding a selected
    // block (as an action that rewrites a whole file picks its files) whose origin its
    // dev.srccheck.origin takes.  A pattern that names no check is refused, since it would check
    // nothing and pass.
    void Main_Check();

    // -------------------------------------------------------------------
    // cpp/src_ed/edit.cpp -- Implementation of -e
    //

    // Open the selected blocks, or the stubs -createmissing wrote, in the editor: write their
    // locations to temp/src_ed.txt and run errlist on it.
    void Main_EditFunc();

    // True when amc declares CPPSYM, a user function, and no source of its target defines it.
    // Only a target a selected file belongs to, and that ParseTarget read, can say a function is
    // missing; outside the selection a scoped run would report every unread definition.  A
    // function whose cpp name another function shares is never missing, since prototypes are not
    // parsed and which one a definition defines is undecidable.
    bool MissingQ(src_ed::FCppsym &cppsym);

    // Stub every user function amc declares and no source of a selected target (one with a
    // selected block) defines, in the
    // source of its target whose functions share the most leading name words; ties go to the
    // group whose functions all continue with a word the name lacks, then to the most
    // same-affix functions.  Only a hand source takes a stub, whatever -origin says (ParseTarget
    // reads them all).  The stub goes at the end of the file's text, which -write saves.
    void Main_CreateMissing();

    // -------------------------------------------------------------------
    // cpp/src_ed/fileloc.cpp -- Location in file, for each function
    //

    // Remember current file location
    void SaveFileloc(src_ed::FTargsrc &targsrc, int lineno);

    // Get current file location in the form 'filename:lineno: '
    tempstr GetFileloc();

    // Return the location of FUNC as 'filename:lineno: ', LINEOFFSET lines into the function.
    tempstr Location(src_ed::FFunc &func, int lineoffset);

    // -------------------------------------------------------------------
    // cpp/src_ed/hdr.cpp -- Read the file header into shebang, copyright, license, tag and srccomment blocks
    //

    // Return the text of header comment line LINE of GITFILE: what follows the comment string
    // and one space.  Further indentation is text, so a script's usage table keeps its columns.
    strptr CommentText(src_ed::FGitfile &gitfile, strptr line);

    // Return the line comment string of the file at PATH, whose first line is FIRSTLINE: the
    // cmtstring of its extension's dev.ext row, or when that names none, the one its #! line
    // implies, or empty (.json, .md, an unlisted extension with no #! line).
    strptr GetCmtString(strptr path, strptr firstline);

    // Split the header of GITFILE, whose lines are in _db.linebeg, into blocks, and return the
    // number of its first body line, from 0.
    int ParseHeader(src_ed::FGitfile &gitfile);

    // Read the text of each license from conf/<license>.license.txt, and index its lines, which
    // mark a header comment line as license.
    void LoadLicense();

    // True when GITFILE has a selected block, which makes it a file that a check or an action
    // rewriting the whole file acts on.
    bool SelectedQ(src_ed::FGitfile &gitfile);

    // Rewrite the header of each selected file that has a license, its target's or its
    // dev.scriptfile row's (GetHeaderText); with -indent, reindent the rest of the file by its
    // braces.  A file with a license and no comment syntax fails the run and keeps its text,
    // since the whole file would read as header.
    void Main_Hdr();

    // -------------------------------------------------------------------
    // cpp/src_ed/header.cpp -- Find update-hdr sections and fill them with prototypes
    //

    // Return the innermost namespace of the update-hdr section that LINE opens, or empty when it
    // names none (the caller refuses).  The section body stands in the innermost namespace, where
    // the prototypes belong, so the name is the last identifier of the head, in either
    // `namespace a { namespace b {` or `namespace a::b {` form.  Only code is read: block
    // comments, literals and the trailing `//` comment are stepped over.  NHEAD receives the
    // number of namespaces named.
    strptr Nsline_GetNamespace(strptr line, int &nhead);

    // Start the update-hdr section scan of the next file.
    void BeginSectscan();

    // Advance the update-hdr section scan of GITFILE over LINE.  Braces in comments and literals
    // are skipped.  A line opens a section when its namespace and marker tag are code, not
    // comment, raw string or literal; the tag is searched in the trailing `//` (src_ed.SectionOpen).
    // Sections do not nest: a marker inside an open section ends that one above it (cutbefore)
    // and opens its own, so every open one is reported.  NOPEN is the depth where the opening
    // line ends; body lines stay at or above it, and the first line below is the close.  A
    // refusal ends the section on its line and is recorded on GITFILE.
    void ScanSectline(src_ed::FGitfile &gitfile, strptr line);

    // End the update-hdr section scan of GITFILE: a section still open never closed, and a file
    // whose braces do not balance, with no other refusal, is the last refusal.
    void EndSectscan(src_ed::FGitfile &gitfile);

    // Fill each selected update-hdr section with the prototypes of its namespace.  A file with
    // a selected block and a refused section prints its refusals, fails the run and keeps its
    // text; a refused section may form no block (an unnamed one).  The prototypes come from
    // every source of the target that -origin takes, read here when no selection read it.
    void Main_Proto();

    // -------------------------------------------------------------------
    // cpp/src_ed/iffy.cpp -- Check iffy function prototypes
    //

    // Set FUNC.IFFY when the function is iffy; 'ignore:' annotations in its precomment disable checks.
    void ComputeIffy(src_ed::FFunc &func);

    // -------------------------------------------------------------------
    // cpp/src_ed/list.cpp -- Select blocks with -where and print them
    //

    // Collect the global function prototypes of TARGET with namespace NS into OUT.
    void PrintGlobalProtos(src_ed::FTarget &target, strptr ns, strptr srcfilter, cstring &out);

    // Return the text of BLOCK.
    strptr GetBlockText(src_ed::FBlock &block);

    // Fill TUPLE with BLOCK as -where and -field read it (FillBlockTuple).
    void GetBlockTuple(src_ed::FBlock &block, algo::Tuple &tuple);

    // Fill TUPLE with GITFILE as src_ed prints it: its counts cover the blocks that meet every
    // block condition, which this marks counted.
    void GetGitfileTuple(src_ed::FGitfile &gitfile, algo::Tuple &tuple);

    // True when TUPLE meets every -where condition but the block conditions, which pick the
    // blocks a file's counts cover; a field TUPLE lacks reads as empty.
    bool WhereQ(algo::Tuple &tuple);

    // Return the location of BLOCK as <file>:<line>: <first line>, the line of a function being
    // its first line, below its comment.
    tempstr GetBlockLoc(src_ed::FBlock &block);

    // Read GITFILE and mark its blocks that meet -where, and the target the file is a source
    // of.  With -select:gitfile, a block is selected when it is counted (it meets the block
    // conditions) and the tuple of its file, kept in gitfile.tuple for Main_Print, meets the
    // rest of -where.  SetText calls this on the blocks it makes,
    // so an action sees the selection and the tuple of the text an earlier action wrote.
    void SelectGitfileBlocks(src_ed::FGitfile &gitfile);

    // Mark the blocks of every selected file that meet -where (SelectGitfileBlocks).
    void SelectBlocks();

    // Select exactly the dirty blocks: the blocks an action wrote, which -write saved.
    void SelectDirtyBlocks();

    // Print the selected blocks, or with -select:gitfile the selected files: as tuples, as
    // locations (-loc), or as text (-text): the block's text, or with -field the value of each
    // named field, as it is.
    void Main_Print();

    // Read each -where condition into _db.where, and each -field value, a comma-separated list
    // of sql regx, into _db.printfield: for each regx in turn, the fields it matches in tuple
    // order, each field once.  With -select:gitfile, a condition on a field only the block
    // tuple holds is a block condition (FWhere.block).  A condition naming no field, or a regx
    // matching none, is refused, since it would match only empty.  -where and -field reach the fields the key holds, which
    // the default output leaves out.  Note in _db.blockread the block fields read.
    void ReadWhere();

    // -------------------------------------------------------------------
    // cpp/src_ed/main.cpp -- Main file
    //

    // Return LINE without its single-line C++ comment.
    strptr StripComment(strptr line);

    // Return LINE without a leading 'template<...>' parameter list, so the first-paren search
    // for the function name skips parens inside it.  Angle brackets inside parens are ignored.
    strptr StripTemplate(strptr line);

    // Return the first line of FUNC's definition without the open curly, with DFLTVAL(x) as =x
    // and FUNCATTR(x) as x, as headers want it.
    tempstr GetProto(src_ed::FFunc &func);

    // True when LINE has the shape of the first line of a function: it starts in column 0,
    // holds a paren, and is no namespace, enum, struct, preprocessor line, comment, closing
    // brace or declaration.  TRIMMEDLINE is LINE trimmed, without its // comment.  The pattern
    // match runs last, since most lines fail a cheaper test first.
    bool FuncshapeQ(strptr line, strptr trimmedline);

    // True when LINE starts a function: it has the shape (FuncshapeQ) and ends in {.  A first
    // line with the shape and no { is a signature split over lines (check baddecl).
    bool FuncstartQ(strptr line, strptr trimmedline);

    // Return the namespace of the function on FUNCLINE (void *ns::blah(a, b) -> ns), after
    // skipping a leading template parameter list.
    tempstr GetFuncNs(strptr funcline);

    // Return the srcfile filter of the update-hdr tag in NSCOMMENT, the comment a marker line ends
    // in, or `%` when none.  Read it from the tag that opens the section, not a quoted copy
    // earlier in the line (src_ed.SectionOpen).
    tempstr Nsline_GetSrcfile(strptr nscomment);

    // Calculate the affixes that look like generated code.  A function with such an affix gets no
    // generated prototype, so a user function that amc stops generating fails to compile.  Each
    // refused prototype leaves a comment in the include file.
    void CalcGenaffix();
    src_ed::FGenaffix *FindAffix(strptr cppname);

    // Return the origin of GITFILE: extern under extern/, gen under a directory a dev.gendir
    // row names, which a tool writes, and hand for every other file.
    strptr GetOrigin(src_ed::FGitfile &gitfile);

    // Return the license of GITFILE: the license of its target's namespace, or of its
    // dev.scriptfile row, or NULL.
    src_ed::FLicense *GetLicense(src_ed::FGitfile &gitfile);

    // Read the selected files as blocks, select blocks with -where, run the actions the command
    // line names (-createmissing, -hdr, -proto, -check), and save or show what they changed.
    // With -write, the selection becomes the dirty blocks, the blocks the actions wrote, so
    // -write with no action selects none; the selected blocks then print.  An action without
    // -write prints its diff and no blocks.  -e with an action that rewrites files implies
    // -write, so the editor opens what is on disk.  An action that rewrites files runs only
    // when every read succeeded, since a partial index writes wrong prototypes and stubs.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:src_ed

    // -------------------------------------------------------------------
    // cpp/src_ed/nextfile.cpp -- Find next file in target
    //

    // Find and print next/previous file
    void Main_Nextfile();

    // -------------------------------------------------------------------
    // cpp/src_ed/scan.cpp -- Split a file into blocks
    //

    // Return line K of the file being parsed, GITFILE, from 0, without its line end.
    strptr LineText(src_ed::FGitfile &gitfile, int k);

    // Fill _db.linebeg with the offset of each line of TEXT, then the length of TEXT.  A last
    // line with no line end is a line.
    void SplitLines(strptr text);

    // Add a block of type BLOCKTYPE to GITFILE, the file being parsed, holding its lines from
    // FROM up to TO, numbered from 0, and return it, or NULL when the range is empty.
    src_ed::FBlock *AddBlock(src_ed::FGitfile &gitfile, strptr blocktype, int from, int to);

    // True when the functions of GITFILE go into blocks: a .cpp or .inl.h source of a target.
    // The suffix decides, since a basename may hold dots of its own (cpp/<tool>/a.b.cpp).
    bool FuncscanQ(src_ed::FGitfile &gitfile);

    // Read GITFILE, unless an action has rewritten its text, and split it into blocks.  A file
    // that cannot be read fails the run and holds no block.  A file read with no text (an empty
    // file, a symlink, a directory) holds one empty plaintext block, so every readable file
    // holds a block, which -where can select and a check then reaches.
    void ParseGitfile(src_ed::FGitfile &gitfile);

    // Replace the text of GITFILE with TEXT and split it into blocks again, deleting the old
    // blocks and their functions.  A new block is dirty unless an old block of its type and
    // text came unchanged from the file on disk, so a block stays dirty when a second action
    // rewrites the file.  The new blocks of a selected file meet -where again, so the next
    // action acts on what this one wrote.  Text equal to the old changes nothing.
    void SetText(src_ed::FGitfile &gitfile, strptr text);

    // Read every hand source of TARGET, and every source whose origin -origin takes, so that
    // its function index is whole whatever files the command line selected.  The hand sources
    // define the functions amc declares, which -proto lists and -createmissing looks for, so
    // -origin never hides them.
    void ParseTarget(src_ed::FTarget &target);

    // Save each file an action changed with -write; without it, print the change as a unified
    // diff against the file on disk, from a copy under temp/src_ed/.  A failed write fails the
    // run, since a silent one leaves the tree looking up to date, and leaves the file's blocks
    // clean, so -write prints only blocks that reached the disk.
    void SaveGitfiles();
}
