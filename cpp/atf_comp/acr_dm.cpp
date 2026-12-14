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
// Target: atf_comp (exe) -- Component test runner: spawn processes and diff the log against a reference
// Exceptions: yes
// Source: cpp/atf_comp/acr_dm.cpp
//

#include "include/algo.h"
#include "include/atf_comp.h"

void atf_comp::comptest_acr_dm_Conflict() {
    atf_comp::ProcStart("$bindir/acr_dm test/acr_dm/file1.ssim test/acr_dm/file2.ssim test/acr_dm/file4.ssim");
}

// Merge F1 (the base), F2 and F3 with acr_dm and the options OPTS into the log, expecting
// exit code EXIT, then run the rebase, the same files with F2 and F3 swapped.  Drop the
// lines that the SQL regex DROP matches from both (none when DROP is empty), and check
// that the rest match (rebase_same:Y).  Return the merge's output.
static tempstr RebaseSame(strptr opts, strptr f1, strptr f2, strptr f3, int exit, strptr drop) {
    atf_comp::FProc &merge = atf_comp::ProcStart(tempstr() << "$bindir/acr_dm" << opts << " " << f1 << " " << f2 << " " << f3);
    atf_comp::ProcWriteEof(merge);
    tempstr merged(atf_comp::ProcRead(merge, ""));
    atf_comp::ProcWait(merge, exit);
    tempstr rebased(atf_comp::ProcEval(tempstr() << "$bindir/acr_dm" << opts << " " << f1 << " " << f3 << " " << f2, exit));
    bool same = drop == ""
        ? merged == rebased
        : atf_comp::DropMatch(merged, drop) == atf_comp::DropMatch(rebased, drop);
    atf_comp::Check("rebase_same", same ? "Y" : "N");
    return merged;
}

// Merge two files that both add the column leaf and the row daisy, and check that the
// merge settles: file3 deletes dahlia and carnation, which file4 gave only leaf; file4
// deletes lotus, which file3 gave only leaf; and file4 adds lily with leaf.
void atf_comp::comptest_acr_dm_Merge() {
    atf_comp::ProcStart("$bindir/acr_dm test/acr_dm/file1.ssim test/acr_dm/file3.ssim test/acr_dm/file4.ssim");
}

// Merge a file that deletes one row and adds another, rows that say nothing but their key,
// with a file that adds column t to every row, and check that no rename pairs them:
// 1. Merge barerename1, barerename2 and barerename3 with -path naming a file with a space.
//    barerename2 deletes row 2 and adds row 9; barerename3 adds t.
// 2. Check that row 2 goes with t:620, row 9 sits between markers under an
//    acr_dm.missingcolumn note whose remedy quotes the path, and the exit code is 1.
// 3. Run the rebase, the same files with ours and theirs swapped, drop the marker lines
//    from both, and check that the rows match (rebase_same:Y).
void atf_comp::comptest_acr_dm_BareRename() {
    RebaseSame(" -path:'test/acr_dm/bare rename.ssim'", "test/acr_dm/barerename1.ssim", "test/acr_dm/barerename2.ssim", "test/acr_dm/barerename3.ssim", 1, "(<|=|>)%");
}

// Merge a file that renames every row and adds column t to each with a file that adds a
// row, and check that the new row conflicts for lack of the column:
// 1. Merge renameall1, renameall2 and renameall3.  renameall2 renames rows 1 and 2 to 1b
//    and 2b with t, keeping no base row; renameall3 adds row 3 without t.
// 2. Check that 1b and 2b print with t, row 3 sits between markers under an
//    acr_dm.missingcolumn note naming t, and the exit code is 1.
// 3. Run the rebase, the same files with ours and theirs swapped, drop the marker lines
//    from both, and check that the rows match (rebase_same:Y).
void atf_comp::comptest_acr_dm_RenameAll() {
    RebaseSame("", "test/acr_dm/renameall1.ssim", "test/acr_dm/renameall2.ssim", "test/acr_dm/renameall3.ssim", 1, "(<|=|>)%");
}

// Merge two files that each add a column to every row and a row without the other's
// column, and check that each such row conflicts in both slot orders:
// 1. Merge file1, file2 and file3.  file2 adds language to every row it keeps and the
//    row lily without leaf; file3 adds leaf and the row daisy without language.
// 2. Check that lily and daisy sit between markers under an acr_dm.missingcolumn note
//    naming the column each lacks, the other rows merge, and the exit code is 1.
// 3. Run the rebase, the same files with ours and theirs swapped, drop the marker lines
//    from both, and check that the notes and rows match (rebase_same:Y).
void atf_comp::comptest_acr_dm_MissingColumn() {
    RebaseSame("", "test/acr_dm/file1.ssim", "test/acr_dm/file2.ssim", "test/acr_dm/file3.ssim", 1, "(<|=|>)%");
}

