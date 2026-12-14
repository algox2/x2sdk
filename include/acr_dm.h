// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Target: acr_dm (exe) -- ACR Diff/Merge
// Exceptions: yes
// Header: include/acr_dm.h
//

#include "include/algo.h"
#include "include/gen/acr_dm_gen.h"
#include "include/gen/acr_dm_gen.inl.h"

namespace acr_dm { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/acr_dm/acr_dm.cpp
    //

    // The value file SOURCE gives ATTR, or NULL, the value "absent", when the file shows the
    // attribute's row without it or lacks the row.
    acr_dm::FValue *AttrState(acr_dm::FAttr &attr, int source);

    // Get or create attribute NAME of TUPLE.  Where the attribute prints is decided after
    // loading, by Main_OrderAttr.
    acr_dm::FAttr &zs_attr_GetOrCreate(FTuple &tuple, strptr name);

    // The name of the place after ATTR, the empty string for the start of the row.
    strptr PlaceName(acr_dm::FAttr *attr);

    // Record that file SOURCE showed ATTR at position IDX of its line, after PREV (NULL at the
    // start of the row).  The base file fixes the order of its own attributes.  An attribute
    // the base lacks goes after the attribute before it on the line of a file that added
    // it; when files place it after two different attributes, the place whose name sorts
    // first stands, so the result is the same whichever slot holds a branch.
    void NoteAttrPlace(acr_dm::FAttr &attr, acr_dm::FAttr *prev, int source, int idx);

    // Get or create attribute value
    acr_dm::FValue &zs_value_GetOrCreate(FAttr &attr, strptr val);

    // Record that file SOURCE showed ROW with TEXT above it.  A line naming no row belongs to
    // the row below it and merges as the row's nameless attribute.
    void AttachCmt(acr_dm::FTuple &row, strptr text, int source);

    // Attach ROW under ANCHOR as element SEQ of the run named by RUNKEY; RUNKEY orders two
    // branches that insert at one anchor.  The row enters the anchor's heap later.
    void AnchorTuple(acr_dm::FTuple &row, acr_dm::FTuple &anchor, bool basefile, strptr runkey, int seq);

    // Whether ROW is CAND, or one of the rows CAND hangs off on the way to the root.
    bool AncestorQ(acr_dm::FTuple &row, acr_dm::FTuple &cand);

    // Place ROW after the run at ANCHOR as element SEQ of RUNKEY's run, for file SOURCE.  A move
    // merges like an attribute; conflicts order by row key, and a cycle is refused.
    void MoveTuple(acr_dm::FTuple &row, acr_dm::FTuple &anchor, strptr runkey, int seq, int source);

    // Read each file of the command line, the base file first, and record what it says about
    // each row: the value of each attribute and the attribute it follows (NoteAttrPlace), the
    // text above the row, and the row it follows.  Each keyed line becomes an FDb.line entry
    // naming its file and row, in file order, which the rename and insert tests walk, and a
    // row's first line records its table (FTuple.table).
    // A row whose base sequence number falls below that of the last base row this file kept
    // in place is a row this file moved.  The test is greedy: one row moved up reads as the
    // rows it jumped over moving down, which widens a move conflict a little, and an insert
    // never reads as a move.  A missing file throws.
    void Main_LoadFiles();

    // The row nearest above line IDX, in IDX's file, that file OTHER shows too; the root
    // when no row above it in that file is one OTHER shows.
    acr_dm::FTuple *PrevShown(int idx, int other);

    // For each row that two files add, hang off it the rows that the first file to show it
    // added after it in the same run.  A later file finds the row known, so the rows it adds
    // after it hang off it; the first file read it as one row of a run, and its rows after it
    // stayed in the run.  Hung off the row in both files, the two files' rows after it order
    // by their run keys, and travel with it when it moves (Main_InsertConflict), whichever
    // slot holds which branch.  The rows keep their order as a new run named by the first,
    // up to the next row two files add.
    void Main_ShareRun();

    // Mark a move conflict on each row that two files add at two places.  A row the base file
    // lacks takes its place from the first file that showed it.  Each later file that shows
    // it states a place too, and the two places are one when the nearest row above it that
    // both files show is one row.  Rows that only one of the two files has stay out of the
    // test, so a file that adds rows around the shared one raises no conflict.
    // On a conflict the row hangs alone off the place whose row key sorts first, as
    // MoveTuple decides, so it lands at one place whichever slot holds a branch; a place
    // that hangs off the row itself is refused for the other place, and when both are, the
    // row keeps its first place.  The note names the place the row does not follow.
    // The walk up skips rows only one file has, so each line is passed once per file pair.
    void Main_InsertConflict();

    // Compute the key that orders ATTR within its row: the base file's position of the
    // nearest base attribute up the chain of places, then the name of each added attribute
    // down from it.  A base attribute's added followers sort before the next base attribute,
    // and followers of one attribute sort by name.  A merge of dmmeta.field puts two runs of
    // field rows added after one field row in the order of their first keys, so the merged
    // row prints its attributes in the merged schema's field order (acr_dm.SchemaOrder).
    // LIMIT, the row's attribute count, cuts a
    // cycle of places, which then sorts at the start of the row.
    void SetSortpath(acr_dm::FAttr &attr, int limit);

    // Order the attributes of every row by their sort key (SetSortpath), so a row prints its
    // attributes where the files put them, whatever order the files were read in.
    void Main_OrderAttr();

    // Put every row into the heap of the row it follows, which fixes the printed order.
    // Loading may revise where a row goes, so fill the heaps once after loading, and never
    // take a row back out.
    void Main_LinkTuple();

    // Print list of sources (for dump only)
    void PrintSource(acr_dm::Source &source, cstring &out);

    // Dump
    void Main_Dump();

    // whether an item has been removed in some source
    inline bool RemovedQ(acr_dm::Source source);

    // Decide the one value that ATTR keeps; return false on conflict.  Every file that gives
    // ATTR a value other than the base file's changes it, and every file that changes it must
    // agree; then the change stands, otherwise the files conflict.  Absent is a value: a file
    // that adds the attribute, removes it, or drops its row changes it.  PRINT says whether a
    // value stands and is printed, and VALUE receives it.
    bool MergeAttr(acr_dm::FAttr &attr, bool &print, strptr &value);

    // Print what the caller asked for beside ROW at position POS: `acr.rowid` (rising, for
    // acr's ordering) and `acr_dm.follows` (the anchor).
    void PrintPos(acr_dm::FTuple &row, int pos, cstring &out);

    // print conflict marker
    void PrintConflictMarker(char mark, strptr source_name, cstring &out);

    // Print tuple for given source
    void PrintSourceTuple(FTuple &tuple, int source, int pos, cstring &out);

    // The attribute NAME of TUPLE, or NULL when no file gave the row one.
    acr_dm::FAttr *FindAttr(acr_dm::FTuple &tuple, strptr name);

    // Count, for each file and table, the rows of the table that the file shows
    // (FTablesrc.nrow), and for each attribute the rows the file gives it (FColumn.nrow).
    // The base file counts as file 0.  An attribute that a file gives every row of the table
    // it shows, new rows and renamed rows included, and the base file gives no row, is a
    // column that file added (MissingColumn).
    void Main_FindColumn();

    // The column that new row ROW lacks, or NULL: a file that lacks ROW gave the attribute
    // to every row of ROW's table that it shows, the base file gave it to none, and no file
    // gives ROW the attribute, nor carries it onto ROW from CARRIED, the base row ROW renames
    // (NULL for none).  acr prints every field of a row, so a row without the column is one
    // acr rewrites, and only the schema knows the value it takes.  Of several, the least
    // attribute name.
    acr_dm::FColumn *MissingColumn(acr_dm::FTuple &row, acr_dm::FTuple *carried);

    // Whether file SOURCE gives ROW a nonempty value apart from the key, text above it
    // included.  Rows that say nothing apart from the key share one signature, so a delete and
    // an unrelated add in one file would pair as a rename; such rows take no part in the test.
    bool SaysQ(acr_dm::FTuple &row, int source);

    // The signature of ROW for the rename test of file OWNER, with the values file SOURCE
    // gave it: OWNER, the table and key field, then each attribute SOURCE gives the row, the
    // text above it included, with its value, in name order.  A row OWNER deleted, read from
    // the base file, and a row OWNER added, read from OWNER, with one signature say the same
    // thing apart from the key.
    tempstr RowSig(acr_dm::FTuple &row, int owner, int source);

    // Count new row CAND, which file SOURCE wrote after base row PLACE (the root at the start
    // of the file), against each base row of its table that SOURCE deleted at that place.  A
    // rename that also edits the row and stays in place leaves such a pair, and a change to
    // the old row then may belong to the new one (RenameUnsureQ).
    void MatchAtPlace(acr_dm::FTuple &cand, acr_dm::FTuple &place, int source);

    // Whether signature FSIG pairs a sure rename: one base row its file deleted, one row the
    // file added, and no base row the file kept.
    bool SureSigQ(acr_dm::FSig &fsig);

    // Find the key renames: a base row that a file deleted, where the same file added,
    // anywhere, one row with the same signature (RowSig), and no other base row of that file,
    // deleted or kept, has it.  acr writes a file sorted by key, so a renamed row usually
    // moves.  A signature that several rows share is no sure rename: in a table whose rows say
    // little apart from the key, a delete and an unrelated add would pair.  Each deleted row of
    // such a signature counts as unsure, as does a deleted row with a new row of its table at its
    // place (MatchAtPlace).  A row that says nothing apart from its key (SaysQ) matches none.
    void Main_RenameMatch();

    // Whether base row ROW was renamed: it and one added row share a signature no other row
    // of the deleting file has (Main_RenameMatch).
    bool RenamedQ(acr_dm::FTuple &row);