void atf_comp::comptest_acr_dm_RenameTuple() {
    atf_comp::ProcStart("$bindir/acr_dm test/acr_dm/renametuple1.ssim test/acr_dm/renametuple2.ssim test/acr_dm/renametuple3.ssim");
}

// Merge a field table in which ours adds ns.Alpha.a0 at the top and theirs appends
// ns.Beta.z at the bottom, and check that each addition stays where its branch made
// it: a0 first, z last.  A row's position within a ctype is part of the record.
void atf_comp::comptest_acr_dm_FieldOrder() {
    atf_comp::ProcStart("$bindir/acr_dm test/acr_dm/fieldorder1.ssim test/acr_dm/fieldorder2.ssim test/acr_dm/fieldorder3.ssim");
}

// Merge 20K rows that two files add in opposite orders, and check that the merge prints
// every row in a conflict, where each row hangs off the one before it:
// 1. Write an empty base file, rows 0 to 19999 in rising order to up.ssim, and the same
//    rows in falling order to down.ssim.
// 2. Merge them under a 256 KB stack, where a printer that recursed once per row would
//    overflow, with exit code 1.  The test runs under no memcheck: valgrind sets the
//    program's stack itself, and its wrap names the program, never a ulimit before it.
// 3. Check that the result holds 20000 acr_dm.moveconflict notes (nconflict:20000).
void atf_comp::comptest_acr_dm_DeepConflict() {
    cstring up;
    cstring down;
    for (int i=0; i<20000; i++) {
        up << "a.b  key:" << i << eol;
        down << "a.b  key:" << (19999-i) << eol;
    }
    StringToFile("", atf_comp::TempPath("empty.ssim"));
    StringToFile(up, atf_comp::TempPath("up.ssim"));
    StringToFile(down, atf_comp::TempPath("down.ssim"));
    tempstr merged = atf_comp::ProcEval("ulimit -s 256 && $bindir/acr_dm $tempdir/empty.ssim $tempdir/up.ssim $tempdir/down.ssim", 1);
    atf_comp::Check("nconflict", tempstr() << atf_comp::CountMatch(merged, "# acr_dm.moveconflict%"));
}

// Merge a 100k-row file that both branches add whole, and check that the merge
// prints every row:
// 1. Write 100k rows to new.ssim, and create an empty empty.ssim.
// 2. Merge with empty.ssim as the base and new.ssim as both ours and theirs.
// 3. Count the lines of the result with awk.
// acr_dm places the run as a unit, so the walk stays one level deep.
void atf_comp::comptest_acr_dm_DeepRun() {
    atf_comp::ProcStart("bash -c '"
                        "seq -f \"a.b  key:%09g\" 0 99999 > $tempdir/new.ssim"
                        "; : > $tempdir/empty.ssim"
                        // awk rather than wc, which pads its count to a column
                        // width on a BSD userland and not on a GNU one
                        "; $bindir/acr_dm $tempdir/empty.ssim $tempdir/new.ssim $tempdir/new.ssim | awk \"END{print NR}\"'");
}

// Merge two branches that each add a run of two fields after ns.C.a, and check that
// the rebase produces the same file:
// 1. Merge symmetry1, symmetry2 and symmetry3 into merge.ssim.
// 2. Run the rebase, the same three files with ours and theirs swapped, into
//    rebase.ssim.
// 3. Print merge.ssim, and check that rebase.ssim matches it (rebase_same:Y).
void atf_comp::comptest_acr_dm_Symmetry() {
    atf_comp::ProcStart("bash -c '"
                        "$bindir/acr_dm test/acr_dm/symmetry1.ssim test/acr_dm/symmetry2.ssim test/acr_dm/symmetry3.ssim > $tempdir/merge.ssim"
                        "; $bindir/acr_dm test/acr_dm/symmetry1.ssim test/acr_dm/symmetry3.ssim test/acr_dm/symmetry2.ssim > $tempdir/rebase.ssim"
                        "; cat $tempdir/merge.ssim"
                        "; cmp -s $tempdir/merge.ssim $tempdir/rebase.ssim && echo rebase_same:Y || echo rebase_same:N'");
}

// Merge a move that upstream made with an append that the branch made, and check
// that both survive and that the rebase produces the same file:
// 1. Merge reorder1, reorder2 and reorder3 into merge.ssim.  Upstream moves
//    ns.Alpha.c to the front of its ctype, and the branch appends ns.Beta.y.
// 2. Run the rebase, the same three files with ours and theirs swapped, into
//    rebase.ssim.
// 3. Print merge.ssim, where c comes first, and check that rebase.ssim matches it
//    (rebase_same:Y).
void atf_comp::comptest_acr_dm_Reorder() {
    atf_comp::ProcStart("bash -c '"
                        "$bindir/acr_dm test/acr_dm/reorder1.ssim test/acr_dm/reorder2.ssim test/acr_dm/reorder3.ssim > $tempdir/merge.ssim"
                        "; $bindir/acr_dm test/acr_dm/reorder1.ssim test/acr_dm/reorder3.ssim test/acr_dm/reorder2.ssim > $tempdir/rebase.ssim"
                        "; cat $tempdir/merge.ssim"
                        "; cmp -s $tempdir/merge.ssim $tempdir/rebase.ssim && echo rebase_same:Y || echo rebase_same:N'");
}

// Move one row to two different places on two branches, and check that the merge
// reports a conflict and that the rebase leaves the row in the same place:
// 1. Merge movecfl1, movecfl2 and movecfl3 into merge.ssim, and print its exit code.
//    One file moves ns.C.b after ns.C.c, and the other moves it after ns.C.d.
// 2. Run the rebase, the same files with ours and theirs swapped, into rebase.ssim.
// 3. Print merge.ssim.
// 4. Strip the marker lines from both results, and check that the rest matches
//    (rebase_same:Y).  The marker labels swap with the files, so the comparison
//    skips them.
void atf_comp::comptest_acr_dm_MoveConflict() {
    atf_comp::ProcStart("bash -c '"
                        "$bindir/acr_dm test/acr_dm/movecfl1.ssim test/acr_dm/movecfl2.ssim test/acr_dm/movecfl3.ssim > $tempdir/merge.ssim"
                        "; echo merge_code:$$?"
                        "; $bindir/acr_dm test/acr_dm/movecfl1.ssim test/acr_dm/movecfl3.ssim test/acr_dm/movecfl2.ssim > $tempdir/rebase.ssim"
                        "; cat $tempdir/merge.ssim"
                        "; grep -v \"^[<>=]\" $tempdir/merge.ssim > $tempdir/merge.rows"
                        "; grep -v \"^[<>=]\" $tempdir/rebase.ssim > $tempdir/rebase.rows"
                        "; cmp -s $tempdir/merge.rows $tempdir/rebase.rows && echo rebase_same:Y || echo rebase_same:N'");
}

// Merge a manifest whose rows carry comment lines, and check that each comment
// merges as its row's own text:
// 1. Merge a manifest where ours changes the checksum above cpp/two.cpp and theirs
//    adds cpp/new.cpp with a checksum of its own.
// 2. Check that both survive with each comment still above its row, and that the
//    last line, which belongs to no row, comes out after every row.
void atf_comp::comptest_acr_dm_Comment() {
    atf_comp::ProcStart("$bindir/acr_dm test/acr_dm/comment1.ssim test/acr_dm/comment2.ssim test/acr_dm/comment3.ssim");
}

// Merge with test/acr_dm/nosuchfile.ssim as the third file, and check that acr_dm
// prints the two files that exist, whole, between markers, and does not write an
// empty result with exit zero.
void atf_comp::comptest_acr_dm_MergeFail() {
    atf_comp::ProcStart("$bindir/acr_dm test/acr_dm/reorder1.ssim test/acr_dm/reorder2.ssim test/acr_dm/nosuchfile.ssim");
}

// Merge a file's tail, the text after its last row, that one file deletes and another
// edits, and check that the tail conflicts in sight:
// 1. Merge tail1, tail2 and tail3.  tail2 deletes the comment line after the last row;
//    tail3 changes it.
// 2. Check that both rows print, the empty and the edited tail sit between markers, and the
//    exit code is 1.
void atf_comp::comptest_acr_dm_TailConflict() {
    atf_comp::ProcStart("$bindir/acr_dm test/acr_dm/tail1.ssim test/acr_dm/tail2.ssim test/acr_dm/tail3.ssim");
}