    // Whether every attribute that a file added to renamed row ROW can go onto the row under
    // the new key: each merges, and the new row holds no other value for it.  Text added
    // above the old row has no attribute to carry it, so it fails the test.
    bool CarryQ(acr_dm::FTuple &row);

    // Whether a value another file added to deleted base row ROW may belong to a row under a
    // new key: the deleting file renamed it, added a differing row of its table at its place,
    // or gave it a signature several rows share, and no matched rename takes the value over.
    // A rename whose added attributes fail CarryQ, as text added above the old row does, is
    // unsure, so the value conflicts and stays.
    bool RenameUnsureQ(acr_dm::FTuple &row);

    // Print into OUT, as Keyval pairs, the attributes that other files added to FROM, the
    // base row that ROW renames, which follow the attribute AFTER of ROW ("" for the start of
    // the row).  An attribute follows the nearest attribute before it in FROM's order that
    // ROW prints too; ROW's own value of an attribute wins.
    void PrintCarried(acr_dm::FTuple &from, acr_dm::FTuple &row, strptr after, cstring &out);

    // The base row whose added attributes go onto ROW under its new key, or NULL: ROW renames
    // it, and every attribute added to it carries (CarryQ).
    acr_dm::FTuple *CarriedFrom(acr_dm::FTuple &row);

    // Print merged TUPLE at position POS into OUT; return false on conflict.  A delete
    // revokes the attributes the row had in the base file.  A value that stands on a deleted
    // row for one of those is a change another file made to it, and the two conflict, as a
    // key rename conflicts with a change to the old key's row.  An attribute the base row
    // lacked, such as a column added to every row, goes with a delete, and with a rename onto
    // the row under the new key (RenamedQ, PrintCarried).  When the deleting file added rows
    // at the deleted row's place and none is a sure rename, such an attribute conflicts.  A
    // move of a deleted row goes with the delete, since the move test cannot tell a moved
    // row from one a move jumped over.  A new row that lacks a column another file added to
    // its table conflicts (MissingColumn).
    bool MergeTuple(FTuple &tuple, int pos, cstring &out);

    // Say in the file why the rows between the markers disagree, when they disagree about
    // where ROW goes.  Two files that place one row differently yield a conflict whose two
    // sides are the same row, identical to the byte.  A reader who cannot see the
    // disagreement resolves it by picking a side at random, so name the two positions
    // above it.
    void PrintMoveConflict(acr_dm::FTuple &row, cstring &out);

    // Say in the file why ROW conflicts, when it lacks a column another file added to its
    // table (MissingColumn): the file that adds the row leaves the column out, and the one
    // that adds the column never sees the row, so neither side of the markers holds the value.
    // The note names the remedy: keep the row, and once the tree's schema holds the field, acr
    // rewrites the table, which gives the row the field's default.  The remedy reads the file
    // at -path, git's %P, and the table under data/ when the driver passes none; command::acr
    // quotes each argument.
    void PrintColumnConflict(acr_dm::FTuple &row, cstring &out);

    // Print ROW, the POS-th row of the result, into OUT: its merged line, or its sides between
    // markers under the notes that say why they disagree.
    void PrintTuple(acr_dm::FTuple &row, int pos, cstring &out);

    // Push the rows that hang off TUPLE onto the walk stack c_walk, whose first TOP slots are in
    // use, so that the first of them in heap order is on top.
    void PushChildren(acr_dm::FTuple &tuple, i64 &top);

    // Print every row that came after TUPLE, each followed by the rows that came after it,
    // into OUT; POS counts the rows printed.  The bheap orders the rows that share an anchor:
    // rows a branch added come before the base file's row there; two runs of different
    // branches order by the key of each run's first row; a run keeps the order its file wrote.
    // So a run prints whole, and the result is the same whichever slot holds a branch.  The
    // walk keeps its own stack (c_walk), since rows that conflict as moves can hang off one
    // another to any depth.
    void PrintSubtree(acr_dm::FTuple &tuple, int &pos, cstring &out);

    // Write OUT where the caller asked for the result: over the ours file when git drives
    // the merge, to stdout otherwise.
    void PrintResult(algo::strptr out);

    // Merge
    void Main_Merge();

    // Print the contents of FNAME, and nothing at all when there is no such file.
    void PrintFileMaybe(algo::strptr fname, cstring &out);

    // Leave a file that says the merge failed, and say why on stderr.  A driver that exits
    // without writing leaves git holding the ours file as handed over, which during a
    // rebase is upstream's content: well-formed, without markers, and missing the branch's
    // rows.  Staging it loses the branch's work, and a resolver that reads "no markers" as
    // "already merged" loses it unseen.  So write both sides whole between markers, which
    // no one mistakes for a merged result, and exit 2, which a caller tells from a conflict's 1.
    void Main_MergeFail(algo::strptr message);

    // Main routine
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:acr_dm
}