// Rebase a branch's ssim row over a master that changed the same file, through
// the merge driver bin/gitconfig-setup installs, and check that no rebase loses
// the row:
// 1. In a scratch clone, add row b on master and row d on a branch.
// 2. Rebase the branch with acr_dm on PATH, and check that it ends with every row.
// 3. Rebase it again with no acr_dm on PATH, and check that the driver names the
//    remedy, the rebase stops on the file, and the file still holds b and d.
// 4. Rebase it again with an acr_dm whose merge fails, writing a marker and exiting 2,
//    and check the same.
// 5. Rebase it again with that acr_dm and a bin/abt that builds acr_dm, and check
//    that the driver builds it and the rebase ends with every row.
// 6. Rebase it again in a tree without bin/acr_dm-merge, once with acr_dm on PATH,
//    which merges every row, and once without it, which stops with b and d kept.
// test/acr_dm-nodriver carries the steps.
void atf_comp::comptest_acr_dm_NoDriver() {
    atf_comp::ProcStart("test/acr_dm-nodriver $bindir/acr_dm");
}

// Merge a column that upstream adds to every row with a branch that edits one row, and
// check that every row keeps the column where upstream put it:
// 1. Merge addattr1, addattr2 and addattr3.  addattr2 adds y between x and comment on
//    every row; addattr3 edits row 2's comment.
// 2. Check that rows 1-3 print y between x and comment, as addattr2 does, and row 2
//    with the new comment.
// 3. Run the rebase, the same files with ours and theirs swapped, and check that it
//    prints the same file (rebase_same:Y).
void atf_comp::comptest_acr_dm_AddAttr() {
    RebaseSame("", "test/acr_dm/addattr1.ssim", "test/acr_dm/addattr2.ssim", "test/acr_dm/addattr3.ssim", 0, "");
}

// Merge fields and their attributes that two files add to one row, and check that the
// attributes print in the merged field order, the order acr writes, in both slot orders:
// 1. Merge schemaorder1, schemaorder2 and schemaorder3.  schemaorder2 adds fields
//    jailfsizemb and jailnproc to ns.Topo after dedupmb, and yy to ns.Node after k,
//    with those attributes on every row; schemaorder3 adds jsmaxchild and aa at the
//    same places.
// 2. Run the rebase, the same files with ours and theirs swapped, and check that it
//    prints the same file (rebase_same:Y).
// 3. Check that the attribute names of rows topo:t1 and node:n1 list the merged field
//    rows of ns.Topo and ns.Node in their order (order_same:Y).
void atf_comp::comptest_acr_dm_SchemaOrder() {
    tempstr merged = RebaseSame("", "test/acr_dm/schemaorder1.ssim", "test/acr_dm/schemaorder2.ssim", "test/acr_dm/schemaorder3.ssim", 0, "");
    cstring fields;
    cstring attrs;
    ind_beg(algo::Line_curs,line,merged) {
        algo::Tuple tuple;
        if (!algo::Tuple_ReadStrptrMaybe(tuple,line)) {
        } else if (tuple.head.value == "dmmeta.field") {
            fields << algo::Pathcomp(attr_GetString(tuple,"field"),".RR") << ' ';
        } else if (attr_GetString(tuple,"topo") == "t1" || attr_GetString(tuple,"node") == "n1") {
            ind_beg(algo::Tuple_attrs_curs,attr,tuple) {
                attrs << attr.name << ' ';
            }ind_end;
        }
    }ind_end;
    atf_comp::Check("order_same", fields == attrs ? "Y" : "N");
}

// Merge a column that one file removes from every row with a file that changes its
// value in one row, and check that the row conflicts and the other rows lose it:
// 1. Merge removeattr1, removeattr2 and removeattr3.  removeattr2 removes x;
//    removeattr3 changes x on row 2 and the comment on row 3.
// 2. Check that row 2 sits between markers, rows 1 and 3 have no x, row 3 has the new
//    comment, and the exit code is 1.
void atf_comp::comptest_acr_dm_RemoveAttr() {
    atf_comp::ProcStart("$bindir/acr_dm test/acr_dm/removeattr1.ssim test/acr_dm/removeattr2.ssim test/acr_dm/removeattr3.ssim");
}

// Merge a file that deletes row 2 and renames row 3 to 3.5 with a file that changes
// rows 2 and 3 and deletes row 1, and check that each change to a deleted row
// conflicts:
// 1. Merge deletechange1, deletechange2 and deletechange3.
// 2. Check that rows 2 and 3 sit between markers with an empty ours side, rows 3.5
//    and 4 merge, row 1 is gone, and the exit code is 1.
void atf_comp::comptest_acr_dm_DeleteChange() {
    atf_comp::ProcStart("$bindir/acr_dm test/acr_dm/deletechange1.ssim test/acr_dm/deletechange2.ssim test/acr_dm/deletechange3.ssim");
}

// Merge two files that both add row 2, one after row 1 and one after row 3, each with
// a row of its own after it, and both add row 6 after row 5, one with row 5.5 between,
// and check that only row 2 conflicts and that the rows after it go with it:
// 1. Merge inserttwice1, inserttwice2 and inserttwice3.
// 2. Check that acr_dm.moveconflict names row 2, row 2 sits between markers, rows 2a
//    and 2b follow it in key order, rows 5.5 and 6 merge in that order, and the exit
//    code is 1.
// 3. Run the rebase, the same files with ours and theirs swapped, drop the marker lines
//    from both, and check that the rows and the note match (rebase_same:Y).
void atf_comp::comptest_acr_dm_InsertTwice() {
    RebaseSame("", "test/acr_dm/inserttwice1.ssim", "test/acr_dm/inserttwice2.ssim", "test/acr_dm/inserttwice3.ssim", 1, "(<|=|>)%");
}

// Merge attributes that two files add to rows the base file has, and check that each
// row gets one order whichever slot holds a branch:
// 1. Merge attrorder1, attrorder2 and attrorder3.  Row 1: both add q, one before x and
//    one after it.  Row 2: one adds m after x, the other b.  Row 3: one adds a and c
//    after x, the other b.
// 2. Check that row 1 prints q first, row 2 prints b before m, and row 3 prints a and c
//    before b, and the exit code is 0.
// 3. Run the rebase, the same files with ours and theirs swapped, and check that it
//    prints the same file (rebase_same:Y).
void atf_comp::comptest_acr_dm_AttrOrder() {
    RebaseSame("", "test/acr_dm/attrorder1.ssim", "test/acr_dm/attrorder2.ssim", "test/acr_dm/attrorder3.ssim", 0, "");
}

// Merge a file that deletes row 2 with a file that adds column y to every row, and
// check that the delete stands with no conflict:
// 1. Merge deleteadd1, deleteadd2 and deleteadd3.
// 2. Check that rows 1 and 3 print y where deleteadd3 put it, row 2 is gone, and the
//    exit code is 0.
// 3. Run the rebase, the same files with ours and theirs swapped, and check that it
//    prints the same file (rebase_same:Y).
void atf_comp::comptest_acr_dm_DeleteAdd() {
    RebaseSame("", "test/acr_dm/deleteadd1.ssim", "test/acr_dm/deleteadd2.ssim", "test/acr_dm/deleteadd3.ssim", 0, "");
}

// Merge a file that renames three rows' keys with a file that adds column t to every
// row, and check that the value moves onto a sure rename and conflicts on an unsure one:
// 1. Merge renameadd1, renameadd2 and renameadd3.  renameadd2 renames row 2 to 9, which
//    sorts to the end of the file, and row 4 to 4b in place, both with the same
//    attributes, and row 5 to 5b in place with x changed; renameadd3 adds t.
// 2. Check that 9 prints t:620 and 4b t:640, row 5 sits between markers with t:650 on
//    the renameadd3 side, 5b sits between markers under an acr_dm.missingcolumn note
//    naming t, and the exit code is 1.
// 3. Run the rebase, the same files with ours and theirs swapped, drop the marker lines
//    from both, and check that the rows match (rebase_same:Y).
void atf_comp::comptest_acr_dm_RenameAdd() {
    RebaseSame("", "test/acr_dm/renameadd1.ssim", "test/acr_dm/renameadd2.ssim", "test/acr_dm/renameadd3.ssim", 1, "(<|=|>)%");
}

// Merge a file that moves row 4 to the top with a file that deletes row 2, which the
// move jumped over, and check that both changes stand with no conflict:
// 1. Merge movedelete1, movedelete2 and movedelete3.
// 2. Check that the result is rows 4, 1 and 3, and the exit code is 0.
void atf_comp::comptest_acr_dm_MoveDelete() {
    atf_comp::ProcStart("$bindir/acr_dm test/acr_dm/movedelete1.ssim test/acr_dm/movedelete2.ssim test/acr_dm/movedelete3.ssim");
}
