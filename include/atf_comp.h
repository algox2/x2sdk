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
// Header: include/atf_comp.h
//

#include "include/gen/atf_comp_gen.h"
#include "include/gen/atf_comp_gen.inl.h"

namespace atf_comp { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/atf_comp/abt.cpp -- The comptests of abt
    //

    // Print the identity abt stamps into a tree's binaries, from the tree's own
    // dev.gitinfo row and from git, and check where each comes from:
    // 1. Copy data/, and insert into the copy a dev.gitinfo row, as apm -build
    // writes one into a release tree.
    // 2. Run abt -gitinfo -in on the copy.  Check that it prints the row's commit,
    // which outranks git.
    // 3. Run abt -gitinfo on this checkout, whose dev/gitinfo.ssim holds no row.
    // Check that it prints the commit git names as HEAD.
    // The commit date prints in the local timezone, America/New_York in every comptest,
    // and the git row names this checkout's HEAD, so each check records a verdict rather
    // than the line.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_abt_Gitinfo(); // atfdb.comptest:abt.Gitinfo

    // -------------------------------------------------------------------
    // cpp/atf_comp/acr.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_acr_BadInsert(); // atfdb.comptest:acr.BadInsert

    // Feed acr a file with a line the tuple parser rejects, and check that the line
    // fails the run and blocks the -write:
    // 1. Write a three-line file whose second line has an unterminated quote.
    // 2. Insert a record into the file with acr -insert -write.
    // 3. Check that acr reports the bad line with its file:line and exits nonzero.
    // 4. Check that the file still holds every line, the failed one included.
    // void comptest_acr_BadLine(); // atfdb.comptest:acr.BadLine

    // Run acr -version with its stdout closed, and check that acr exits nonzero,
    // because a tool whose output was lost has failed its job.
    // void comptest_acr_OutputLost(); // atfdb.comptest:acr.OutputLost
    // void comptest_acr_BadNs(); // atfdb.comptest:acr.BadNs

    // Insert a dmmeta.cpbuf row whose syntax is Proto3, a misspelling, and check that
    // acr -insert -check rejects the row, names the attribute and lists proto2 and
    // proto3 as the valid values.  The pbsyntax and ctype rows come in through -in, so
    // the valid values do not depend on the live database.
    // void comptest_acr_BadPbufSyntax(); // atfdb.comptest:acr.BadPbufSyntax
    // void comptest_acr_BadPkey(); // atfdb.comptest:acr.BadPkey
    // void comptest_acr_BadReftype(); // atfdb.comptest:acr.BadReftype
    // void comptest_acr_CascDel(); // atfdb.comptest:acr.CascDel
    // void comptest_acr_CascDel2(); // atfdb.comptest:acr.CascDel2
    // void comptest_acr_CascDel3(); // atfdb.comptest:acr.CascDel3
    // void comptest_acr_DelField(); // atfdb.comptest:acr.DelField
    // void comptest_acr_DelRecord(); // atfdb.comptest:acr.DelRecord
    // void comptest_acr_DeleteReinsert(); // atfdb.comptest:acr.DeleteReinsert

    // Point acr's -in at a dataset directory under several modes, and check that acr
    // fails naming the directory whenever it lacks search permission:
    // 1. Make dataset directory d with one ssimfile, a symlink dlink to d, and a
    // symlink dangling to the missing path nowhere.
    // 2. Query through dlink, and check that the query succeeds.
    // 3. Install an EXIT trap that restores the mode of d, and a TERM trap that
    // reaches it.
    // 4. Query d under mode 500 and mode 100, and check that both succeed.
    // 5. Query d under mode 400 and mode 000, and check that each names the directory
    // and exits nonzero.
    // 6. Run acr -check over d under mode 000, and check that it names the directory
    // and exits nonzero.
    // 7. Restore mode 755, query through dangling, and check that it exits nonzero.
    // Every mode set on d withholds write permission, so the traps restore it for the
    // next run's tempdir wipe.  The test assumes an unprivileged runner.
    // void comptest_acr_DsetDirReadDeny(); // atfdb.comptest:acr.DsetDirReadDeny

    // Load a dataset that holds unreadable ssimfiles, and check that every read of one
    // fails the run naming the path and leaves the file and the worktree alone:
    // 1. Make dataset d with one dispsig row, and keep a copy of its ssimfile.
    // 2. Query an empty ssimfile and an absent one, and check that each loads as an
    // empty table and exits 0.
    // 3. Insert a dev.gitfile row with acr -insert -write -g.  Check that the script
    // runs and creates the marker, and that acr exits 1 with acr.git_script.
    // 4. Keep a copy of dev/gitfile.ssim, and chmod 000 it and the dispsig ssimfile.
    // 5. Query dispsig, and check that the query names the path and exits 1.
    // 6. Insert a dispsig row with -insert -write, and check that the run exits 1.
    // 7. Edit dispsig with -e -write, and check that the run exits 1 and the editor
    // never launches.
    // 8. Insert a dev.gitfile row with -g, and check that the run exits 1 and the
    // script never runs.
    // 9. Restore both modes, and check with cmp that both ssimfiles are unchanged.
    // The test assumes an unprivileged runner.
    // void comptest_acr_DsetFileReadDeny(); // atfdb.comptest:acr.DsetFileReadDeny

    // Run acr -e with an editor that changes records in two ssimfiles, and check that
    // acr writes the edit back, reports n_file_mod:2 and exits 0.  The editor is a cp
    // command that replaces the edit buffer with the two edited records.
    // void comptest_acr_EditFileModCount(); // atfdb.comptest:acr.EditFileModCount

    // Run acr -e with a missing -in path, and check that acr skips the editor session
    // and exits nonzero.  The editor is a touch command whose marker file must stay
    // absent.
    // void comptest_acr_EditFileReadFail(); // atfdb.comptest:acr.EditFileReadFail

    // Run acr -e with an editor that inserts a record whose ssimfile write fails, and
    // check that acr reports n_file_mod:0 and exits nonzero.  A file named gendb
    // occupies the path of the gendb directory and blocks the write.
    // void comptest_acr_EditFileWriteFail(); // atfdb.comptest:acr.EditFileWriteFail
    // void comptest_acr_Fields(); // atfdb.comptest:acr.Fields
    // void comptest_acr_FieldsComma(); // atfdb.comptest:acr.FieldsComma

    // Insert two records that land in two ssimfiles with acr -insert -write, and check
    // that the report's n_file_mod counts both files.
    // void comptest_acr_FileModCount(); // atfdb.comptest:acr.FileModCount

    // Run acr with an -in path that names neither a file nor a dataset directory, and
    // check that acr fails naming the path.
    // void comptest_acr_FileReadFail(); // atfdb.comptest:acr.FileReadFail

    // Run acr with an -in file of mode 000, and check that acr fails naming the path.
    // The test leaves the file behind without a restore trap, because the tempdir wipe
    // unlinks it with write permission on its directory only.  The test assumes an
    // unprivileged runner.
    // void comptest_acr_FileReadDeny(); // atfdb.comptest:acr.FileReadDeny

    // Insert a dispsig row and a dev.gitfile row with acr -insert -write -g into a
    // dataset whose ssimfile writes fail.  Check that acr names both paths, exits 2
    // and prints the git script for -g in place of running it.
    // The checked-in fixture holds a file named gendb and another named dev where each
    // ssimfile's parent directory would go, so the writes fail.  Running the script
    // while the row is off disk would move the worktree away from the database.
    // void comptest_acr_FileWriteFail(); // atfdb.comptest:acr.FileWriteFail
    // void comptest_acr_GitTrigger1(); // atfdb.comptest:acr.GitTrigger1

    // Rename a dev.gitfile row into a directory that is still missing, and check that
    // acr -g moves the file there:
    // 1. Make a git repository in the tempdir, and stage a/x.txt in it.
    // 2. Make a dataset whose one dev.gitfile row names a/x.txt.
    // 3. Rename the row to b/c/x.txt with acr -rename -write -g.
    // 4. Check that acr exits 0, that b/c/x.txt holds the file, and that the row
    // names b/c/x.txt.
    // void comptest_acr_GitRenameNewDir(); // atfdb.comptest:acr.GitRenameNewDir
    // void comptest_acr_Insert(); // atfdb.comptest:acr.Insert
    // void comptest_acr_InsertDelete(); // atfdb.comptest:acr.InsertDelete
    // void comptest_acr_Merge(); // atfdb.comptest:acr.Merge
    // void comptest_acr_Meta1(); // atfdb.comptest:acr.Meta1

    // Run acr -meta over a dataset given by -in, and check that it answers from the
    // directory that -schema names:
    // 1. Make dataset d with one dev.license row, and query license:% over it.
    // 2. Query license:% with -meta, and check that the ctype dev.License and its
    // fields print as they do against the tree.
    // 3. Query % with -meta, and check that 2 lines name the ctype dev.License and 3
    // name dmmeta.Ctype.
    // 4. Copy the schema's dmmeta, and run -meta -write with -schema naming the copy.
    // 5. Check that the run reports n_file_mod:0, that the dataset keeps its one file,
    // and that the copy stays identical to the original.
    // The test strips the padding from the counts, which BSD wc adds and GNU wc omits.
    // void comptest_acr_MetaDset(); // atfdb.comptest:acr.MetaDset
    // void comptest_acr_Meta2(); // atfdb.comptest:acr.Meta2
    // void comptest_acr_Meta3(); // atfdb.comptest:acr.Meta3
    // void comptest_acr_NullTrunc(); // atfdb.comptest:acr.NullTrunc
    // void comptest_acr_QueryCtype(); // atfdb.comptest:acr.QueryCtype

    // Print a table whose rows refer to rows of the same table, and check that it
    // prints before every table that refers to it:
    // 1. Copy dmmeta, and add dsmp.node, whose row names its parent node, and
    // dsmp.grant, whose row names a node, with acr -insert -write.
    // 2. Feed acr one grant and three nodes, dependents first, and print them all.
    // 3. Check that the nodes print first, sorted by key with a parent before its
    // children, and that the grant prints after them.
    // void comptest_acr_SelfRefOrder(); // atfdb.comptest:acr.SelfRefOrder
    // void comptest_acr_RenameCollision(); // atfdb.comptest:acr.RenameCollision
    // void comptest_acr_RenameField(); // atfdb.comptest:acr.RenameField
    // void comptest_acr_RenameRecord(); // atfdb.comptest:acr.RenameRecord
    // void comptest_acr_Replace(); // atfdb.comptest:acr.Replace
    // void comptest_acr_Select(); // atfdb.comptest:acr.Select
    // void comptest_acr_SelectInProcSubst(); // atfdb.comptest:acr.SelectInProcSubst
    // void comptest_acr_SelectStdin(); // atfdb.comptest:acr.SelectStdin
    // void comptest_acr_SelectTree(); // atfdb.comptest:acr.SelectTree
    // void comptest_acr_TooManyArgs(); // atfdb.comptest:acr.TooManyArgs
    // void comptest_acr_Trunc(); // atfdb.comptest:acr.Trunc

    // Run acr % -write over a file that holds a blank line, a comment line and a tuple
    // of an unknown ctype.  Check that acr reports the unknown tuple, exits nonzero
    // and leaves the file as it was, and that the other lines draw no report.
    // void comptest_acr_UnknownCtype(); // atfdb.comptest:acr.UnknownCtype
    // void comptest_acr_UpdateBad(); // atfdb.comptest:acr.UpdateBad
    // void comptest_acr_UpdateGood(); // atfdb.comptest:acr.UpdateGood
    // void comptest_acr_Where(); // atfdb.comptest:acr.Where

    // Insert a citest row that leaves out its cijob under acr -insert -check, and
    // check that the row passes at its default cijob:normalize.
    // void comptest_acr_CheckDflt(); // atfdb.comptest:acr.CheckDflt

    // Write a row that holds an attribute its ctype does not declare.
    // 1. Write a one-row file whose row has the attribute bogus, with acr -write.
    // 2. Check that acr prints nothing about the attribute and exits 0.
    // 3. Check that the file no longer holds the attribute.
    // void comptest_acr_DropAttr(); // atfdb.comptest:acr.DropAttr

    // Insert a row that names acr.rowid twice, as acr_dm -rowid prints a row read with -rowid.
    // 1. Write an unsorted file with rows A and C.
    // 2. Insert row B with acr.rowid:0.5, then acr.rowid:9, with acr -insert -write.
    // 3. Check that acr reports no acr.attr_drop and exits 0.
    // 4. Check that the file holds A, B, C: the first rowid placed B.
    // void comptest_acr_RowidRepeat(); // atfdb.comptest:acr.RowidRepeat

    // -------------------------------------------------------------------
    // cpp/atf_comp/acr_compl.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_acr_compl_A01a(); // atfdb.comptest:acr_compl.A01a
    // void comptest_acr_compl_A01b(); // atfdb.comptest:acr_compl.A01b
    // void comptest_acr_compl_A01c(); // atfdb.comptest:acr_compl.A01c
    // void comptest_acr_compl_A02a(); // atfdb.comptest:acr_compl.A02a
    // void comptest_acr_compl_A02b(); // atfdb.comptest:acr_compl.A02b
    // void comptest_acr_compl_A02c(); // atfdb.comptest:acr_compl.A02c
    // void comptest_acr_compl_A03a(); // atfdb.comptest:acr_compl.A03a
    // void comptest_acr_compl_A03b(); // atfdb.comptest:acr_compl.A03b
    // void comptest_acr_compl_A03c(); // atfdb.comptest:acr_compl.A03c
    // void comptest_acr_compl_A04a(); // atfdb.comptest:acr_compl.A04a
    // void comptest_acr_compl_A04b(); // atfdb.comptest:acr_compl.A04b
    // void comptest_acr_compl_A04c(); // atfdb.comptest:acr_compl.A04c
    // void comptest_acr_compl_A05a(); // atfdb.comptest:acr_compl.A05a
    // void comptest_acr_compl_A05b(); // atfdb.comptest:acr_compl.A05b
    // void comptest_acr_compl_A05c(); // atfdb.comptest:acr_compl.A05c
    // void comptest_acr_compl_A06a(); // atfdb.comptest:acr_compl.A06a
    // void comptest_acr_compl_A06b(); // atfdb.comptest:acr_compl.A06b
    // void comptest_acr_compl_A06c(); // atfdb.comptest:acr_compl.A06c
    // void comptest_acr_compl_A07a(); // atfdb.comptest:acr_compl.A07a
    // void comptest_acr_compl_A07b(); // atfdb.comptest:acr_compl.A07b
    // void comptest_acr_compl_A07c(); // atfdb.comptest:acr_compl.A07c
    // void comptest_acr_compl_Acr01(); // atfdb.comptest:acr_compl.Acr01
    // void comptest_acr_compl_Acr02(); // atfdb.comptest:acr_compl.Acr02
    // void comptest_acr_compl_Acr03(); // atfdb.comptest:acr_compl.Acr03
    // void comptest_acr_compl_Acr04(); // atfdb.comptest:acr_compl.Acr04
    // void comptest_acr_compl_Acr05(); // atfdb.comptest:acr_compl.Acr05
    // void comptest_acr_compl_Acr06(); // atfdb.comptest:acr_compl.Acr06
    // void comptest_acr_compl_Acr07(); // atfdb.comptest:acr_compl.Acr07
    // void comptest_acr_compl_Acr08(); // atfdb.comptest:acr_compl.Acr08
    // void comptest_acr_compl_Acr09(); // atfdb.comptest:acr_compl.Acr09
    // void comptest_acr_compl_Acr10(); // atfdb.comptest:acr_compl.Acr10
    // void comptest_acr_compl_Acr11(); // atfdb.comptest:acr_compl.Acr11
    // void comptest_acr_compl_Acr12(); // atfdb.comptest:acr_compl.Acr12
    // void comptest_acr_compl_Acr13(); // atfdb.comptest:acr_compl.Acr13
    // void comptest_acr_compl_BadExe(); // atfdb.comptest:acr_compl.BadExe
    // void comptest_acr_compl_BadOpt(); // atfdb.comptest:acr_compl.BadOpt
    // void comptest_acr_compl_BadOptColon(); // atfdb.comptest:acr_compl.BadOptColon
    // void comptest_acr_compl_BadOptColonSpace(); // atfdb.comptest:acr_compl.BadOptColonSpace
    // void comptest_acr_compl_BadOptSpace(); // atfdb.comptest:acr_compl.BadOptSpace
    // void comptest_acr_compl_Bare(); // atfdb.comptest:acr_compl.Bare
    // void comptest_acr_compl_DblColon(); // atfdb.comptest:acr_compl.DblColon
    // void comptest_acr_compl_DblColonList(); // atfdb.comptest:acr_compl.DblColonList
    // void comptest_acr_compl_DblSpace(); // atfdb.comptest:acr_compl.DblSpace
    // void comptest_acr_compl_DblSpaceList(); // atfdb.comptest:acr_compl.DblSpaceList
    // void comptest_acr_compl_EnumCtypeColon(); // atfdb.comptest:acr_compl.EnumCtypeColon
    // void comptest_acr_compl_EnumCtypeColonList(); // atfdb.comptest:acr_compl.EnumCtypeColonList
    // void comptest_acr_compl_EnumCtypeSpace(); // atfdb.comptest:acr_compl.EnumCtypeSpace
    // void comptest_acr_compl_EnumCtypeSpaceList(); // atfdb.comptest:acr_compl.EnumCtypeSpaceList
    // void comptest_acr_compl_EnumFieldColon(); // atfdb.comptest:acr_compl.EnumFieldColon
    // void comptest_acr_compl_EnumFieldColonList(); // atfdb.comptest:acr_compl.EnumFieldColonList
    // void comptest_acr_compl_EnumFieldSpace(); // atfdb.comptest:acr_compl.EnumFieldSpace
    // void comptest_acr_compl_EnumFieldSpaceList(); // atfdb.comptest:acr_compl.EnumFieldSpaceList
    // void comptest_acr_compl_FlagColon(); // atfdb.comptest:acr_compl.FlagColon
    // void comptest_acr_compl_FlagColonList(); // atfdb.comptest:acr_compl.FlagColonList
    // void comptest_acr_compl_FlagSpace(); // atfdb.comptest:acr_compl.FlagSpace
    // void comptest_acr_compl_FlagSpaceList(); // atfdb.comptest:acr_compl.FlagSpaceList
    // void comptest_acr_compl_Install(); // atfdb.comptest:acr_compl.Install
    // void comptest_acr_compl_NumColon(); // atfdb.comptest:acr_compl.NumColon
    // void comptest_acr_compl_NumColonList(); // atfdb.comptest:acr_compl.NumColonList
    // void comptest_acr_compl_NumSpace(); // atfdb.comptest:acr_compl.NumSpace
    // void comptest_acr_compl_NumSpaceList(); // atfdb.comptest:acr_compl.NumSpaceList
    // void comptest_acr_compl_OptCumul(); // atfdb.comptest:acr_compl.OptCumul
    // void comptest_acr_compl_OptCumulAlias(); // atfdb.comptest:acr_compl.OptCumulAlias
    // void comptest_acr_compl_OptD(); // atfdb.comptest:acr_compl.OptD
    // void comptest_acr_compl_OptDList(); // atfdb.comptest:acr_compl.OptDList
    // void comptest_acr_compl_OptH(); // atfdb.comptest:acr_compl.OptH
    // void comptest_acr_compl_OptHList(); // atfdb.comptest:acr_compl.OptHList
    // void comptest_acr_compl_OptNonCumul(); // atfdb.comptest:acr_compl.OptNonCumul
    // void comptest_acr_compl_OptNonCumulAlias(); // atfdb.comptest:acr_compl.OptNonCumulAlias
    // void comptest_acr_compl_OptPkeyColon(); // atfdb.comptest:acr_compl.OptPkeyColon
    // void comptest_acr_compl_OptPkeyColonFull(); // atfdb.comptest:acr_compl.OptPkeyColonFull
    // void comptest_acr_compl_OptPkeyColonFullList(); // atfdb.comptest:acr_compl.OptPkeyColonFullList
    // void comptest_acr_compl_OptPkeyColonList(); // atfdb.comptest:acr_compl.OptPkeyColonList
    // void comptest_acr_compl_OptPkeyColonPrefix(); // atfdb.comptest:acr_compl.OptPkeyColonPrefix
    // void comptest_acr_compl_OptPkeyColonPrefixList(); // atfdb.comptest:acr_compl.OptPkeyColonPrefixList
    // void comptest_acr_compl_OptPkeyColonSubstr(); // atfdb.comptest:acr_compl.OptPkeyColonSubstr
    // void comptest_acr_compl_OptPkeyColonSubstrList(); // atfdb.comptest:acr_compl.OptPkeyColonSubstrList
    // void comptest_acr_compl_OptPkeySpace(); // atfdb.comptest:acr_compl.OptPkeySpace
    // void comptest_acr_compl_OptPkeySpaceFull(); // atfdb.comptest:acr_compl.OptPkeySpaceFull
    // void comptest_acr_compl_OptPkeySpaceFullList(); // atfdb.comptest:acr_compl.OptPkeySpaceFullList
    // void comptest_acr_compl_OptPkeySpaceList(); // atfdb.comptest:acr_compl.OptPkeySpaceList
    // void comptest_acr_compl_OptPkeySpacePrefix(); // atfdb.comptest:acr_compl.OptPkeySpacePrefix
    // void comptest_acr_compl_OptPkeySpacePrefixList(); // atfdb.comptest:acr_compl.OptPkeySpacePrefixList
    // void comptest_acr_compl_OptPkeySpaceSubstr(); // atfdb.comptest:acr_compl.OptPkeySpaceSubstr
    // void comptest_acr_compl_OptPkeySpaceSubstrList(); // atfdb.comptest:acr_compl.OptPkeySpaceSubstrList
    // void comptest_acr_compl_OptRegxColon(); // atfdb.comptest:acr_compl.OptRegxColon
    // void comptest_acr_compl_OptRegxColonFull(); // atfdb.comptest:acr_compl.OptRegxColonFull
    // void comptest_acr_compl_OptRegxColonFullList(); // atfdb.comptest:acr_compl.OptRegxColonFullList
    // void comptest_acr_compl_OptRegxColonList(); // atfdb.comptest:acr_compl.OptRegxColonList
    // void comptest_acr_compl_OptRegxColonPrefix(); // atfdb.comptest:acr_compl.OptRegxColonPrefix
    // void comptest_acr_compl_OptRegxColonPrefixList(); // atfdb.comptest:acr_compl.OptRegxColonPrefixList
    // void comptest_acr_compl_OptRegxColonSubstr(); // atfdb.comptest:acr_compl.OptRegxColonSubstr
    // void comptest_acr_compl_OptRegxColonSubstrList(); // atfdb.comptest:acr_compl.OptRegxColonSubstrList
    // void comptest_acr_compl_OptRegxSpace(); // atfdb.comptest:acr_compl.OptRegxSpace
    // void comptest_acr_compl_OptRegxSpaceFull(); // atfdb.comptest:acr_compl.OptRegxSpaceFull
    // void comptest_acr_compl_OptRegxSpaceFullList(); // atfdb.comptest:acr_compl.OptRegxSpaceFullList
    // void comptest_acr_compl_OptRegxSpaceList(); // atfdb.comptest:acr_compl.OptRegxSpaceList
    // void comptest_acr_compl_OptRegxSpacePrefix(); // atfdb.comptest:acr_compl.OptRegxSpacePrefix
    // void comptest_acr_compl_OptRegxSpacePrefixList(); // atfdb.comptest:acr_compl.OptRegxSpacePrefixList
    // void comptest_acr_compl_OptRegxSpaceSubstr(); // atfdb.comptest:acr_compl.OptRegxSpaceSubstr
    // void comptest_acr_compl_OptRegxSpaceSubstrList(); // atfdb.comptest:acr_compl.OptRegxSpaceSubstrList
    // void comptest_acr_compl_OptSig(); // atfdb.comptest:acr_compl.OptSig
    // void comptest_acr_compl_OptSigList(); // atfdb.comptest:acr_compl.OptSigList
    // void comptest_acr_compl_OptV(); // atfdb.comptest:acr_compl.OptV
    // void comptest_acr_compl_OptVList(); // atfdb.comptest:acr_compl.OptVList
    // void comptest_acr_compl_R01a(); // atfdb.comptest:acr_compl.R01a
    // void comptest_acr_compl_R01b(); // atfdb.comptest:acr_compl.R01b
    // void comptest_acr_compl_R01c(); // atfdb.comptest:acr_compl.R01c
    // void comptest_acr_compl_R01d(); // atfdb.comptest:acr_compl.R01d
    // void comptest_acr_compl_R02a(); // atfdb.comptest:acr_compl.R02a
    // void comptest_acr_compl_R02b(); // atfdb.comptest:acr_compl.R02b
    // void comptest_acr_compl_R02c(); // atfdb.comptest:acr_compl.R02c
    // void comptest_acr_compl_R02d(); // atfdb.comptest:acr_compl.R02d
    // void comptest_acr_compl_StrColon(); // atfdb.comptest:acr_compl.StrColon
    // void comptest_acr_compl_StrColonList(); // atfdb.comptest:acr_compl.StrColonList
    // void comptest_acr_compl_StrSpace(); // atfdb.comptest:acr_compl.StrSpace
    // void comptest_acr_compl_StrSpaceList(); // atfdb.comptest:acr_compl.StrSpaceList
    // void comptest_acr_compl_T01(); // atfdb.comptest:acr_compl.T01
    // void comptest_acr_compl_T02(); // atfdb.comptest:acr_compl.T02
    // void comptest_acr_compl_T03(); // atfdb.comptest:acr_compl.T03
    // void comptest_acr_compl_T04(); // atfdb.comptest:acr_compl.T04
    // void comptest_acr_compl_T05(); // atfdb.comptest:acr_compl.T05
    // void comptest_acr_compl_T06(); // atfdb.comptest:acr_compl.T06
    // void comptest_acr_compl_T07(); // atfdb.comptest:acr_compl.T07
    // void comptest_acr_compl_T08(); // atfdb.comptest:acr_compl.T08
    // void comptest_acr_compl_T09(); // atfdb.comptest:acr_compl.T09
    // void comptest_acr_compl_T10(); // atfdb.comptest:acr_compl.T10

    // Validate `atf_cmdline -str:hello`, a command line with a named option, with
    // acr_compl -check, and check that it passes with exit 0.
    // void comptest_acr_compl_CheckValid(); // atfdb.comptest:acr_compl.CheckValid

    // Validate `atf_cmdline -blah` with acr_compl -check, and check that it reports the
    // unknown option and exits 1.
    // void comptest_acr_compl_CheckUnknownOpt(); // atfdb.comptest:acr_compl.CheckUnknownOpt

    // Validate `nonexistent_tool -x` with acr_compl -check, and check that it reports
    // the unknown command and exits 1.
    // void comptest_acr_compl_CheckUnknownCmd(); // atfdb.comptest:acr_compl.CheckUnknownCmd

    // Pipe three acr_compl.checkreq rows into acr_compl -check_batch: a valid line, an
    // unknown command and an unknown option.  Check that the batch prints one
    // acr_compl.checkerr per failing line, stays silent on the valid line, and exits
    // nonzero.
    // void comptest_acr_compl_CheckBatch(); // atfdb.comptest:acr_compl.CheckBatch

    // Validate in batch a line whose -- ends its named options, then a line with an
    // unknown option, and check that the batch reports the second line alone:
    // 1. Validate `gcache -- g++ -c x.cpp`, and check that g++ and -c pass as
    // positional values.
    // 2. Validate `acr -nosuchflag`, and check that the batch still reports its
    // unknown option.
    // Every word after -- is a positional value of its line.  The batch parses each
    // line from scratch, because an anon flag left set from the previous line would
    // route every later word down the positional branch and skip the unknown-option
    // check.
    // void comptest_acr_compl_CheckBatchAnon(); // atfdb.comptest:acr_compl.CheckBatchAnon

    // Feed acr_compl -check_batch request rows it fails to parse among valid ones, and
    // check that the batch reports each one and fails the run:
    // 1. Send a request with an unknown option, and check that the batch reports it.
    // 2. Send a request with the unknown attr zzz, as a version-skewed producer would,
    // and a line that is no checkreq tuple at all.  Check that the batch reports
    // each as acr_compl.badreq.
    // 3. Send an empty line, and check that the batch reads it as no request and no
    // error.
    // void comptest_acr_compl_CheckBatchBadReq(); // atfdb.comptest:acr_compl.CheckBatchBadReq

    // Validate in batch consecutive lines naming different commands, and check that
    // acr_compl checks each line against its own command's options:
    // 1. Validate the bare command amc twice, and check that both pass.
    // 2. Validate `acr -write`, and check that it passes.
    // 3. Validate `amc -write x`, and check that -write is an unknown option of amc.
    // void comptest_acr_compl_CheckBatchCmd(); // atfdb.comptest:acr_compl.CheckBatchCmd

    // Export COMP_LINE, COMP_POINT and COMP_TYPE, run acr_compl -check_batch with a
    // valid and an invalid request, and check that the batch reports the invalid one
    // and exits 1.  The command line decides what runs, not an inherited COMP_LINE.
    // void comptest_acr_compl_CheckBatchCompLine(); // atfdb.comptest:acr_compl.CheckBatchCompLine

    // Run acr_compl -check_batch with -schema:- and -data:-, and check that acr_compl
    // rejects the combination, because requests and ssim tuples would both read fd 0.
    // void comptest_acr_compl_CheckBatchSchemaStdin(); // atfdb.comptest:acr_compl.CheckBatchSchemaStdin

    // Run acr_compl -check_batch with -install, and check that acr_compl rejects the
    // combination, so the response stream carries responses alone.
    // void comptest_acr_compl_CheckBatchInstall(); // atfdb.comptest:acr_compl.CheckBatchInstall

    // Run acr_compl -check_batch with -check and a line, and check that acr_compl
    // rejects the combination, because only one validation mode runs.
    // void comptest_acr_compl_CheckBatchCheck(); // atfdb.comptest:acr_compl.CheckBatchCheck

    // Validate `acr % -t`, a command line with a boolean flag, with acr_compl -check,
    // and check that it passes with exit 0.
    // void comptest_acr_compl_CheckValidFlag(); // atfdb.comptest:acr_compl.CheckValidFlag

    // Validate `acr %`, a command line with an anonymous arg, with acr_compl -check, and
    // check that it passes with exit 0.
    // void comptest_acr_compl_CheckValidAnon(); // atfdb.comptest:acr_compl.CheckValidAnon

    // Validate `atf_cmdline -str:hello -num:5 -dbl:1.0 -flag`, a command line with
    // several options, with acr_compl -check, and check that it passes with exit 0.
    // void comptest_acr_compl_CheckMultiOpt(); // atfdb.comptest:acr_compl.CheckMultiOpt

    // Complete -dvariety: without -create, the trigger flag that its dmmeta.finsertwhen
    // row names, and check that the composite Pkey flag falls through to the lookup of
    // existing pkeys.
    // void comptest_acr_compl_InsertWhenLookup(); // atfdb.comptest:acr_compl.InsertWhenLookup

    // Complete -dvariety: with the trigger flag -create and an empty value, and check
    // that insert mode offers the LEFT component values (flowers), each suffixed with
    // the / separator.
    // void comptest_acr_compl_InsertWhenLeft(); // atfdb.comptest:acr_compl.InsertWhenLeft

    // Complete -dvariety:rose/, a value that holds the separator, with the trigger flag
    // -create.  Check that insert mode offers the RIGHT component values (fruits), with
    // the typed left half as a prefix.
    // void comptest_acr_compl_InsertWhenRight(); // atfdb.comptest:acr_compl.InsertWhenRight

    // Complete -dvariety:tu, a partly typed left component, with the trigger flag
    // -create, and check that insert mode filters the flowers by the typed prefix.
    // void comptest_acr_compl_InsertWhenLeftPrefix(); // atfdb.comptest:acr_compl.InsertWhenLeftPrefix

    // Make directories rose, rosemary and 1511-userproc-pidns and the file roseleaf
    // under bed/, and complete -dflower:ro.  Check that acr_compl offers rose, which
    // is both a flower row and a directory, once.
    // void comptest_acr_compl_DirPrefix(); // atfdb.comptest:acr_compl.DirPrefix

    // Make directories rose, 1511-userproc-pidns and the hidden .pidns under bed/, and
    // complete -dflower:pid%ns.  Check that the SQL pattern completes the directory it
    // matches in the middle, and that the hidden directory stays out.
    // void comptest_acr_compl_DirSubstr(); // atfdb.comptest:acr_compl.DirSubstr

    // Complete -dflower:ro in a tempdir that lacks the directory bed/, and check that
    // the field completes from its table's keys alone.
    // void comptest_acr_compl_DirMissing(); // atfdb.comptest:acr_compl.DirMissing

    // Validate in batch two lines whose lone - names stdin as a positional value, as the
    // generated argv parser reads it:
    // 1. Validate `sv2ssim - -ctype:dmmeta.Ns`, and check that it passes.
    // 2. Validate `sv2ssim - -nosuchflag`, and check that the batch reports the option.
    // void comptest_acr_compl_CheckBatchDash(); // atfdb.comptest:acr_compl.CheckBatchDash

    // -------------------------------------------------------------------
    // cpp/atf_comp/acr_dm.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_acr_dm_Conflict(); // atfdb.comptest:acr_dm.Conflict

    // Merge two files that both add the column leaf and the row daisy, and check that the
    // merge settles: file3 deletes dahlia and carnation, which file4 gave only leaf; file4
    // deletes lotus, which file3 gave only leaf; and file4 adds lily with leaf.
    // void comptest_acr_dm_Merge(); // atfdb.comptest:acr_dm.Merge

    // Merge a file that deletes one row and adds another, rows that say nothing but their key,
    // with a file that adds column t to every row, and check that no rename pairs them:
    // 1. Merge barerename1, barerename2 and barerename3 with -path naming a file with a space.
    // barerename2 deletes row 2 and adds row 9; barerename3 adds t.
    // 2. Check that row 2 goes with t:620, row 9 sits between markers under an
    // acr_dm.missingcolumn note whose remedy quotes the path, and the exit code is 1.
    // 3. Run the rebase, the same files with ours and theirs swapped, drop the marker lines
    // from both, and check that the rows match (rebase_same:Y).
    // void comptest_acr_dm_BareRename(); // atfdb.comptest:acr_dm.BareRename

    // Merge a file that renames every row and adds column t to each with a file that adds a
    // row, and check that the new row conflicts for lack of the column:
    // 1. Merge renameall1, renameall2 and renameall3.  renameall2 renames rows 1 and 2 to 1b
    // and 2b with t, keeping no base row; renameall3 adds row 3 without t.
    // 2. Check that 1b and 2b print with t, row 3 sits between markers under an
    // acr_dm.missingcolumn note naming t, and the exit code is 1.
    // 3. Run the rebase, the same files with ours and theirs swapped, drop the marker lines
    // from both, and check that the rows match (rebase_same:Y).
    // void comptest_acr_dm_RenameAll(); // atfdb.comptest:acr_dm.RenameAll

    // Merge two files that each add a column to every row and a row without the other's
    // column, and check that each such row conflicts in both slot orders:
    // 1. Merge file1, file2 and file3.  file2 adds language to every row it keeps and the
    // row lily without leaf; file3 adds leaf and the row daisy without language.
    // 2. Check that lily and daisy sit between markers under an acr_dm.missingcolumn note
    // naming the column each lacks, the other rows merge, and the exit code is 1.
    // 3. Run the rebase, the same files with ours and theirs swapped, drop the marker lines
    // from both, and check that the notes and rows match (rebase_same:Y).
    // void comptest_acr_dm_MissingColumn(); // atfdb.comptest:acr_dm.MissingColumn
    // void comptest_acr_dm_RenameTuple(); // atfdb.comptest:acr_dm.RenameTuple

    // Merge a field table in which ours adds ns.Alpha.a0 at the top and theirs appends
    // ns.Beta.z at the bottom, and check that each addition stays where its branch made
    // it: a0 first, z last.  A row's position within a ctype is part of the record.
    // void comptest_acr_dm_FieldOrder(); // atfdb.comptest:acr_dm.FieldOrder

    // Merge 20K rows that two files add in opposite orders, and check that the merge prints
    // every row in a conflict, where each row hangs off the one before it:
    // 1. Write an empty base file, rows 0 to 19999 in rising order to up.ssim, and the same
    // rows in falling order to down.ssim.
    // 2. Merge them under a 256 KB stack, where a printer that recursed once per row would
    // overflow, with exit code 1.  The test runs under no memcheck: valgrind sets the
    // program's stack itself, and its wrap names the program, never a ulimit before it.
    // 3. Check that the result holds 20000 acr_dm.moveconflict notes (nconflict:20000).
    // void comptest_acr_dm_DeepConflict(); // atfdb.comptest:acr_dm.DeepConflict

    // Merge a 100k-row file that both branches add whole, and check that the merge
    // prints every row:
    // 1. Write 100k rows to new.ssim, and create an empty empty.ssim.
    // 2. Merge with empty.ssim as the base and new.ssim as both ours and theirs.
    // 3. Count the lines of the result with awk.
    // acr_dm places the run as a unit, so the walk stays one level deep.
    // void comptest_acr_dm_DeepRun(); // atfdb.comptest:acr_dm.DeepRun

    // Merge two branches that each add a run of two fields after ns.C.a, and check that
    // the rebase produces the same file:
    // 1. Merge symmetry1, symmetry2 and symmetry3 into merge.ssim.
    // 2. Run the rebase, the same three files with ours and theirs swapped, into
    // rebase.ssim.
    // 3. Print merge.ssim, and check that rebase.ssim matches it (rebase_same:Y).
    // void comptest_acr_dm_Symmetry(); // atfdb.comptest:acr_dm.Symmetry

    // Merge a move that upstream made with an append that the branch made, and check
    // that both survive and that the rebase produces the same file:
    // 1. Merge reorder1, reorder2 and reorder3 into merge.ssim.  Upstream moves
    // ns.Alpha.c to the front of its ctype, and the branch appends ns.Beta.y.
    // 2. Run the rebase, the same three files with ours and theirs swapped, into
    // rebase.ssim.
    // 3. Print merge.ssim, where c comes first, and check that rebase.ssim matches it
    // (rebase_same:Y).
    // void comptest_acr_dm_Reorder(); // atfdb.comptest:acr_dm.Reorder

    // Move one row to two different places on two branches, and check that the merge
    // reports a conflict and that the rebase leaves the row in the same place:
    // 1. Merge movecfl1, movecfl2 and movecfl3 into merge.ssim, and print its exit code.
    // One file moves ns.C.b after ns.C.c, and the other moves it after ns.C.d.
    // 2. Run the rebase, the same files with ours and theirs swapped, into rebase.ssim.
    // 3. Print merge.ssim.
    // 4. Strip the marker lines from both results, and check that the rest matches
    // (rebase_same:Y).  The marker labels swap with the files, so the comparison
    // skips them.
    // void comptest_acr_dm_MoveConflict(); // atfdb.comptest:acr_dm.MoveConflict

    // Merge a manifest whose rows carry comment lines, and check that each comment
    // merges as its row's own text:
    // 1. Merge a manifest where ours changes the checksum above cpp/two.cpp and theirs
    // adds cpp/new.cpp with a checksum of its own.
    // 2. Check that both survive with each comment still above its row, and that the
    // last line, which belongs to no row, comes out after every row.
    // void comptest_acr_dm_Comment(); // atfdb.comptest:acr_dm.Comment

    // Merge with test/acr_dm/nosuchfile.ssim as the third file, and check that acr_dm
    // prints the two files that exist, whole, between markers, and does not write an
    // empty result with exit zero.
    // void comptest_acr_dm_MergeFail(); // atfdb.comptest:acr_dm.MergeFail

    // Merge a file's tail, the text after its last row, that one file deletes and another
    // edits, and check that the tail conflicts in sight:
    // 1. Merge tail1, tail2 and tail3.  tail2 deletes the comment line after the last row;
    // tail3 changes it.
    // 2. Check that both rows print, the empty and the edited tail sit between markers, and the
    // exit code is 1.
    // void comptest_acr_dm_TailConflict(); // atfdb.comptest:acr_dm.TailConflict

    // Rebase a branch's ssim row over a master that changed the same file, through
    // the merge driver bin/gitconfig-setup installs, and check that no rebase loses
    // the row:
    // 1. In a scratch clone, add row b on master and row d on a branch.
    // 2. Rebase the branch with acr_dm on PATH, and check that it ends with every row.
    // 3. Rebase it again with no acr_dm on PATH, and check that the driver names the
    // remedy, the rebase stops on the file, and the file still holds b and d.
    // 4. Rebase it again with an acr_dm whose merge fails, writing a marker and exiting 2,
    // and check the same.
    // 5. Rebase it again with that acr_dm and a bin/abt that builds acr_dm, and check
    // that the driver builds it and the rebase ends with every row.
    // 6. Rebase it again in a tree without bin/acr_dm-merge, once with acr_dm on PATH,
    // which merges every row, and once without it, which stops with b and d kept.
    // test/acr_dm-nodriver carries the steps.
    // void comptest_acr_dm_NoDriver(); // atfdb.comptest:acr_dm.NoDriver

    // Merge a column that upstream adds to every row with a branch that edits one row, and
    // check that every row keeps the column where upstream put it:
    // 1. Merge addattr1, addattr2 and addattr3.  addattr2 adds y between x and comment on
    // every row; addattr3 edits row 2's comment.
    // 2. Check that rows 1-3 print y between x and comment, as addattr2 does, and row 2
    // with the new comment.
    // 3. Run the rebase, the same files with ours and theirs swapped, and check that it
    // prints the same file (rebase_same:Y).
    // void comptest_acr_dm_AddAttr(); // atfdb.comptest:acr_dm.AddAttr

    // Merge fields and their attributes that two files add to one row, and check that the
    // attributes print in the merged field order, the order acr writes, in both slot orders:
    // 1. Merge schemaorder1, schemaorder2 and schemaorder3.  schemaorder2 adds fields
    // jailfsizemb and jailnproc to ns.Topo after dedupmb, and yy to ns.Node after k,
    // with those attributes on every row; schemaorder3 adds jsmaxchild and aa at the
    // same places.
    // 2. Run the rebase, the same files with ours and theirs swapped, and check that it
    // prints the same file (rebase_same:Y).
    // 3. Check that the attribute names of rows topo:t1 and node:n1 list the merged field
    // rows of ns.Topo and ns.Node in their order (order_same:Y).
    // void comptest_acr_dm_SchemaOrder(); // atfdb.comptest:acr_dm.SchemaOrder

    // Merge a column that one file removes from every row with a file that changes its
    // value in one row, and check that the row conflicts and the other rows lose it:
    // 1. Merge removeattr1, removeattr2 and removeattr3.  removeattr2 removes x;
    // removeattr3 changes x on row 2 and the comment on row 3.
    // 2. Check that row 2 sits between markers, rows 1 and 3 have no x, row 3 has the new
    // comment, and the exit code is 1.
    // void comptest_acr_dm_RemoveAttr(); // atfdb.comptest:acr_dm.RemoveAttr

    // Merge a file that deletes row 2 and renames row 3 to 3.5 with a file that changes
    // rows 2 and 3 and deletes row 1, and check that each change to a deleted row
    // conflicts:
    // 1. Merge deletechange1, deletechange2 and deletechange3.
    // 2. Check that rows 2 and 3 sit between markers with an empty ours side, rows 3.5
    // and 4 merge, row 1 is gone, and the exit code is 1.
    // void comptest_acr_dm_DeleteChange(); // atfdb.comptest:acr_dm.DeleteChange

    // Merge two files that both add row 2, one after row 1 and one after row 3, each with
    // a row of its own after it, and both add row 6 after row 5, one with row 5.5 between,
    // and check that only row 2 conflicts and that the rows after it go with it:
    // 1. Merge inserttwice1, inserttwice2 and inserttwice3.
    // 2. Check that acr_dm.moveconflict names row 2, row 2 sits between markers, rows 2a
    // and 2b follow it in key order, rows 5.5 and 6 merge in that order, and the exit
    // code is 1.
    // 3. Run the rebase, the same files with ours and theirs swapped, drop the marker lines
    // from both, and check that the rows and the note match (rebase_same:Y).
    // void comptest_acr_dm_InsertTwice(); // atfdb.comptest:acr_dm.InsertTwice

    // Merge attributes that two files add to rows the base file has, and check that each
    // row gets one order whichever slot holds a branch:
    // 1. Merge attrorder1, attrorder2 and attrorder3.  Row 1: both add q, one before x and
    // one after it.  Row 2: one adds m after x, the other b.  Row 3: one adds a and c
    // after x, the other b.
    // 2. Check that row 1 prints q first, row 2 prints b before m, and row 3 prints a and c
    // before b, and the exit code is 0.
    // 3. Run the rebase, the same files with ours and theirs swapped, and check that it
    // prints the same file (rebase_same:Y).
    // void comptest_acr_dm_AttrOrder(); // atfdb.comptest:acr_dm.AttrOrder

    // Merge a file that deletes row 2 with a file that adds column y to every row, and
    // check that the delete stands with no conflict:
    // 1. Merge deleteadd1, deleteadd2 and deleteadd3.
    // 2. Check that rows 1 and 3 print y where deleteadd3 put it, row 2 is gone, and the
    // exit code is 0.
    // 3. Run the rebase, the same files with ours and theirs swapped, and check that it
    // prints the same file (rebase_same:Y).
    // void comptest_acr_dm_DeleteAdd(); // atfdb.comptest:acr_dm.DeleteAdd

    // Merge a file that renames three rows' keys with a file that adds column t to every
    // row, and check that the value moves onto a sure rename and conflicts on an unsure one:
    // 1. Merge renameadd1, renameadd2 and renameadd3.  renameadd2 renames row 2 to 9, which
    // sorts to the end of the file, and row 4 to 4b in place, both with the same
    // attributes, and row 5 to 5b in place with x changed; renameadd3 adds t.
    // 2. Check that 9 prints t:620 and 4b t:640, row 5 sits between markers with t:650 on
    // the renameadd3 side, 5b sits between markers under an acr_dm.missingcolumn note
    // naming t, and the exit code is 1.
    // 3. Run the rebase, the same files with ours and theirs swapped, drop the marker lines
    // from both, and check that the rows match (rebase_same:Y).
    // void comptest_acr_dm_RenameAdd(); // atfdb.comptest:acr_dm.RenameAdd

    // Merge a file that moves row 4 to the top with a file that deletes row 2, which the
    // move jumped over, and check that both changes stand with no conflict:
    // 1. Merge movedelete1, movedelete2 and movedelete3.
    // 2. Check that the result is rows 4, 1 and 3, and the exit code is 0.
    // void comptest_acr_dm_MoveDelete(); // atfdb.comptest:acr_dm.MoveDelete

    // -------------------------------------------------------------------
    // cpp/atf_comp/acr_ed.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_acr_ed_CreateCtype(); // atfdb.comptest:acr_ed.CreateCtype
    // void comptest_acr_ed_CreateMsg(); // atfdb.comptest:acr_ed.CreateMsg
    // void comptest_acr_ed_CreateSrcfileTarget(); // atfdb.comptest:acr_ed.CreateSrcfileTarget
    // void comptest_acr_ed_CreateSsimfile(); // atfdb.comptest:acr_ed.CreateSsimfile
    // void comptest_acr_ed_CreateSsimfileBadNs(); // atfdb.comptest:acr_ed.CreateSsimfileBadNs
    // void comptest_acr_ed_CreateTarget(); // atfdb.comptest:acr_ed.CreateTarget

    // Create target xyz of nstype custom, and check that the script it prints adds the
    // namespace, its target and its README, and no nscpp row or generated file.
    // void comptest_acr_ed_CreateTargetCustom(); // atfdb.comptest:acr_ed.CreateTargetCustom

    // Rename two source files with acr_ed, and check that the script it prints keeps
    // each file in the target that lists it:
    // 1. Rename include/acr_ed.h to include/acr_ed2.h, and check that the targsrc
    // names acr_ed, not algo_lib, the target with the most files in include/.
    // 2. Move cpp/acr_ed/srcfile.cpp to bin/, a directory where no target lists a
    // file, and check that the targsrc names acr_ed, not the empty target.
    // void comptest_acr_ed_RenameSrcfile(); // atfdb.comptest:acr_ed.RenameSrcfile

    // Rename two targets with acr_ed, and check that the script it prints moves only
    // the C and C++ files:
    // 1. Rename xyz, an exe that owns a .cpp, a .h and a .py, and check that the
    // .cpp and the .h move under xyzw with their namespace rewritten, and that the
    // script names the .py nowhere.
    // 2. Rename goxyz, a custom namespace that owns a .go and a go.mod, and check that
    // the script creates no cpp directory and moves no file.
    // void comptest_acr_ed_RenameTargetLang(); // atfdb.comptest:acr_ed.RenameTargetLang

    // Delete a field of a ssimfile's ctype and a field of an in-memory ctype, and check
    // that only the first delete rewrites a ssimfile:
    // 1. Delete dmmeta.Ns.license, and check that acr_ed drops the schema row and then
    // rewrites the ssimfile that held the field's values.
    // 2. Delete amc.FNs.p_license, and check that acr_ed emits the delete alone.
    // void comptest_acr_ed_DelField(); // atfdb.comptest:acr_ed.DelField

    // Rename a field with four spellings of the new name, and check which ones acr_ed
    // accepts:
    // 1. Rename dmmeta.Ns.license to the bare name licence, and check that acr_ed
    // resolves it against the field's own ctype.
    // 2. Rename it to field:dmmeta.Ns.licence, and check that acr_ed refuses the query
    // prefix.
    // 3. Rename it to dmmeta.Ctype.license, and check that acr_ed refuses the move to a
    // new ctype, because the old rows would keep a column that no field claims.
    // 4. Rename amc.FNs.p_license to amc.FCtype.p_license, and check that the move goes
    // through, since in-memory ctypes have no such column.
    // void comptest_acr_ed_RenameField(); // atfdb.comptest:acr_ed.RenameField

    // Ask acr_ed for -gfunc on two tables that are not gstatic, and check that it
    // refuses both before it prints anything to write:
    // 1. Create a finput table with -gfunc, and check acr_ed.gfunc_needs_gstatic.
    // 2. Bind the step hook of acr_ed.FCtype, a finput table, and check the same.
    // void comptest_acr_ed_GfuncNeedsGstatic(); // atfdb.comptest:acr_ed.GfuncNeedsGstatic

    // Ask acr_ed -key for an fstep row whose steptype attribute is misspelled, and
    // check that it refuses the row with acr_ed.badattr naming the attribute.
    // void comptest_acr_ed_KeyBadAttr(); // atfdb.comptest:acr_ed.KeyBadAttr

    // -------------------------------------------------------------------
    // cpp/atf_comp/acr_in.cpp
    //

    // Run acr_in -r over a data directory the test writes, so the readers it lists are the
    // same in every tree that holds the openacr package:
    // 1. Write the -standalone inputs of abt and atf_cov, two openacr tools that read
    // dev.targsrc, into $tempdir/d with acr -insert, keeping the rows out of the log.
    // 2. Run acr_in -r dev.targsrc over $tempdir/d, and check that it lists abt and atf_cov.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_acr_in_Reverse(); // atfdb.comptest:acr_in.Reverse
    // void comptest_acr_in_Simple(); // atfdb.comptest:acr_in.Simple
    // void comptest_acr_in_Tree(); // atfdb.comptest:acr_in.Tree

    // Write the -standalone output of one program to a directory, and check that
    // acr_in reads that program's inputs from the directory alone as it reads them
    // from the tree.  atf_cov reads no schema table, so its inputs come back whole, and
    // its tables name one another: a targsrc names its target and its gitfile, and a
    // covfile its gitfile.  atf_cov is in the openacr package, so the test runs in every
    // tree that holds acr_in:
    // 1. Run acr_in atf_cov -data -standalone, and write its rows into the test's
    // tempdir with acr -insert.
    // 2. Run acr_in atf_cov -list -data against data, and again with the tempdir as
    // the data and the schema.  Check that the two outputs agree.
    // 3. Check that the tempdir holds no ctype of amc, a namespace atf_cov does not
    // link.
    // 4. Write the -standalone output of abt, which reads the schema table
    // dev.target and rows that name other targets, and check that abt loads it.
    // void comptest_acr_in_Standalone(); // atfdb.comptest:acr_in.Standalone

    // Run acr_in -related over a layer whose ctype names a missing ns, and check the error
    // and the exit code:
    // 1. Write a layer holding one dmmeta.ctype row whose ns no layer carries.
    // 2. Run acr_in acr_in -related:% over data and the layer.  Check that it exits 1, and
    // check the acr_in.reference_error line it prints for the row.
    // void comptest_acr_in_ReferenceError(); // atfdb.comptest:acr_in.ReferenceError

    // -------------------------------------------------------------------
    // cpp/atf_comp/amc.cpp
    //

    // Give amc a field of reftype Ptrary without its dmmeta.ptrary record, and check
    // that amc reports amc.missing_ptrary, modifies no file and exits nonzero.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_amc_MissingPtrary(); // atfdb.comptest:amc.MissingPtrary

    // Give amc a step and a dmmeta.ftrace row on the step's field, and check that amc
    // refuses the row:
    // 1. Declare a bool field of algo_lib.FDb and an Inline step on it.
    // 2. Add a dmmeta.ftrace row naming the field.
    // 3. Check that amc reports amc.ftrace_ineligible, modifies no file and exits
    // nonzero.
    // void comptest_amc_FtraceOnStep(); // atfdb.comptest:amc.FtraceOnStep

    // Dump the live schema closure with acr_in, feed it to amc on stdin, and check that
    // amc generates every namespace without error.  Other tests reach only the modules
    // that their few ctypes need.
    // NOTE: memcheck:none because amc over the whole closure is too slow under valgrind.
    // void comptest_amc_SchemaClosure(); // atfdb.comptest:amc.SchemaClosure

    // Give amc a big-endian u16 field in a universe without the u16 csize row, and
    // check that amc.bigend_size names the missing dmmeta.csize row.
    // u16 supports big-endian storage; only its width is unknown, so the message must
    // not prescribe a width change.
    // void comptest_amc_BadBigendNosize(); // atfdb.comptest:amc.BadBigendNosize

    // Give amc a big-endian field of reftype Inlary on a ctype with a fieldwise
    // constructor, and check that amc reports amc.bad_bigend and exits nonzero.
    // amc continues to the end of the run; each schema error adds to the exit code.
    // void comptest_amc_BadBigendReftype(); // atfdb.comptest:amc.BadBigendReftype

    // Give amc a big-endian u32 field whose bltin row sets bigendok:N, and check that
    // amc reports amc.bigend_deadend.
    // u32 has a byteswap primitive, but the flag check runs apart from the width check
    // and needs its own pin.
    // void comptest_amc_BadBigendDeadend(); // atfdb.comptest:amc.BadBigendDeadend

    // Give amc a big-endian u128 field whose bltin row claims bigendok, and check that
    // amc reports amc.bigend_width.
    // No be128toh or htobe128 exists, so the width check rejects the field whatever the
    // bltin row claims.
    // void comptest_amc_BadBigendU128(); // atfdb.comptest:amc.BadBigendU128

    // Give amc four pairings of reftype Bitfld with a dmmeta.bitfld record, and check
    // that amc reports amc.missing_record for both mismatched fields in one run.
    // A Bitfld field without the record (flag) has no bit offset or width.  A record on
    // a field of another reftype (notbitfld) yields a full-width member.  The correctly
    // paired field (good) and the plain Val fields draw no report.
    // void comptest_amc_BadBitfldReftype(); // atfdb.comptest:amc.BadBitfldReftype

    // Give amc a bitset over a 9-byte (72-bit) Smallstr element, and check that amc
    // reports amc.bitset_elem.
    // The element is no unsigned integer builtin, so it has no exact bit split.
    // void comptest_amc_BadBitsetElem(); // atfdb.comptest:amc.BadBitsetElem

    // Give amc a bitset over an i8 element, and check that amc reports amc.bitset_elem.
    // A signed element sign-extends on read, so bit queries such as Sup return wrong
    // values.
    // void comptest_amc_BadBitsetSigned(); // atfdb.comptest:amc.BadBitsetSigned

    // Give amc a bitset over a u32 element in a universe without the u32 csize row, and
    // check that amc.bitset_elem_size names the missing csize row.
    // The element type is valid, so the message must not prescribe a different type.
    // void comptest_amc_BadBitsetNosize(); // atfdb.comptest:amc.BadBitsetNosize

    // Give amc five bitsets, three over elements whose csize row differs from the width
    // in the type's name.  Check that amc reports amc.bitset_elem_width for each of the
    // three, and that the two controls draw no report.
    // The accessors come from the csize row, so a u32 of 3 bytes, a u128 of 32 bytes or
    // a u16 of 8 bytes breaks the index split or the shifts.  The u64 and u8 elements
    // are the controls, because their csize rows agree with their names.
    // void comptest_amc_BadBitsetWidth(); // atfdb.comptest:amc.BadBitsetWidth

    // Give amc two fixed-inlary field defaults that name the record by the Init
    // parameter name, in shapes outside what the copy-constructor inliner rewrites.
    // Check that amc reports amc.copyctor_init for both and exits nonzero.
    // One names the record bare (sizeof parent), which would leak an undeclared
    // identifier.  The other reaches the name through a member operator
    // (gcfg.parent.n), where the rewrite would produce a different expression that
    // still compiles.
    // void comptest_amc_BadCopyctorInit(); // atfdb.comptest:amc.BadCopyctorInit

    // Give amc inlary fields in each shape that the copy-constructor inliner covers,
    // print algo_lib.Rec..CopyCtor, and check that the constructor body retargets each
    // reference to the record to *this and copies the rest of each default verbatim.
    // The inliner retargets the record references that the generators emit, and a fixed
    // default that names the record as *this (size).  It copies verbatim a default that
    // names no record (lit) and gparent.n (fix), because a longer identifier ending in
    // the parameter name is a different name.
    // The str, note and raw defaults carry the parameter name inside a string literal,
    // a block comment and a raw string literal; each is content, so amc reports none.
    // The chr default puts a reference after a character literal that holds a quote.
    // A scan that took that quote as opening a string would lose the reference, so the
    // reference goes behind the literal.
    // void comptest_amc_CopyctorInit(); // atfdb.comptest:amc.CopyctorInit

    // Give amc one Bitfld field per combination of arg type and width, print each
    // field's ReadStrptrMaybe, and check which readers bound the value by the field's
    // store.
    // The Bitfld setter masks the store, so a value too wide for the bits truncates
    // unless the reader refuses it first.  A reader with a symbolic constant refuses
    // with a term for each end of the arg type's range that the bits fall short of.
    // High end: narrow (u32 in 3 bits) and qos (u32 in 4) draw a bound; full, signed_full
    // and flag span their arg type and draw none.
    // Low end: sig (i32 in 4 bits) refuses a negative on top of its high bound; sig_edge
    // (i8 in 7 bits) refuses a negative with no high bound; sig_full keeps the sign and
    // draws neither.  plain has no symbolic constant and no term, so its three bits
    // take "9" as 1.
    // An fdec field bounds each digit in the loops that its reader parses with, against
    // the field's own store (4095 for dec).
    // amc rejects a width past the arg type at generation time.  It also rejects a
    // narrower width over a signed arg type when the universe carries amcdb.bltin.  This
    // fixture carries none, so signedness comes from the type's name and sig and
    // sig_edge reach a reader here.
    // void comptest_amc_BitfldReadRange(); // atfdb.comptest:amc.BitfldReadRange

    // Give amc a cascdel Ptrary whose row ctype has no instance pool, and check that amc
    // reports amc.nopool on the xref and then the cascdel pool vrfy error.
    // DeleteExpr would be empty and the Cascdel loop would spin forever, so the test
    // pins the rejection.
    // void comptest_amc_BadCascdelNopool(); // atfdb.comptest:amc.BadCascdelNopool

    // Give amc a cascdel unique:Y Ptrary whose field has no dmmeta.xref record, and
    // check that amc reports amc.cascdel_xref.
    // Only an xref makes the row's delete unlink it, so the Cascdel loop would never end.
    // void comptest_amc_BadCascdelXref(); // atfdb.comptest:amc.BadCascdelXref

    // Give amc a cascdel delparent:Y on a global Ptrary, and check that amc reports
    // amc.bad_delparent.
    // Only a Ptr holds one row whose delete can take its parent along, and FDb has no delete.
    // void comptest_amc_BadDelparent(); // atfdb.comptest:amc.BadDelparent

    // Give amc a Bitfld row with a default ahead of its source field, and check that amc rejects it
    // (amc.bitfld_order), since Init runs in row order and the source field's init would erase the
    // default.
    // void comptest_amc_BitfldOrder(); // atfdb.comptest:amc.BitfldOrder

    // Give amc a buffer condition on a global (FDb) fbuf, and check that amc reports
    // amc.fcond_arg.
    // The record that enters the list is the buffer's parent row, and a global has none.
    // void comptest_amc_BadFbufCondGlobal(); // atfdb.comptest:amc.BadFbufCondGlobal

    // Give amc four buffers with a ceiling that it cannot honor, and check that amc
    // reports amc.fbuf_ceiling once for each, naming the rule each one breaks:
    // 1. in_ceil: a ceiling on a read buffer, which has no backlog to bound.
    // 2. out_low: a ceiling below the reserve.
    // 3. out_big: a ceiling above INT32_MAX.
    // 4. out_noarm: a ceiling on a buffer with no eof condition and no descriptor.
    // void comptest_amc_BadFbufCeiling(); // atfdb.comptest:amc.BadFbufCeiling

    // Give amc cfmts across the strfmt and printfmt pairs, and check that amc reports
    // amc.badcfmt, naming both attributes, for each print:Y pair with no print path.
    // Such a cfmt would ship a Print function with an empty body.  Sample (strfmt Tuple)
    // and Compact (printfmt CompactSep under String) are rejected.  The rest are
    // controls: String with Tuple, Auto, Raw, Sep and Bitset; Argv and Json; Extern;
    // and a print:N cfmt (Quiet).
    // void comptest_amc_BadCfmtPrint(); // atfdb.comptest:amc.BadCfmtPrint

    // Give amc read:Y cfmts across the strfmt and printfmt pairs that the read emitter
    // decides, and check that amc reports amc.badcfmt, naming both attributes, for the
    // one pair with no read path.
    // Such a cfmt would ship a ReadStrptrMaybe that returns success for every input
    // and leaves the destination unchanged.  The rejected pair is CompactSep under
    // String (RCompact).  The rest are controls: String with Tuple, Auto, Raw, Sep,
    // Bitset and Extern; the Tuple strfmt; the Json strfmt; and a read:N cfmt (RQuiet).
    // void comptest_amc_BadCfmtRead(); // atfdb.comptest:amc.BadCfmtRead

    // Give amc a String cfmt with printfmt:CompactSep, and check that the print and the
    // read emitter each report amc.badcfmt and that the run exits nonzero.
    // amc generates neither a printer nor a reader for that printfmt.  BadCfmtPrint and
    // BadCfmtRead pin the wider tables.  The Sep ctype (Ok) is the control.
    // void comptest_amc_BadCompactSep(); // atfdb.comptest:amc.BadCompactSep

    // Give amc the table of command-line shapes that the reader's gates decide, and
    // check that amc reports amc.badargvread for each rejected shape, naming the reader
    // and the companion that it lacks.
    // amc emits each companion of the field-aware command-line reader under its own
    // gate: a read cfmt with strfmt:Argv yields the reader and NArgs; one whose
    // printfmt is neither Raw nor Extern yields ReadFieldMaybe and GetAnon.
    // Accepted: command.good, command.goodnobase, command.goodraw and namespace okapp.
    // Rejected: command.raw and command.xtern (no store or positional lookup);
    // command.basenoread and command.baseraw (base lacks NArgs or the store);
    // algo_lib.CmdlineRaw; and namespaces noreadapp (Argv cfmt is read:N) and gnuapp
    // (ArgvGnu generates no reader).
    // void comptest_amc_BadArgvRead(); // atfdb.comptest:amc.BadArgvRead

    // Give amc Bytebuf, Linebuf and Msgbuf fields over elements of several widths and
    // comparison sources, and check that amc reports amc.fbuf_elem for each buffer
    // whose element breaks the way the buffer measures or scans a message.
    // A Bytebuf or Linebuf measures its message in bytes and returns an element count, so
    // a wider element runs past the data.  amc takes the width from a bltin's csize or a
    // generated ctype's struct body.  It rejects a byte buffer of u16, u64, an eight-byte
    // generated struct and an extern struct of unknown width, and a line buffer of u32.
    // A Msgbuf carries its length in the header and is accepted.
    // A Linebuf's ScanMsg compares each element with the delimiter, so the fixture crosses
    // the sources of an operator == with the shapes that emit none.  Accepted: a char; a
    // struct with ccmp genop:Y or extrn:Y; a struct with no ccmp and ScanMsg ffunc extrn:Y
    // or not emitted (out direction).  Rejected: a struct with ccmp order:Y genop:N, or no
    // ccmp with generated ScanMsg.
    // A Bytebuf over a ccmp-less struct is accepted, because it compares no element.
    // void comptest_amc_BadFbufElem(); // atfdb.comptest:amc.BadFbufElem

    // Give amc Varlen, Opt and Val fields over an element type with a destructor and
    // over a plain one, and check that amc reports amc.opt_dtor for the Varlen and the
    // Opt field over the element with a destructor.
    // A Varlen or Opt field addresses its element in place inside the message, so the
    // element's destructor would never run and its contents would leak.
    // The check reads a flag that a later pass fills in; run too early, it would find
    // every element destructor-free.  So the fixture carries the accepted rows next to
    // the refused ones.
    //
    // field reftype | element type       | accepted
    //
    // Varlen        | has destructor     | no
    // Opt           | has destructor     | no
    // Varlen        | plain data         | yes
    // Opt           | plain data         | yes
    // Val           | has destructor     | yes
    //
    // The destructor element is an extern ctype declared plaindata:N; the plain element
    // is a packed ctype of one integer field.  Val is the control: its member has its
    // own lifetime.
    // void comptest_amc_BadOptDtor(); // atfdb.comptest:amc.BadOptDtor

    // Give amc a universe with an FDb index of each reftype and a condition whose ins
    // index is a hash, and check that amc reports amc.fcond_ins for the hash.
    // A condition inserts into its ins index one row at a time, so the index must be an
    // Llist or a Bheap.  A hash offers InsertMaybe in place of Insert, so the emitted
    // call fails to compile.  The positive rule also refuses a pool, a pointer array, a
    // count, a tree and a sorted list.
    // The fcond rules are vrfy checks, so the first violation ends the run and each run
    // names one rejected row.  The accepted control is a condition on the sibling
    // buffer that names an Llist of the watched ctype.
    // void comptest_amc_BadFcondIns(); // atfdb.comptest:amc.BadFcondIns

    // Give amc a TimeHookOnce fstep on an Llist field, and check that amc reports
    // amc.fstep_bheap.
    // The step reads the expiration time from the first row's sort field, and only a
    // Bheap step field provides one.
    // void comptest_amc_BadFstepBheap(); // atfdb.comptest:amc.BadFstepBheap

    // Give amc a TimeHookRecur fstep on an Upptr field, and check that amc reports
    // amc.fstep_first.
    // The code arms the hook from the index's first row, which only an Llist or Bheap
    // step field provides.
    // void comptest_amc_BadFstepFirst(); // atfdb.comptest:amc.BadFstepFirst

    // Give amc a TimeHookRecur fstep on an Atree field, and check that amc reports
    // amc.fstep_first.
    // Only the Llist and Bheap generators emit the FirstChanged calls that arm the hook.
    // void comptest_amc_BadFstepAtree(); // atfdb.comptest:amc.BadFstepAtree

    // Give amc an fstep on a fixed Inlary field, and check that amc reports
    // amc.fstep_reftype.
    // The step's loop tests EmptyQ, which amc generates for a variable Inlary alone.
    // void comptest_amc_BadFstepInlary(); // atfdb.comptest:amc.BadFstepInlary

    // Give amc an InlineRecur fstep with fdelay scale:Y on a Val field, and check that
    // amc reports amc.fstep_scale.
    // The scaled delay divides by the index's row count, which a Val field lacks.
    // void comptest_amc_BadFstepScale(); // atfdb.comptest:amc.BadFstepScale

    // Give amc a Callback fstep on a ZSListMT field, and check that amc reports
    // amc.fstep_zslistmt.
    // The concurrent list has no EmptyQ, so the loop tests DestructiveFirst, which only
    // the Inline and InlineRecur call shapes embed.
    // void comptest_amc_BadFstepZslistmt(); // atfdb.comptest:amc.BadFstepZslistmt

    // Give amc an fdelay row on an Inline fstep, and check that amc reports
    // amc.fstep_fdelay.
    // Only InlineRecur and TimeHookRecur read the delay between invocations.
    // void comptest_amc_BadFstepFdelay(); // atfdb.comptest:amc.BadFstepFdelay

    // Give amc an fstep on an Lpool field, and check that amc reports
    // amc.fstep_reftype.
    // A memory pool has no EmptyQ for the step's loop condition.
    // void comptest_amc_BadFstepReftype(); // atfdb.comptest:amc.BadFstepReftype

    // Give amc InlineRecur fsteps with fdelay scale:Y on a Blkhash and on a Lary field,
    // and check that amc generates the schema without a diagnostic.
    // Both reftypes generate the N function that the scaled delay divides by.
    // void comptest_amc_FstepScaleBlkhash(); // atfdb.comptest:amc.FstepScaleBlkhash

    // Give amc an fstep on a field of a non-global ctype, and check that amc reports
    // amc.fstep_global.
    // The step reads the field through the namespace global, and the FDb has no such
    // member.
    // void comptest_amc_BadFstepGlobal(); // atfdb.comptest:amc.BadFstepGlobal

    // Give an executable an Alias field on its FDb that names a library's list, with an
    // fstep on the alias.  Print the executable's Steps(), and check that amc generates
    // the alias step in the executable and calls it there.
    // void comptest_amc_FstepAlias(); // atfdb.comptest:amc.FstepAlias

    // Give an executable an alias step on a library list that has a step of its own.
    // Print the executable's Steps(), and check that it calls the alias step in the
    // library step's slot and never the library's step.
    // void comptest_amc_FstepAliasOverride(); // atfdb.comptest:amc.FstepAliasOverride

    // Give an executable an alias step whose band (idle) differs from the band of the
    // step it overrides, and check that amc reports amc.fstep_alias_band.
    // The override runs in the library step's slot, so a band of its own has no say.
    // void comptest_amc_BadFstepAliasBand(); // atfdb.comptest:amc.BadFstepAliasBand

    // Give an executable an alias step of steptype TimeHookRecur, and check that amc
    // reports amc.fstep_alias_steptype.
    // The list's FirstChanged arms the time hook, and amc generates it in the list's own
    // namespace.
    // void comptest_amc_BadFstepAliasSteptype(); // atfdb.comptest:amc.BadFstepAliasSteptype

    // Give one executable's closure two alias steps on one list, one in the executable
    // and one in a library it links, and check that amc reports amc.fstep_alias_rival.
    // The two steps share the main loop and would race for the list's rows.
    // void comptest_amc_BadFstepAliasRival(); // atfdb.comptest:amc.BadFstepAliasRival

    // Give an executable an Inline alias step on a list whose own step is a
    // TimeHookRecur, and check that amc reports amc.fstep_alias_timehook.
    // The step runs from the list's hook and never from Steps(), so only a
    // TimeHookRecur override can take its place.
    // void comptest_amc_BadFstepAliasTimehook(); // atfdb.comptest:amc.BadFstepAliasTimehook

    // Give an executable a TimeHookRecur alias step on a list whose own step is a
    // TimeHookRecur, and check that amc accepts it and binds the list's hook to it:
    // 1. Declare algo_lib's list zd_ready with a TimeHookRecur step.
    // 2. Declare an alias of the list in executable yyy, with a TimeHookRecur step.
    // 3. Print yyy's FDb init and the alias step's call wrapper.
    // 4. Check that the init points algo_lib's hook at yyy's wrapper.  An executable
    // inits its libraries first, so this binding is the one the hook keeps.
    // void comptest_amc_FstepAliasTimehook(); // atfdb.comptest:amc.FstepAliasTimehook

    // Give a library list an Armed step and an executable an Armed alias step that
    // overrides it, and check the code amc generates for the pair:
    // 1. Declare algo_lib's list zd_ready with an Armed step.
    // 2. Declare an alias of the list in executable yyy, with an Armed step, and make
    // yyy depend on algo_lib.
    // 3. Print the list's Arm, Disarm and FirstChanged, the alias step's call wrapper,
    // and the lines of yyy's InitReflection that deal the armed bits.
    // 4. Check that the list fills and empties through Arm and Disarm, that both name
    // bit 63, and that yyy's init puts yyy's wrapper in the call table at that bit.
    // void comptest_amc_FstepArmed(); // atfdb.comptest:amc.FstepArmed

    // Give an executable an alias step that names a field of a non-global ctype, and
    // check that amc reports amc.fstep_alias_list.
    // Such a field is no list of another namespace's FDb.
    // void comptest_amc_BadFstepAliasList(); // atfdb.comptest:amc.BadFstepAliasList

    // Give an executable steps in the input, work, output and idle bands, and a library
    // step in the work band.  Print the executable's Steps(), and check that it calls
    // the steps band by band: input, work, output, idle.
    // Within a band, namespaces run in dependency order, so the executable's work step
    // precedes the library's.
    // void comptest_amc_FstepBand(); // atfdb.comptest:amc.FstepBand

    // Give an executable a TimeHookRecur step in the idle band, print the list's
    // FirstChanged, and check that it arms the hook on the idle heap of algo_lib.
    // void comptest_amc_FstepTimehookIdle(); // atfdb.comptest:amc.FstepTimehookIdle

    // Give an executable a TimeHookRecur step in the output band, which has no algo_lib
    // heap, and check that amc refuses it with amc.fstep_timehook_band.
    // void comptest_amc_BadFstepTimehookBand(); // atfdb.comptest:amc.BadFstepTimehookBand

    // Give an executable an idle step with fsteprate 2/3, print the step's Call, and
    // check that each pass earns two thirds of a call, that the credit caps at 4, and
    // that the step also runs in a pass that has time to give up.
    // void comptest_amc_FstepRate(); // atfdb.comptest:amc.FstepRate

    // Give an executable an idle step with no fsteprate row, print the step's Call, and
    // check that the step runs at the idle band's default rate, 1/8.
    // void comptest_amc_FstepIdleRate(); // atfdb.comptest:amc.FstepIdleRate

    // Give an executable an InlineRecur step with an fsteprate row, and check that amc
    // reports amc.fstep_rate_steptype.
    // An InlineRecur step keeps its own clock.
    // void comptest_amc_BadFstepRateSteptype(); // atfdb.comptest:amc.BadFstepRateSteptype

    // Give an executable a step with an fsteprate of zero calls, and check that amc
    // reports amc.fstep_rate_zero.
    // A rate of zero calls would never run the step.
    // void comptest_amc_BadFstepRateZero(); // atfdb.comptest:amc.BadFstepRateZero

    // Give amc a dispatch filter over a message field that has its own Print function
    // (an fconst field), print the filter's MatchEv, and check that the regx match
    // prints the field through that function with the message as the parent argument.
    // void comptest_amc_DispfilterFieldPrint(); // atfdb.comptest:amc.DispfilterFieldPrint

    // Declare dispatches whose type field disagrees with their members, and check that amc
    // refuses each, naming the dispatch; declare one that agrees, and check its case names.
    // 1. Members share algo_lib.Hdr, type is u16: check amc.dispatch_type expecting u32.
    // 2. Members share no header (Msg1 and the plain Pair), type is the struct Pair: check
    // amc.dispatch_type asking for an integer.
    // 3. The dispatch ctype's one field is named kind: check amc.dispatch_type.
    // 4. Msg1 and Msg1b, both of type 5, are members: check amc.dispatch_dupcase naming case 5.
    // 5. Members share algo_lib.Hdr, type is u32, call:Y: check that DispatchRaw calls Msg1's
    // callback at case 5 and Msg2's at case 7, the msgtype values.
    // 6. Members share no header, type is u8, call:Y: check that DispatchRaw calls Msg1's
    // callback at case 1 and Pair's at case 2, the member index plus one.
    // 7. A field of dispatch type carries an xref that names a via: check amc.dispref_via.
    // 8. The xref names no via, and member Msg1 has no Upptr to the parent while Pair has one:
    // check amc.dispref_via naming Msg1 alone.
    // 9. A field of dispatch type is a Ptr: check amc.dispref_reftype naming the field.
    // 10. The xref names no via, and both members have an Upptr to the parent: print the
    // field's functions, and check that each member gets Get, Remove and InsertMaybe and
    // no Set, since a Set would replace a member without unlinking it.
    // 11. Query.disp is a back-reference, the via of each member's list of queries, and only
    // Pair's list has a cascdel: check amc.need_cascdel naming Msg1's list, so each member
    // answers for the queries that refer to it.
    // void comptest_amc_DispatchType(); // atfdb.comptest:amc.DispatchType

    // Give amc a dispatch filter declared match_all:Y over two messages that between
    // them cover every shape the rule has to place.  Print the filter's Match
    // functions, and check how each one reads or refuses its message.
    // Ev carries both filter fields, so its Match body reads the message.  Ev2 carries
    // neither, so each of Ev's filter fields becomes a present test that refuses the
    // message, which is what match_all means.  Ev2's own field is the control.
    // void comptest_amc_DispfilterMatchAll(); // atfdb.comptest:amc.DispfilterMatchAll

    // Run amc over test/amc/bad_gconst_badline.ssim, whose gconst value table holds two
    // lines that are no tuples, and print algo_lib.ColorId.  Check that amc reports
    // amc.bad_gconst for both lines with the file, the line number and the line's
    // text.
    // Each bad line carries an unterminated quoted value, which would read back as a
    // constant name the table never wrote and drop the attributes past the quote.
    // The enum pins the controls too: a blank line and a comment line draw no
    // diagnostic, the two well-formed rows emit, and auto-numbering counts only the
    // lines that produced a constant.
    // void comptest_amc_BadGconstBadline(); // atfdb.comptest:amc.BadGconstBadline

    // Run amc over test/amc/bad_gconst_dup.ssim, whose gconst value table holds one name
    // twice, and check that amc reports amc.gconst_dup.
    // The second row would vanish from the enum yet take a numbering index, leaving a
    // gap.
    // void comptest_amc_BadGconstDup(); // atfdb.comptest:amc.BadGconstDup

    // Run amc over test/amc/bad_gconst_headonly.ssim, whose gconst value table has a line
    // with a head and no attribute, and check that amc reports amc.gconst_headonly.
    // The line creates no constant, yet auto-numbering would renumber every constant
    // after it.
    // void comptest_amc_BadGconstHeadonly(); // atfdb.comptest:amc.BadGconstHeadonly

    // Run amc over test/amc/bad_gconst_ctype.ssim, whose gconst idfld names an existing
    // field of a ctype other than the namefld's, and check that amc reports
    // amc.gconst_idfld.
    // The value table's rows lack that field, so every fconst value would be empty.
    // void comptest_amc_BadGconstCtype(); // atfdb.comptest:amc.BadGconstCtype

    // Run amc over test/amc/bad_gconst_idfld.ssim, whose gconst idfld names a field that
    // does not exist, and check that amc reports amc.gconst_idfld.
    // The id column must not fall back to the name column.
    // void comptest_amc_BadGconstIdfld(); // atfdb.comptest:amc.BadGconstIdfld

    // Run amc over test/amc/bad_gconst_ctype_char.ssim, with two gconsts whose idfld is bad,
    // the first on a char-typed field.  Check that amc reports amc.gconst_idfld for
    // both and exits.
    // Processing the known-bad row would abort the scan on a context-free char-parse
    // failure.
    // void comptest_amc_BadGconstCtypeChar(); // atfdb.comptest:amc.BadGconstCtypeChar

    // Run amc over test/amc/bad_gconst_char.ssim, whose char-typed gconst has a value table
    // with multi-character values, and print algo_lib.ColorId.  Check that amc reports
    // amc.gconst_char for each offending row with its gconst, name and value, and
    // scans on to the end of the table.
    // The one valid row survives its skipped neighbors and emits as a single-quoted
    // character constant.  It carries the ctype tag testdb.Color where its neighbors
    // carry the ssimfile tag, and amc reads a side table's row under either tag.
    // void comptest_amc_BadGconstChar(); // atfdb.comptest:amc.BadGconstChar

    // Run amc over test/amc/gconst_indir.ssim, whose gconst value table exists only
    // inside that file.  Check that amc side-loads the values from the -in_dir file
    // and prints no amc.sideload notice.
    // void comptest_amc_GconstIndir(); // atfdb.comptest:amc.GconstIndir

    // Run amc over test/amc/gconst_missing.ssim, whose gconst's value table is absent,
    // in both input forms (AmcSideloadFail).  Check that each run reports amc.load and
    // exits 1.
    // Loading the table as zero rows would compile an empty enum and exit 0.
    // void comptest_amc_GconstLoadFail(); // atfdb.comptest:amc.GconstLoadFail

    // Give amc a gconst and a gstatic over each of two ctypes that reach no ssimfile,
    // and check that amc reports amc.gconst_nossimfile and amc.gstatic_nossimfile for
    // all four rows in one run.
    // amc has no file to look for, which differs from a named file that fails to read
    // (GconstLoadFail and GstaticLoadFail, whose ctypes reach a ssimfile and are the
    // controls).  Free declares no base; Derived has a base that owns no ssimfile.
    // Each report names the offending field and lets the run continue.
    // void comptest_amc_SideloadNossimfile(); // atfdb.comptest:amc.SideloadNossimfile

    // Run amc over test/amc/gstatic_missing.ssim, whose gstatic field's table is
    // absent, in both input forms (AmcSideloadFail).  Check that each run reports
    // amc.load and exits 1.
    // Loading the table as zero rows would silently drop every registry entry.
    // void comptest_amc_GstaticLoadFail(); // atfdb.comptest:amc.GstaticLoadFail

    // Run amc over test/amc/gstatic_badline.ssim, whose gstatic table has a second row
    // with an unterminated quoted value, and print algo_lib.FDb.color.LoadStatic.
    // Check that amc reports amc.bad_gstatic with the field that was reading, the file,
    // the line number and the line's text, and exits nonzero.
    // The loader must keep the two well-formed lines around the bad one.  The universe
    // also carries an fconst with a character literal, which leaves a bad-number tag
    // in algo_lib's shared error buffer; a message taken from that buffer would name
    // the fconst and miss the malformed file.
    // void comptest_amc_GstaticBadLine(); // atfdb.comptest:amc.GstaticBadLine

    // Run amc over test/amc/gsymbol_badline.ssim, whose gsymbol table holds two lines
    // that are no tuples, each with an unterminated quoted value.  Check that amc
    // reports amc.bad_gsymbol for both lines with the file, the line number and the
    // line's text, and exits nonzero.
    // The truncated text would become a symbol the table never wrote, and references to
    // the intended symbol would fail to link.
    // void comptest_amc_GsymbolBadline(); // atfdb.comptest:amc.GsymbolBadline

    // Run amc over test/amc/gsymbol_missing.ssim, whose gsymbol's table is absent, in
    // both input forms (AmcSideloadFail).  Check that each run reports amc.load and
    // exits 1.
    // An empty symbol block and exit 0 would leave references unresolved at link time.
    // void comptest_amc_GsymbolLoadFail(); // atfdb.comptest:amc.GsymbolLoadFail

    // Give amc a gsymbol in a universe read from stdin, and check that the
    // amc.sideload notice names the fallback root and the file that amc reads from it.
    // Stdin reads once, so the symbol table side-loads from data/ of the current
    // directory, which may belong to another universe than the -in_dir schema.
    // void comptest_amc_GsymbolSideload(); // atfdb.comptest:amc.GsymbolSideload

    // Give amc an Llist field without its dmmeta.llist record, and check that amc
    // reports amc.missing_record for the field and then stops at the reftype gate.
    // Later phases dereference the per-reftype records that are missing.
    // void comptest_amc_MissingLlist(); // atfdb.comptest:amc.MissingLlist

    // Give amc a ccmp on a global ctype, and check that amc reports amc.ccmp_global.
    // A global field's Get takes no parent argument, so the generated Cmp/Lt bodies
    // would compare the singleton with itself.
    // void comptest_amc_BadCcmpGlobal(); // atfdb.comptest:amc.BadCcmpGlobal

    // Give amc a chash on a global ctype, and check that amc reports amc.chash_global.
    // The generated Hash body would hash the singleton's own fields whatever the caller
    // passes, as for ccmp.
    // void comptest_amc_BadChashGlobal(); // atfdb.comptest:amc.BadChashGlobal

    // Give amc an fcmp on a global ctype's field, and check that amc reports
    // amc.fcmp_global.
    // Both operands of the generated Cmp/Lt body would collapse to the singleton's
    // value, as for ccmp.
    // void comptest_amc_BadFcmpGlobal(); // atfdb.comptest:amc.BadFcmpGlobal

    // Give amc a ctype with both a Tpool and a Global instance, hashed by an FDb Thash,
    // and check that amc reports amc.global_inst.
    // Pooled rows would reach field accessors that read the global, so the Global
    // instance must be the ctype's only instance.
    // void comptest_amc_BadGlobalInst(); // atfdb.comptest:amc.BadGlobalInst

    // Give amc a minmax:Y ccmp on a non-builtin ctype without genop:Y order:Y, and
    // check that amc reports amc.ccmp_minmax.
    // The Min/Max functions compare with a raw <, which neither a generated nor a native
    // operator provides.
    // void comptest_amc_BadMinmax(); // atfdb.comptest:amc.BadMinmax

    // Give amc a minmax:Y ccmp on a builtin and on an extrn:Y ctype, neither with
    // order:Y genop:Y, and check that amc generates the schema without a diagnostic.
    // Both provide the operator < that the Min/Max bodies use.
    // void comptest_amc_MinmaxNative(); // atfdb.comptest:amc.MinmaxNative

    // Give amc a ctype with one fdec field and a ctype with two, print each field's
    // GetScale, and check that the one-fdec ctype keeps the ctype-named GetScale and
    // the two-fdec ctype has none.
    // Two fdec fields would give colliding definitions.
    // void comptest_amc_FdecGetScale(); // atfdb.comptest:amc.FdecGetScale

    // Query amc for records in namespaces that have no dmmeta.nscpp row, and check that
    // each such match reports amc.query_nocpp and counts toward the run's exit code:
    // 1. Query algo_lib.CppWidget (namespace with the row) and ncns.Widget (without).
    // Check that amc reports the ncns match, prints the algo_lib struct, and exits 1.
    // 2. Query testdb.%, an ssimdb namespace projected to TypeScript alone, under the
    // default key.  Check that the two ctypes and the seven generated funcs each
    // draw a report and that the run exits 9.
    // 3. Repeat with stderr discarded, and check that stdout is empty.
    // 4. Query testdb.% and algo_lib.trace..Ctor with stderr discarded, and check that
    // stdout holds the generated function and none of the nine reports.
    // A namespace without the row emits no C++.  Query stdout carries generated C++
    // alone, so a consumer that wants code drops stderr.
    // void comptest_amc_QueryNocpp(); // atfdb.comptest:amc.QueryNocpp

    // Give amc an fdec on two bitfld fields of a global ctype.  Print decfrac's
    // GetDouble and qSetDouble and decnarrow's SetDoubleMaybe and ReadStrptrMaybe, and
    // check that each body reaches the value through the field's accessors and bounds
    // it by the field's width.
    // The accessors of a field with a global parent take no parent argument.  decnarrow
    // is ten bits wide in a u32 word, so it holds at most 1023 and SetDoubleMaybe
    // compares against 1023; the decimal reader carries that magnitude split by ten,
    // 102 and 3.
    // Each of the three stores casts the value to the field's own type, so the setter
    // receives exactly the type it declares.
    // void comptest_amc_FdecGlobalBitfld(); // atfdb.comptest:amc.FdecGlobalBitfld

    // Give amc one fdec field per decimal-place count, arg and bitfld width that the
    // rule decides, and print algo_lib.DecPlaceCast.value.%.  Check that amc reports
    // each count, arg and conversion that it has no consistent arithmetic for, and that
    // the controls draw no diagnostic.
    // Counts: zero (the nplace default) and -1 draw a report; eighteen places outrun the
    // powers of ten the double accessors use; thirty-one outrun the printer's scratch
    // buffer; twelve on an i32 field outrun the arg.  A u8 arg takes two places, not three.
    // Args with no numeric range (bool, char, u128, float, double, pad_byte, a plain
    // struct) draw an unusable-arg report; the char field's zero count draws both.
    // A Bitfld's width bounds the count and the arg plays no part: a ten-bit slice of a
    // u32 takes three places, forty bits of a u64 twelve, three bits none.  amc refuses a
    // slice of a signed arg narrower than its type, since it does not sign-extend on read.
    // Controls: one-place and seventeen-place i64; each integer builtin with a count its
    // range allows; and slices as wide as their arg.
    // An arg that stands for the builtin through another ctype needs the dmmeta.fcast
    // operator (out) and the dmmeta.cpptype constructor (in).  DecPlaceCast has both and
    // is pinned; DecPlaceFcast, DecPlaceCtor and DecPlaceWrap lack one or both, and amc
    // names what is missing.  DecPlaceChain is two ctypes deep and is reported as such.
    // The same rule reaches a Bitfld arg: a wrapped u32 slice carries both conversions, a
    // wrapped i32 slice neither.
    // void comptest_amc_BadFdecNplace(); // atfdb.comptest:amc.BadFdecNplace

    // Give amc a Bitfld field with a declared width of zero and a decimal count, and
    // check that amc reports the width as out of bounds and that the count draws no
    // diagnostic of its own.
    // The decimal range takes no bound from such a width.  The bitfield accessors
    // refuse the width once generation reaches the field, so the width error follows
    // the bounds report and a fixture reaches the decimal rule with one bad width at
    // most.  BadFdecBitwidthNeg covers the negative width.
    // void comptest_amc_BadFdecBitwidth(); // atfdb.comptest:amc.BadFdecBitwidth

    // Give amc a Bitfld field with a declared width of -64 and a decimal count, and
    // check that amc reports the width as out of bounds and that the count draws no
    // diagnostic of its own.
    // The decimal range takes no bound from a negative width.  A bound shifted by -64
    // would become zero on a compiler that takes the count modulo sixty-four, and
    // report the field as holding no decimal place.  A run that keeps the width out of
    // the shift prints two rows; a run that lets it in prints three.
    // void comptest_amc_BadFdecBitwidthNeg(); // atfdb.comptest:amc.BadFdecBitwidthNeg

    // Give a global ctype a String cfmt with printfmt Tuple, print the emitted Print
    // body, and check that it reaches field values through the row argument, including
    // the cursor walk of an array field.
    // void comptest_amc_PrintGlobalTuple(); // atfdb.comptest:amc.PrintGlobalTuple

    // Give a global ctype a read:Y Tuple cfmt, and print its ReadFieldMaybe, its
    // ReadStrptrMaybe and the maxjobs field reader.  Check that the ReadFieldMaybe
    // dispatcher keeps the ctype-name prefix its callers link against and passes no
    // parent to the field readers, and that the Set-backed reader assigns through the
    // collapsed Set accessor.
    // void comptest_amc_ReadGlobalTuple(); // atfdb.comptest:amc.ReadGlobalTuple

    // Give amc an ArgvGnu cfmt, print its PrintArgv and ToArgv, and check the gnu form:
    // a one-character field name takes a single dash and a longer name takes two;
    // PrintArgv separates name and value with a space where Argv writes a colon;
    // ToArgv appends the value as its own argv token; an array field repeats the name
    // per element; and args[0] is the bare command name, with no bin/ prefix.
    // An ArgvGnu command is external and resolves on PATH.  atf_unit ExecToArgvSyntax
    // asserts that against the real bash command.
    // void comptest_amc_ArgvGnu(); // atfdb.comptest:amc.ArgvGnu

    // Give a global ctype and a regular one an Argv cfmt, print the PrintArgv and
    // ToArgv bodies of both, and check that the value of a field with its own Print
    // function (an fconst field) prints through that function.
    // The parent argument collapses for the global; for the regular ctype it is the row
    // itself, with no const_cast.
    // void comptest_amc_ArgvGlobal(); // atfdb.comptest:amc.ArgvGlobal

    // Give amc command ctypes with fields of many shapes, and print the PrintArgv
    // bodies of FDb, Cmd and Flags and the ToArgv bodies of Cmd and Flags.  Check which
    // fields become command-line tokens and how each token reaches its value.
    // Tokens: a plain Val; a Val cloned in from a Base; an fconst Val and a Smallstr,
    // through their own Print functions; a Tary, through a cursor walk; and a
    // big-endian Val and a bitfield, through their Get accessors.
    // No token: the Global anchor and the Base anchor; the source word that a bitfield
    // lives in; and a Ptr, whose address ReadArgv could not take back.
    // void comptest_amc_ArgvField(); // atfdb.comptest:amc.ArgvField

    // Give fconsts to two fields of a global ctype, print state's ToCstr, Print and
    // SetStrptrMaybe and the bitfld mode's GetEnum, and check that the calls between
    // the fconst accessors pass no parent.
    // The golden pins ToCstr's GetEnum switch, Print's ToCstr call, SetStrptrMaybe's
    // SetEnum calls for short names and for names beyond 8 bytes, and GetEnum's Get
    // call through the bitfld member.
    // void comptest_amc_FconstGlobal(); // atfdb.comptest:amc.FconstGlobal

    // Pipe a universe to amc on stdin (-in_dir:-), query a function that only the piped
    // rows define, and check that amc prints it.
    // A caller composes a universe this way, as an acr_in dump plus extra rows, without
    // a temp file.  This universe has no side table, so the run prints no amc.sideload
    // notice.
    // void comptest_amc_StdinUniverse(); // atfdb.comptest:amc.StdinUniverse

    // Give a global ctype an unsigned and a signed numstr field, print each field's
    // Geti64 and GetnumDflt, and check that they call Getnum bare.
    // The golden pins both Geti64 arms (overflow-checked for the u64 numtype, and
    // plain) and GetnumDflt's body.
    // void comptest_amc_NumstrGlobal(); // atfdb.comptest:amc.NumstrGlobal

    // Give a global ctype a pmask, print one member's accessors and the filtered Print,
    // and check that the member accessors and the print filter call the pmask's bitset
    // accessors bare.
    // The golden pins the member's PresentQ, SetPresent and Set bodies and the filtered
    // Print.
    // void comptest_amc_PmaskGlobal(); // atfdb.comptest:amc.PmaskGlobal

    // Give a kafka codec a Bitfld field, print its KafkaEncode and KafkaDecode, and
    // check that encode reads the field through the Get accessor and decode stores a
    // temporary through the Set accessor.
    // The field has no direct member.  Decode picks the Set accessor by
    // NoDirectMemberQ, which is narrower than AssignViaSetQ because the codec's
    // presence bits follow the wire's null flag, and a pmask Set would mark a null
    // field present.
    // void comptest_amc_KafkaBitfld(); // atfdb.comptest:amc.KafkaBitfld

    // Give a kafka nullable array to a ctype whose pmask field is named field_mask, and
    // print KafkaEncode, KafkaDecode and the presence accessors.  Check that the
    // encoder's presence checks use the same derived name as the decoder's set side
    // (val_FieldMaskQ and val_SetFieldMask).
    // void comptest_amc_KafkaPmaskName(); // atfdb.comptest:amc.KafkaPmaskName

    // Give an optional fpbuf field to a ctype whose pmask field is named field_mask,
    // and print PbufEncode, PbufDecode, the field's Set and the presence accessors.
    // Check that both sides of the protobuf codec spell the name that the pmask field
    // derives, as in KafkaPmaskName: the encoder's guard reads val_FieldMaskQ, and the
    // decoder marks presence with val_SetFieldMask.
    // void comptest_amc_PbufPmaskName(); // atfdb.comptest:amc.PbufPmaskName

    // Give a bitfld an fpbuf on a ctype with a pmask, print PbufEncode, PbufDecode and
    // the field's Set, and check that the encoder reads the field through the Get
    // accessor and the decoder stores a temporary through the Set accessor.
    // The field has no member of its own.  The Set writes the slice of the source word
    // and leaves the pmask alone, so the decoder marks presence itself.
    // void comptest_amc_PbufBitfld(); // atfdb.comptest:amc.PbufBitfld

    // Give a bitfld an fpbuf on a proto3 ctype with no pmask, print PbufEncode,
    // PbufDecode and the field's Set, and check that the encode guard reads the field
    // through its Get accessor.
    // Presence is implicit, so the guard is the pbtype's default-value check, and Set
    // stores straight into the source word.
    // void comptest_amc_PbufBitfldNondflt(); // atfdb.comptest:amc.PbufBitfldNondflt

    // Give amc a repeated fpbuf field that is a pmask member, print PbufDecode and the
    // filtered Print, and check that the decoder calls SetPresent in both the packed
    // and the one-element-per-tag decode branch.
    // The print filter consults the same bit and would drop the decoded elements if the
    // bit stayed clear.
    // void comptest_amc_PbufRepeatedPmask(); // atfdb.comptest:amc.PbufRepeatedPmask

    // Give amc one message with each singular decode store shape and one with the
    // repeated controls, print both PbufDecode bodies, and check the store path that
    // each field takes.
    // A singular field decodes into its own member.  Under pb_type message that member
    // holds the earlier occurrence, so the nested decoder merges into it (pbt.Msg.bare
    // and .sub).  .bare and .computed carry no presence bit, so a dmmeta.fpbufalways row
    // declares each always written (amc.pbuf_presence refuses one without).  A pmask
    // member decodes in place and the decoder marks it present (.opt, .sub); storing through Set would copy the value on every occurrence.
    // Shapes with no member to decode into pay for a temporary: .slice (bitfld
    // accessors), .netval (byte-swapping pair) and .cond (Set moves the record between
    // fcond lists).  Only .computed seeds its temporary from the current value, because
    // it is both accessor-routed and a message, so Get is the merge's only way to see
    // the earlier occurrence.  pbt.Rep appends through Alloc in every branch, and
    // removes the element again when its decode fails.  Each store and presence mark
    // waits for a good decode.
    // void comptest_amc_PbufStore(); // atfdb.comptest:amc.PbufStore

    // Give a global ctype an Opt field, print the field's Print, and check that amc
    // rejects the field as amc.infinity_pool and that the Print body emitted beside
    // the error holds no bare (void); statement for the absent parent argument.
    // void comptest_amc_OptGlobalPrint(); // atfdb.comptest:amc.OptGlobalPrint

    // Give amc a base-1 numstr and a base-37 one, and check that amc reports
    // amc.bad_numstr for both fields, naming each.
    // Unary needs one digit per unit of value, and bases 37..94 have no character map.
    // void comptest_amc_BadNumstrBase(); // atfdb.comptest:amc.BadNumstrBase

    // Give amc three numstr fields whose min_len breaks a width contract, and check
    // that amc reports amc.bad_numstr for all three.
    // LnumStr9_U32's min_len is wider than the string.  LspaceStr100_U64's exceeds
    // SetnumMaybe's 64-character pad budget.  The signed LspaceStr6_I32's equals the
    // string length and leaves the sign no slot, so every negative value would fail.
    // void comptest_amc_BadNumstrMinlen(); // atfdb.comptest:amc.BadNumstrMinlen

    // Give amc numstr fields over numtypes that stand for no integer bltin, over names
    // that disagree with their numtype, and over wrappers with each combination of
    // conversions, and print LnumStr6_U32's Getnum and Geti64.  Check that amc reports
    // each bad numtype, each lying name and each missing conversion, and that the
    // controls draw no diagnostic.
    // double, float, u128, pad_byte and a plain struct ctype stand for no integer bltin.
    // Each falls back on the widest signed bounds, so a range comparison would never
    // reject.  One fdec field trips the same check.
    // A ctype name must not lie about the range its string holds: LnumStr6_I32 says I32
    // over a u32 numtype and LnumStr9_U64 says U64 over it; amc rejects a lie about sign
    // and about width alike.  LnumStr4_I16 says I16 over algo_lib.U32Cast, which wraps a
    // u32, so amc judges the u32 it stands for.  Controls: LnumStr7_U32, LnumStr6_U32,
    // LnumStrPlain (no token) and LnumStr7_I8 (false token under strict:N).
    // Getnum needs the dmmeta.cpptype constructor and Geti64 the dmmeta.fcast operator.
    // LnumStr6_U32 has both and is pinned; LnumStr8_U32 has the operator alone,
    // LnumStr10_U32 the constructor alone, LnumStr5_U32 neither.  LnumStr11_U32 wraps the
    // builtin two ctypes deep.  The eight bare builtins with truthful tokens are the
    // accepted edge.
    // void comptest_amc_BadNumstrNumtype(); // atfdb.comptest:amc.BadNumstrNumtype

    // Give amc numstr and smallstr fields whose pads cover the digits of each base, the
    // sign character and the NUL pad, and check that amc rejects each pad that reads back
    // as part of a number and passes each control.
    // amc judges an escaped pad by the byte it denotes.  A left-pad that is a nonzero
    // digit of the base strips leading value digits on read ('!' in base 95, 'c' in base
    // 36, '5' in base 10).  A right-pad that is any digit of the base divides the stored
    // value by a power of the base (NUL in base 256, ' ' in base 95, 'A' in base 36, '7'
    // in base 10).  A base-16 right-pad '\x30' is the digit zero and draws a rejection; a
    // base-95 left-pad '\0' is no digit and passes.
    // Four fields with no numstr row meet the smallstr right-pad check (amc.invalidpad),
    // which refuses the digit '3' and the escaped '\x30'; escaped 'A' and NUL pass.
    // A signed base-10 field left-padded with '-' loses the sign of negatives and is
    // rejected.  Controls: the same pad on an unsigned field or on the right; '+' on the
    // left of a signed field; a signed field left-padded with zero.  A signed numstr may
    // not use the NUL pad either, in any of its three spellings or at either end.  The
    // two rpascal fields are the strtype controls: they strip no pad.
    // void comptest_amc_BadNumstrPad(); // atfdb.comptest:amc.BadNumstrPad

    // Give amc rpascal strings of 255, 256 and 300 characters and a 300-character
    // right-padded string, and check that amc reports smallstr.toobig for the two long
    // rpascal strings and exits with 2.
    // An rpascal string stores its length in one byte, so 255 is the longest.  The
    // 255-character string and the right-padded string, which has no length byte, are
    // the controls.
    // void comptest_amc_BadSmallstrToobig(); // atfdb.comptest:amc.BadSmallstrToobig

    // Give amc a signed base-95 numstr and a signed base-256 one, and check that amc
    // rejects both fields with amc.bad_numstr.
    // '-' is a digit in both bases, so a stored digit string looks like a signed one.
    // Both fields left-pad with ' ' (digit 0 in base 95, digit 32 in base 256), so the
    // base-256 field draws a second rejection from the pad check.
    // void comptest_amc_BadNumstrSignedBase(); // atfdb.comptest:amc.BadNumstrSignedBase

    // Give one cpbuf ctype every illegal field number, and check that amc reports
    // amc.pbuf_field_number for each in one run.
    // Illegal: a duplicate within the ctype (identical decoder case labels); 0 (wire
    // tag 0 is reserved); 2^29 (overflows the tag and aliases another field); and
    // 19000 and 19999 (protobuf reserves 19000..19999).  18999 and 20000 are accepted.
    // void comptest_amc_BadPbufFieldNumber(); // atfdb.comptest:amc.BadPbufFieldNumber

    // Give one cpbuf ctype every arg and reftype shape that the pbuf codec fails to
    // compile against, and check that amc rejects each in one run.
    // The lib_pb codec accepts only the pbtype's argtype (string on a u32 fails).
    // pb_type message needs a cpbuf arg.  An Inlary field has no wire mapping.
    // pb_type enum needs an arg with an fconst-carrying i32 value field; one enum arg
    // has no value field and the other's is u8.
    // void comptest_amc_BadPbufArg(); // atfdb.comptest:amc.BadPbufArg

    // Give amc three fpbuf rows that ask for packed encoding, and check that amc
    // reports amc.pbuf_packed for the two where the protobuf format has none.
    // Those two are a singular field and a repeated field of a length-delimited
    // pb_type; the emitter would ignore both rows.  Packed on a repeated varint field
    // is legal and draws no report.
    // void comptest_amc_BadPbufPacked(); // atfdb.comptest:amc.BadPbufPacked

    // Give amc two fpbuf rows that would generate no wire code and a cpbuf ctype that
    // inherits a base, and check that amc reports each of the three.
    // The rows are on a field of a ctype with no cpbuf row (amc.pbuf_ctype) and on a
    // Base field, which emission never writes (amc.pbuf_reftype).  pbt.Msg2 is a cpbuf
    // ctype with a Base field, so the base's fields would be absent from its message
    // (amc.pbuf_base).
    // void comptest_amc_BadPbufNoCodec(); // atfdb.comptest:amc.BadPbufNoCodec

    // Give amc Thrift rows that the codec cannot read or write, and check that amc reports
    // each with its amc.thrift_% tag.
    // 1. pbt.Orphan has an fthrift field and no cthrift row (amc.thrift_ctype).
    // 2. pbt.Msg.a has id 0, outside 1..32767, and pbt.Msg.c repeats the id of pbt.Msg.b
    // (amc.thrift_id, twice).
    // 3. pbt.Msg.d is a Ptr, which has no wire form (amc.thrift_reftype).
    // 4. pbt.Msg.f is a u32 under thrifttype i32, pbt.Msg.g a struct whose arg has no cthrift
    // row, pbt.Msg.h an enum whose arg has no fconst i32 value (amc.thrift_arg, three times).
    // 5. pbt.Derived is a cthrift ctype whose base carries wire fields (amc.thrift_base).
    // void comptest_amc_BadThrift(); // atfdb.comptest:amc.BadThrift

    // Give amc four cpbuf ctypes, two with a valid syntax, one misspelled and one empty,
    // and print their PbufEncode.  Check that amc reports amc.pbuf_syntax for the
    // misspelling and the empty value, and that the two controls show what each
    // accepted syntax emits.
    // cpbuf.syntax names a row of dmmeta.pbsyntax, which says whether the syntax has
    // implicit presence.  amc reads a schema from -in_dir, so it rejects a value with
    // no row itself.  proto2 writes the scalar unconditionally; proto3 guards it with
    // the default-value test.
    // void comptest_amc_BadPbufSyntax(); // atfdb.comptest:amc.BadPbufSyntax

    // Give amc four singular pb_type:message fields and one repeated one, and check that
    // amc reports amc.pbuf_presence for the one the encoder could not leave off the wire.
    // An empty submessage is still bytes, so only a presence bit tells the encoder that a
    // submessage is unset.  pbt.Msg.bare has none, and an unset one would go out as a
    // present empty submessage.  The controls draw no report: .masked is a member of a
    // pmask, .always is named by dmmeta.fpbufalways, .items is repeated, and pbt.All.sub
    // sits on a pmask with no member rows, which takes every field of its ctype.
    // void comptest_amc_BadPbufPresence(); // atfdb.comptest:amc.BadPbufPresence

    // Give amc four ctypes that each declare a oneof, and check that amc reports
    // amc.pbuf_oneof for the three whose variants share no single pmask.
    // The encoder writes at most one variant only because a store into one variant
    // clears the presence bits of its siblings on the same pmask.  NoMask's variants
    // have no pmask, so every nonzero variant goes on the wire.  Split's variants sit on
    // two pmasks.  Half's pmask member list covers one variant only.  pbt.Msg, with
    // both variants on one pmask, is the control.
    // void comptest_amc_BadPbufOneof(); // atfdb.comptest:amc.BadPbufOneof

    // Give one cpbuf ctype each singular store shape and another the repeated
    // controls, and check that amc reports amc.pbuf_store for the three shapes with a
    // Get and no Set.
    // The decoder of a singular field with no member stores through the field's Set, so
    // a shape with no Set would call a function amc never writes.  Rejected: a cppfunc
    // with set:N, a substr and a falias.  Controls: an fbigend field, a bitfld, a
    // cppfunc with set:Y and a plain Val field.  The second ctype carries the repeated
    // controls, where the decoder appends through Alloc and a fldfunc element needs no
    // Set.
    // void comptest_amc_BadPbufStore(); // atfdb.comptest:amc.BadPbufStore

    // Give an fpbuf field a pb_type with no amcdb.pbtype row, and check that amc
    // reports amc.pbuf_type.
    // The row supplies the wire type and the codec binding.  Without it the encoder
    // would write the tag with no payload and the decoder would leave the value unread.
    // void comptest_amc_BadPbufType(); // atfdb.comptest:amc.BadPbufType

    // Give a u8 pmask nine member fields, and check that amc reports amc.pmask_width.
    // Nine presence bits overflow the pmask field's eight bits.
    // void comptest_amc_BadPmaskWidth(); // atfdb.comptest:amc.BadPmaskWidth

    // Give amc explicit pmaskfld_member rows, one per field kind that the membership
    // rule excludes, and check that amc reports amc.pmask_member for each row by name.
    // Excluded: a field of another ctype, the Global anchor, the pmask word itself, a
    // length field, a type field and a Base field.  None has a presence bit that the
    // pmask's parent struct could back.  An explicit row must pass the same validation
    // as an auto-populated member, and one row per cause keeps every arm of the rule
    // load-bearing.  The base declares the type field and the deriving ctype declares
    // the Base field, so Hdr and Msg carry those two, each with its own pmask.
    // The width check counts a rejected row's bit like any other, so the pmask is a u32
    // with five member rows, and the golden carries the membership diagnostics alone.
    // void comptest_amc_BadPmaskMember(); // atfdb.comptest:amc.BadPmaskMember

    // Give amc two ctypes that contain each other by value, one that contains itself,
    // and two bitfields over those cycles.  Check that amc reports each decimal
    // field's arg as amc.bad_numtype and ends the run at the circular definition.
    // No finite layout exists for such a cycle.  A decimal field asks for the arg's
    // numeric range before the size computation runs, and that walk through the chain
    // of single-Val ctypes would loop forever on a cycle.  The fixture holds both cycle
    // shapes: a ctype naming itself and a pair naming each other.
    // A bitfield asks the same walk two more questions: the type its accessors return
    // (its own arg) and the type its mask operations run on (its source field's arg).
    // A cycle in front of each still ends at the circular definition and raises no
    // internal error.
    // void comptest_amc_BadSizeCycle(); // atfdb.comptest:amc.BadSizeCycle

    // Give amc an Inlary of 65537 elements, each a 65536-byte fixed Inlary, and check
    // that amc reports amc.size_overflow.
    // The total byte size exceeds the i32 range that amc computes sizes in.
    // void comptest_amc_BadSizeOverflow(); // atfdb.comptest:amc.BadSizeOverflow

    // Give amc one fixed field of each shape after a Varlen field, and check that amc
    // reports amc.varlen_last for each field that declares a member of its own,
    // attributes it to the varlen field it follows, and exits nonzero.
    // The varlen data begins at the end of the struct, so writes through the varlen
    // accessors would clobber a trailing fixed member.
    // The golden is an accept/reject table.  amc reports a Val, a Ptr and a ZSListMT
    // (whose two list heads are members of the parent).  It passes a Bitfld, which
    // re-slices an earlier word; the fldfunc kinds (cppfunc, falias, substr), which
    // store nothing; Malloc, Global and Cppstack, which put no member in the struct;
    // and an Opt, which draws a comment line.  Count and Exec draw no report for the
    // declared field, and amc reports the Val children it generates (cnt_n and the
    // child_* rows).
    // The Opt claims the end of the fixed portion that the varlen data already claims,
    // so the golden carries its amc.trail_overlay row, and the absence of an
    // amc.varlen_last row pins the Opt as declaring no storage.
    // void comptest_amc_BadVarlenLast(); // atfdb.comptest:amc.BadVarlenLast

    // Give amc ctypes that pair Varlen and Opt fields in each way a ctype can declare
    // them, and check that amc reports amc.trail_overlay once per rejected ctype and
    // exits nonzero.
    // Varlen data and an optional trailing element both begin at the end of the fixed
    // portion and would overlay each other.  Only varlen fields carry the end offset
    // that lets one begin where another ends, so a ctype may claim that address once.
    // amc rejects Varlen with Opt in both orders, one ctype each, and a ctype with two
    // Opt fields.  A ctype with an Opt ahead of two varlen fields draws one row,
    // because only the first varlen field begins at the disputed address.
    // Each rejected ctype draws one diagnostic; the Opt is not also reported by the
    // rule that fixed fields may not follow a varlen field.  Controls: one Opt; one
    // Varlen; two Varlen fields (the second begins where the first ends); and neither.
    // The two-Varlen control has no pool instance, because the pool generator would add
    // a diagnostic for more than one varlen field.
    // void comptest_amc_BadVarlenOpt(); // atfdb.comptest:amc.BadVarlenOpt

    // Give a varlen ctype a non-varlen pool instance, and check that amc reports the
    // instance as amc.infinity_pool and exits nonzero.
    // The pool allocates fixed-size records, so the trailing varlen data has nowhere
    // to live.
    // void comptest_amc_BadInfinityPool(); // atfdb.comptest:amc.BadInfinityPool

    // Give amc a pool arg with a varlen field and no lenfld, print the pool's Delete,
    // and check that its length statement is well-formed, with no stray semicolon
    // inside the length expression.
    // The element count is an extern user function.
    // void comptest_amc_PoolVarlenExtern(); // atfdb.comptest:amc.PoolVarlenExtern

    // Give amc a pooled ctype whose fixed size plus lenfld extra is no multiple of the
    // lenfld scale, and check that amc reports amc.lenfld_scale.
    // Pool alloc stores len = (size + extra) / scale, which truncates, so the reader
    // reconstructs less than the pool allocated.
    // void comptest_amc_BadLenfldScale(); // atfdb.comptest:amc.BadLenfldScale

    // Give amc a pool-less message ctype whose fixed size is no multiple of the lenfld
    // scale, and check that amc reports amc.lenfld_scale.
    // The message constructor and the field default store the same truncating length
    // word, so the divisibility check covers message ctypes too.
    // void comptest_amc_BadLenfldMsgtype(); // atfdb.comptest:amc.BadLenfldMsgtype

    // Give amc a fixed-only ctype whose only length store is its Fmt* constructor (a
    // pnew row, no msgtype, no pool instance), and check that amc reports
    // amc.lenfld_scale.
    // The constructor's total is the fixed size and stores the same truncating word, so
    // the divisibility check covers pnew carriers too.
    // void comptest_amc_BadLenfldPnew(); // atfdb.comptest:amc.BadLenfldPnew

    // Give amc three lenflds with scale:0 on ctypes whose Opt fields consume the length
    // expression, and check that amc reports amc.lenfld_scale for every offender in
    // one run.
    // The reports accumulate, so the run continues past the first consumer.  MsgC adds
    // the pooled shape with a u64 length word, whose pool InsertMaybe raw-word bound
    // divides by the scale a whole gen step before gen_check_lenfld reports it.
    // Without its own scale test the run would die on SIGFPE.  The cloned base field
    // (FMsgC.len) reports the row a second time.
    // void comptest_amc_BadLenfldZeroScale(); // atfdb.comptest:amc.BadLenfldZeroScale

    // Give amc four message ctypes whose length field is u128, bool, char and u16, and
    // check that amc reports amc.lenfld_type for the first three in one run.
    // A length word needs a numeric range, which GetMinMax resolves only for the
    // fixed-width integers u8 through i64; otherwise range checks run vacuously and the
    // TS encoder omits its range guard.  u128 has no arithmetic amc can do, bool holds
    // no magnitude and char's signedness is the compiler's choice.  MsgOk over a u16
    // word draws no report, which shows that amc rejects the other three for their type.
    // void comptest_amc_BadLenfldType(); // atfdb.comptest:amc.BadLenfldType

    // Give a pooled pnew ctype a u8 lenfld with scale 4, and a second ctype a u32
    // lenfld with scale 1.  Print the pool's AllocExtraMaybe and both Fmt*
    // constructors, and check that every store of a run-time total guards the length
    // field's storable range as well as scale divisibility.
    // A total beyond the range would wrap mod 2^N and frame a shorter message than the
    // writer wrote.  AllocExtraMaybe bounds the addon by the range minus the fixed
    // portion as a compile-time ssizeof expression.  The Fmt* constructor refuses the
    // total with NULL, as the TS encoder's RangeError guard does.
    // MsgW has a u32 length field with scale 1, so amc emits no lenfld test.  Its
    // buffer is an Alloc with an int size argument, so the bound is the i32 maximum.
    // void comptest_amc_LenfldNarrow(); // atfdb.comptest:amc.LenfldNarrow

    // Generate TypeScript for two ctypes that share one u32 lenfld shape and differ in
    // whether the frame length is a compile-time constant, and check that only the
    // variable one's encoder carries a range guard:
    // 1. Make the output directories under the test's tempdir.
    // 2. Run amc from the checkout root with -out_dir under the tempdir, so the
    // derived-table acr child writes there too.
    // 3. Print both emitted TypeScript encoders from ts/gen/algo_lib_gen.ts.
    // MsgFix has a literal `length` that gen_check_lenfld has proven storable.  MsgVar
    // owns a varlen tail, so its length is a run-time sum and keeps the guard.
    // void comptest_amc_JsFixedFrame(); // atfdb.comptest:amc.JsFixedFrame

    // Give amc a TypeScript-projected ctype with a list in each form a Tary takes,
    // and check that each list is typed and imported as a Val of its element is:
    // 1. Make the output directories under the test's tempdir.
    // 2. Run amc from the checkout root with -out_dir under the tempdir.
    // 3. Print the imports and interfaces of ts/gen/algo_lib_gen.ts, then the
    // interfaces of ts/gen/other_gen.ts.
    // A Tary of a builtin number becomes number[].  A Tary of a ctype of the same
    // namespace becomes a list of its interface.  A Tary of a ctype in another
    // namespace that only a Tary reaches pulls it into the projection, writes its
    // module and imports its interface.  A Tary of a ctype that the JSON context maps
    // to a string becomes string[] and imports nothing.  A Tary of a packed ctype
    // becomes a list of its Json interface.
    // void comptest_amc_TsTary(); // atfdb.comptest:amc.TsTary

    // Give amc one varlen pool with InsertMaybe per cell of the addon-count rule, print
    // each pool's InsertMaybe and AllocExtraMaybe, and check that InsertMaybe computes the
    // addon count of an untrusted source struct in the i64 domain and bounds it.
    // A multiply in the length word's own type would wrap a huge corrupt value mod 2^N
    // into a small count that passes the negative-addon guard and reads past the source
    // message.  Widened arithmetic keeps the true total visible, and totals outside
    // [fixed size, i32 max] return NULL.  The widening is exact only while the word's range
    // fits u32, so amc first bounds a wider word by the largest value whose expanded total
    // fits the i32 frame-length domain.
    // The fixture has one pool ctype per cell, with accepted edges either side of u32's
    // max.  MsgU32 (scale 4), MsgI32 and MsgBit32 draw no bound; MsgBit33, MsgU64 (scale
    // 2) and MsgI64 (scale 8) draw one, which for a signed word rejects a negative stored
    // length first.  MsgNeg has extra -2 and MsgPos extra 4.
    // InsertMaybe reaches the allocation through the die-on-fail AllocExtra and
    // AllocExtraMaybe returns NULL, so the two must accept the same counts; the test
    // prints both for every pool.  The constant comes from the row type (msg6 and msg5 are
    // block pools whose row has a buffer member that the base lacks).
    // void comptest_amc_PoolInsertScale(); // atfdb.comptest:amc.PoolInsertScale

    // Give amc two Bitfld lenflds whose stores mask to the declared width, and check
    // that amc reports amc.lenfld_extra for both in one run, bounded by the
    // width-limited max.
    // MsgWidth (width 4, fixed size 20) stores at most 15, so the minimum frame's length
    // is unstorable.  MsgExtra (width 6, extra:252) stores at most 63, so no frame
    // length is representable.  A bound from the source word's full range would pass
    // both.
    // void comptest_amc_BadLenfldBitfld(); // atfdb.comptest:amc.BadLenfldBitfld

    // Give amc a u8 lenfld with extra:256, and check that amc refuses the schema at
    // generation time with amc.lenfld_extra.
    // Every value maps to a negative frame length.  Unrejected, the TS encoder's guard
    // bound maxval*scale - extra wraps in u64 and never fires.
    // void comptest_amc_BadLenfldExtra(); // atfdb.comptest:amc.BadLenfldExtra

    // Give amc two packed TypeScript ctypes whose fixed size plus lenfld extra falls
    // outside the length field's range, with no msgtype and no C++ alloc instance, and
    // check that amc rejects both in one run.
    // The TypeScript Encode is their only store site.  MsgLow (u32 lenfld, extra:-8,
    // fixed size 4) would wrap the minimal frame's length through setUint32.  MsgHigh
    // (u8 lenfld, extra:255, fixed size 4) would get a guard that throws on every
    // encode.
    // void comptest_amc_BadLenfldTs(); // atfdb.comptest:amc.BadLenfldTs

    // Give amc packed TypeScript ctypes with fields of each wire form, run it with
    // -out_dir:$tempdir, and check that amc names in one run every field that the
    // TypeScript codec cannot encode or decode, before it writes any file.
    // MsgBad carries three such fields, which shows the walk continues past the first: an
    // inlary of char, an inlary of a cstr ctype (projected as `string`), and a Smallstr.
    // Each other ctype adds one: MsgBadOpt, an Opt of the cstr ctype; MsgBadInlary, an
    // inlary of u8 with min:0 max:8, whose live count has no member; MsgBadVal, a Val of
    // a ctype that declares a Varlen; MsgBadValOpt, the same on a nested Opt tail;
    // MsgBadVarlen, a Varlen of the cstr ctype; MsgTagged, two inline arrays of char.
    // MsgNolen (two Varlen fields) and MsgNolenOpt (an Opt) have no length field to frame
    // the tail and draw amc.ts_lenfld.  MsgFixed, with no tail and no length field, is the
    // control.
    // MsgOk and MsgOpt carry the accepted side and draw no report.  MsgUnpacked (no pack
    // row) and MsgNojs (no ctypelang row) carry the offending inlary and draw no wire
    // refusal.
    // $tempdir holds no gen directories, so a generated file would report
    // amc.outfile_write; its absence asserts that check_ts runs before the first write.
    // void comptest_amc_BadTsWire(); // atfdb.comptest:amc.BadTsWire

    // Give amc three projected ctypes that no codec can write correctly, and check
    // that amc refuses each by name and exits with one error per refusal.
    // Msg, packed and projected into Rust, Go and Python, has a pointer member with no
    // wire form and draws amc.proj_wire.  The Python emitter would take the process
    // down with SIGSEGV on the pointer, so the exit code asserts that no emitter ran:
    // three refusals exit 3, and a crash exits 139.
    // Lenmsg has a length field that is a bitfield of a header word, as in
    // amc.LenfldBitfld.  A bitfield owns no slot, so a codec would write the length
    // over the next member, and amc reports amc.proj_lenfld.
    // Dflt carries two nested members with defaults.  Wrap wraps one u64, so its -1
    // lands on that scalar and is admitted.  Pair holds two scalars, so its default has
    // no single scalar to land on, and amc reports amc.proj_dflt.
    // void comptest_amc_BadProj(); // atfdb.comptest:amc.BadProj

    // Give amc two store-carrying ctypes whose fixed size plus lenfld extra falls
    // outside the length field's range, and check that amc rejects both in one run.
    // MsgLow (u32 lenfld, extra:-8, fixed size 4) stores a negative length that wraps
    // through the unsigned store.  MsgHigh (u8 lenfld, extra:255, fixed size 4) stores
    // 259, past the max, so the range guard bound falls below the fixed size and every
    // encode throws.
    // void comptest_amc_BadLenfldMinFrame(); // atfdb.comptest:amc.BadLenfldMinFrame

    // Give amc two packed TypeScript ctypes whose lenfld sits on a Bitfld field over a
    // raw header word, with no msgtype and no C++ alloc instance, and check that amc
    // accepts both with exit code 0.
    // This is header-like framing for an external payload.  The TS fixed walk emits no
    // store for a Bitfld lenfld, so the length words arrive from outside and the
    // schemas stay legal, though MsgIndiv (size 4, scale:8) is indivisible and MsgRange
    // (u8 lenfld, extra:252, size 4) has an unstorable minimum frame.
    // void comptest_amc_LenfldBitfld(); // atfdb.comptest:amc.LenfldBitfld

    // Give amc a packed message based on a private header ctype with no dmmeta.pack
    // row, and check that amc reports amc.back_pack and amc.what_the_pack, each
    // followed by the bare dmmeta.pack row that the message tells the author to
    // insert.
    // The namespace is itself pack:Y, so the unpacked header also draws the
    // namespace-level error.
    // void comptest_amc_MissingPack(); // atfdb.comptest:amc.MissingPack

    // Give amc a pmask field of 536870913 bytes, and check that amc generates the
    // schema without a diagnostic.
    // The bit count exceeds i32, which the struct size cap permits, so the bit-width
    // bookkeeping must not wrap.
    // void comptest_amc_PmaskGiantField(); // atfdb.comptest:amc.PmaskGiantField

    // Give amc csize rows with alignment 32 and alignment 6, and check that amc
    // reports amc.invalid_size for both.
    // Alignment 32 exceeds the headroom that the struct size cap reserves for RoundUp.
    // Alignment 6 is no power of two, so the rounding mask miscomputes.
    // void comptest_amc_BadCsizeAlignment(); // atfdb.comptest:amc.BadCsizeAlignment

    // Give amc a variable char inlary and a variable u8 inlary with min>0, and check
    // that amc reports amc.bad_inlary_min for both.
    // The string read sets the count to the input's length, which a short input puts
    // below min.  amc rejects the shape until floor semantics exist for it.
    // void comptest_amc_BadInlaryMin(); // atfdb.comptest:amc.BadInlaryMin

    // Give amc an inlary with min>max, and check that amc reports
    // amc.bad_inlary_minmax.
    // Init preallocates min elements against a capacity of max, so the first record
    // constructed would die at run time.
    // void comptest_amc_BadInlaryMinmax(); // atfdb.comptest:amc.BadInlaryMinmax

    // Give amc a variable inlary with fnoremove, and check that amc reports
    // amc.bad_inlary_fnoremove.
    // Setary, the separated-string read and Uninit empty the array through RemoveAll,
    // which fnoremove suppresses, so the code would call a function amc never emits.
    // void comptest_amc_BadInlaryFnoremove(); // atfdb.comptest:amc.BadInlaryFnoremove

    // Give amc Json cfmts over fields that no FmtJson branch covers, and check that amc
    // reports amc.badjsonfld for every offender in one run, through the accumulate
    // path.
    // The causes are a reftype that the walk has no branch for (a raw Smallstr field,
    // shown as a ctype's single datafld and among several), and a field type with
    // neither a Json print nor a String print (shown singular and repeated).
    // void comptest_amc_BadJsonFld(); // atfdb.comptest:amc.BadJsonFld

    // Give amc Json cfmts over fields of each kind, print every algo_lib FmtJson, and
    // check how each field reaches its node.
    // A field whose type carries a Json cfmt gets that type's FmtJson.  A field whose
    // type carries only a String cfmt prints into a string node.  A repeated field
    // becomes an array node with one element node per element, by the same two rules.
    // A ctype whose Json cfmt has printfmt:Raw and one data field prints as that field's
    // node, with no object wrapper; amc refuses Raw where no field inlines, so the
    // ctypes below that print an object keep printfmt:Auto.
    // Computed is where the two field selectors could disagree: its only data field is
    // a Val, so amc elides the object wrapper, yet its other field is a repeated
    // fldfunc, which the array branch would emit an array node into.
    // The remaining ctypes carry a print filter, which prints a field only when its
    // bit is set.  PmFilter shows the three member forms, each inside a test of its
    // bit; its presence mask is a data field, so it has no Raw form.  In PmInlJson and
    // PmInlPrint the mask is a bitfield of the one data field, which carries a filter
    // bit, so they have no Raw form either, and print the field as an object member
    // under its test, through its type's FmtJson and Print respectively.  PmInlJson's second bitfield
    // prints no node, so amc opens no test around it.  PmInlFree names its member
    // explicitly, which leaves the data field off the mask, so under printfmt:Raw it
    // inlines as with no filter.
    // void comptest_amc_JsonFld(); // atfdb.comptest:amc.JsonFld

    // Give amc a Json cfmt on a base-derived ctype and on a bitfield-carrying ctype,
    // print both FmtJson bodies, and check that amc generates both schemas without a
    // diagnostic.
    // Neither the Base field nor the Bitfld field prints: the base's cloned fields
    // print as object members, and the bitfield's bits travel in the printed source
    // word.
    // void comptest_amc_JsonBaseBitfld(); // atfdb.comptest:amc.JsonBaseBitfld

    // Give amc Json cfmts over the whole rendering table, print every FmtJson, and
    // check how each field renders and that no field name collides with a local of
    // the walk.
    // A field renders through its type's Json cfmt when the type has one, otherwise as
    // a string that holds what its Print writes.  An array field renders as a JSON
    // array of elements rendered the same two ways.  A record on a single data field
    // renders as that field's own node.  AryPlain, AryElem, ValPlain and ValElem are
    // the four single-field cells; Rec holds the two array cells beside a plain value.
    // RecName is the naming control: each field bears the name of a local that the walk
    // declares.  A local takes its field's name plus one role suffix, "_node" for the
    // field's node and "_ary" for its element span.  The record's own node is objnode,
    // which no suffix produces.  So the fields "objnode", "x_field" and "y_ary" each
    // reach for the right local, and the body declares each once.  The field "object"
    // pins the other side: the record's node is objnode, so a field may be named
    // "object".
    // void comptest_amc_JsonAry(); // atfdb.comptest:amc.JsonAry

    // Give amc Json cfmts on global ctypes and on ctypes whose one data field carries
    // no data, print every FmtJson, and check that each body holds the ctype's data
    // fields and calls a global's accessors with no parent.
    // The Global anchor field is the singleton instance and carries no data.  Anchor,
    // Derived and Presence each have one data field with no data of its own (a Global,
    // a Base and a presence mask), so the walk emits no member and each must still
    // return an empty object, never a null node.  One ctype per cause keeps every arm
    // of that rule load-bearing.
    // The FDb ctype also carries the repeated fields, which reach their elements
    // through the field's own Getary, called with no parent: a Tary whose element type
    // prints as a string, a Tary whose element type has a Json cfmt, and an Inlary.
    // GlobAry, a second global ctype with one Tary beside the anchor, pins the collapse
    // apart from FDb's other members.
    // void comptest_amc_JsonGlobal(); // atfdb.comptest:amc.JsonGlobal

    // Give a single-file universe a Ptrary, an fcurs request for its cursor and no
    // amcdb.tcurs rows, and check that amc reports amc.bad_fcurs and then
    // amc.missing_tcurs and exits with their count.
    // check_fcurs flags the request first, and the cursor generator reports the missing
    // tcurs row and keeps generating, so the run accumulates both errors.
    // void comptest_amc_BadMissingTcurs(); // atfdb.comptest:amc.BadMissingTcurs

    // Give a single-file universe a bitset field and no amcdb.tcurs rows, print the
    // bitset's NBits and bitcurs functions, and check that amc emits NBits and no
    // bitcurs cursor.
    // The tcurs row carries the dflt flag, so without it amc cannot know that bitcurs
    // is request-only, and emits no cursor without a dmmeta.fcurs request.  NBits
    // proves that generation ran.
    // void comptest_amc_CursUnrequested(); // atfdb.comptest:amc.CursUnrequested

    // Give amc field defaults that name the containing instance, print the Init of
    // Rec, Msg and Ptr, and check that each reference retargets to the emitting
    // context's instance name, in both C++ spellings of that instance.
    // The object spelling *this becomes the instance itself, so Msg Init assigns
    // ssizeof(parent).  The pointer spelling this becomes its address, parenthesized,
    // so this->pad binds to the whole expression: Ptr Init assigns (&parent)->pad.  An
    // identifier that merely starts with the same characters (*thisvalue) survives
    // verbatim; Rec's and Ptr's defaults each carry it beside a real reference.
    // void comptest_amc_DfltRetarget(); // atfdb.comptest:amc.DfltRetarget

    // Run amc from a directory with no bin/acr, as outside a checkout, and check that
    // amc reports amc.table_write and fails.
    // The acr subprocess that rewrites the ctypelen, dispsig, tracefld, tracerec and
    // userfunc tables fails to start, and exit 0 would leave those tables unwritten.
    // The command cds into the tempdir, so the relative bin/acr resolves nowhere, and
    // creates out's gen directories so only the acr failure is under test.
    // void comptest_amc_TableWriteAcrFail(); // atfdb.comptest:amc.TableWriteAcrFail

    // Point amc at an -out_dir that is a regular file, and check that amc reports
    // amc.outfile_write naming each path and fails.
    // amc cannot create the gen directories under a file, so every output-file write
    // fails, and exit 0 would leave the generated code missing.
    // void comptest_amc_OutfileWriteFail(); // atfdb.comptest:amc.OutfileWriteFail

    // Run amc -e with EDITOR=false, so that its acr -e child exits 1, and check that
    // amc reports amc.edit and fails loudly before regenerating anything.
    // Reading the nonzero exit as an edit that modified files would regenerate over an
    // unchanged schema, so amc skips the phases that read the input set.  The command
    // cds into the tempdir and symlinks bin and data from the checkout, so the
    // relative bin/acr spawn and acr's data load resolve while every write stays in the
    // tempdir.
    // void comptest_amc_EditFail(); // atfdb.comptest:amc.EditFail

    // Give a FAST template a presence mask named nullable, and check that the codec
    // calls the presence accessors that the pmask rows generate:
    // 1. Print Msg's FastEncode and FastDecode.  Check that the message's presence
    // reads through Value_NullableQ and writes through nullable_qSetBitVal, and
    // that the state record's masks, assigned and present, keep their accessors.
    // 2. Rename the FastState presence mask to seen, and add a second template and a
    // namespace zz with a type-encoded cfast.  Check that amc reports
    // amc.fast_state once and exits 1.
    // amc names the presence accessors after the pmask row: its field name prefixes the
    // whole-word bitset accessors and its funcname spells the per-field ones.  A codec
    // that spelled the names itself would work only for a mask named pmask.  The FAST
    // codec tells the two pmasks of the namespace's FastState record apart by name, so
    // a renamed mask leaves it no accessor to call.  The missing row belongs to the
    // namespace, so two templates, each with an encoder and a decoder, draw one report.
    // The other two namespaces draw none: one holds no cfast ctype, and zz holds one
    // encoded as a type, which needs no state pmask.
    // void comptest_amc_FastPmaskName(); // atfdb.comptest:amc.FastPmaskName

    // Give amc one ctype per argv strfmt over the same three fields, print the
    // prototypes of their argv accessors, and check which accessors each strfmt
    // generates.
    // Argv gets the two printers; the ToCmdline convenience, which prefixes bin/ and
    // inherits the verbosity flags; the NArgs token-count table; and the ReadArgv
    // parser that the namespace ReadArgv delegates to.  ArgvGnu gets the two printers
    // alone, so its read:Y buys no command-line reader.
    // void comptest_amc_ArgvAccessor(); // atfdb.comptest:amc.ArgvAccessor

    // Give amc fconsts across stores of each width and sign, spelled in each form of a C++
    // integer literal, and check that amc reports amc.fconst_range by name for each value
    // that the field's store fails to hold, stating the range that the store holds.
    // The symbol reaches the field through the generated Set, which masks a bitfield
    // store.  Rejected: a value past the bits (2000 in ten bits); past the arg type (300
    // in a u8); past a signed arg type's maximum (2147483648 in an i32); a negative on an
    // unsigned store; a negative on bits that drop a signed arg type's sign.
    // amc reads the value as the compiler reads a C++ integer literal.  0377 is octal 255
    // and fits a u8; 0400 is 256 and does not.  A u/U/l/L suffix changes nothing.  Sign
    // and magnitude are separate, so an unsigned 64-bit store holds 0xffffffffffffffff
    // and an i32 store rejects -0x80000001.  A magnitude past 64 bits fits no store and
    // is reported against the widest.
    // Controls draw no report: the values at each store's edges; every spelling that is
    // no whole integer literal (a shift, an arithmetic expression, trailing text, a
    // character literal, a name only the compiler resolves, a binary literal); a string
    // field's values; and the mask of a flag on the top bit of a signed word.
    // void comptest_amc_BadFconstRange(); // atfdb.comptest:amc.BadFconstRange

    // Give amc one bitfield per declared width, each with fconsts at and past its
    // edge, and check that amc bounds each fconst by its field's width, reports the
    // widths out of bounds, and ends the run at the first width the accessors refuse.
    // A bitfield's Set masks the store to the declared width, so amc builds the range
    // for an fconst value by shifting a u64 by that width.  The width is a signed
    // schema argument and this check runs before the accessors refuse it, so it can be
    // any value.  Widths one to sixty-three each carry the widest value their bits
    // hold (no report) and a value past it (a report).  Width sixty-four masks no bit,
    // so the arg type's maximum draws no report.  amc reports the widths negative,
    // zero and sixty-five (of a u128 source field) as out of bounds, naming the field.
    // The value 1 on each draws no range complaint, because a width that names no bits
    // bounds no value.  The bitfield accessors end the run at the first width they
    // refuse, which is the last line of the golden.
    // void comptest_amc_FconstBitfldWidth(); // atfdb.comptest:amc.FconstBitfldWidth

    // Feed amc -fixpad an in-memory record whose rows put a byte before each wide member, and a value
    // type with the same shape, and check the rows it prints.
    // 1. Write ftst.FRec: key u32, flag bool, wide u64, mid u32, tag u8, wide2 u64.
    // 2. Write ftst.Rec, a value type: flag bool, wide u64.
    // 3. Check that amc prints FRec's rows with acr.rowid: key stays first as the primary key, the
    // u64 rows follow, then mid, then the bytes, each class in row order.
    // 4. Check that amc prints nothing for Rec, which keeps its rows, and no report.
    // void comptest_amc_Fixpad(); // atfdb.comptest:amc.Fixpad

    // Feed amc -fixpad an in-memory record with a Userinit row between wide and narrow rows, and check
    // that no row crosses it, since Init calls the Userinit at its row and it may set the rows before.
    // 1. Write ftst.FRec: key u32, flag bool, mid u64, init u8 with a Userinit, tag u8, wide u64.
    // 2. Check that amc prints key, mid, flag, init: the rows before the Userinit row, packed, with it last.
    // 3. Check that amc prints wide, then tag: the rows after it, packed.
    // void comptest_amc_FixpadUserinit(); // atfdb.comptest:amc.FixpadUserinit

    // -------------------------------------------------------------------
    // cpp/atf_comp/apm.cpp
    //

    // Run apm -e -dry_run from a tempdir that holds no temp/ subdirectory, and check
    // that apm prints the plan, exits 0 and leaves no temp/ behind (apm.no_script).
    // A dry run skips running the plan, so it must work without a writable transaction
    // script.  The test uses -e because its whole plan is one acr command; an update
    // computes its plan from files under temp/ and a dry run of one writes them.
    // The test reaches apm and the schema through $topdir, so it reads the real data/
    // and writes nowhere near it.  The package comes from test/apm/one_package.ssim.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_apm_DryRun(); // atfdb.comptest:apm.DryRun

    // Run apm's update chain once per step, failing that one step each time, and check that
    // the update stops at the failed step:
    // 1. Link data/ in from the checkout, and write stubs for the children into the
    // test's own bin/.  The stub chosen as the fate fails; the others hand the call on.
    // 2. Run the control, which fails no step, and check that it prints a five-record
    // plan and exits 0.
    // 3. Run the update with -dry_run from the test's tempdir once per step, and check
    // apm's exit code, the diagnostic the failed step printed, and the plan's size.
    // 4. Flip the package's key on dmmeta.ns:apm to exclude:Y and run the control again.
    // Check that the plan deletes no row the package no longer holds.
    // An update is a chain of steps (two sandbox checkouts, two record reads, one
    // three-way merge, three file-list reads).  Each step's output goes to a file that a
    // later step reads, and the redirect truncates it, so a failed child leaves an empty
    // file; an empty "theirs" would delete every record.  apm finds a child at bin/ or on
    // PATH, so the stubs count calls in a tempdir file, and the acr stub fails only the
    // first call, which reads the whole record database.
    // void comptest_apm_UpdateFate(); // atfdb.comptest:apm.UpdateFate

    // Run an apm transaction whose script meets each fate in turn, and check that apm
    // exits with the script's own exit code:
    // 1. Symlink data/ from the checkout root into the test's tempdir.
    // 2. For each of exit 0, 1, 127 and 255, write a bin/acr shim that exits with that
    // code, run apm -e, and check that the exit code comes back unchanged.
    // 3. Write a shim that sends SIGTERM to its parent, the bash running the plan, and
    // then closes its output and sleeps.  Run apm -e, and check that apm exits 143.
    // The caller reads the script's exit code as the machine-readable result.  waitpid
    // reports exit 1 as status 256 and a SIGTERM kill as status 15, the same word that
    // exit(15) produces, so apm decodes the status before it becomes its own exit
    // code.  143 is the shell convention of 128 plus the signal number.  Exit 0 and
    // exit 255 are the controls.
    // The -e plan runs bin/acr relative to the current directory, so a shim under the
    // test's bin/ chooses the fate.  The signalling shim outlives its parent and
    // inherited the harness's output pipe, so it closes its copy before it sleeps.
    // The run works from the test's tempdir and -e writes only under temp/.
    // void comptest_apm_TransactionExit(); // atfdb.comptest:apm.TransactionExit

    // Scan hand-written sources for the records that their code names, and check what
    // apm carries and what -check reports:
    // 1. Build a small data directory in the tempdir from test/apm/srcscan_pkg.ssim and
    // links into data/.
    // 2. Write srcscan.cpp, which compares against dmmeta_Reftype_reftype_Val, calls
    // dmmeta::Reftype_Print, and mentions two other reftype constants only in a
    // comment and a string.
    // 3. Write srcmixed.cpp, which defines the comptest functions of apm.DryRun and
    // apm.SrcScan and calls apm.UpdateFate's from a body.  Between the two
    // definitions stands a raw string literal that holds a quote and a {.
    // 4. Run apm srcref -showrec, where package srcref takes srcscan.cpp with ref:Y.
    // Check that it gains the Val row and the ctype, and neither of the other two
    // rows.
    // 5. Run apm srcbare -check, where package srcbare takes the file alone, and check
    // that it reports both records as dangling (apm.dangling).
    // 6. Run apm srcmixed -check, where package srcmixed builds atf_comp and carries
    // DryRun and UpdateFate.  Check that it reports srcmixed.cpp as mixed
    // (apm.mixedfile): one record carried, one missing.  The scan skips the raw
    // string whole, so the second definition still counts as one.
    // A hand-written source references each record whose generated symbol its code
    // names.  The call to UpdateFate's function is a use, so UpdateFate counts on
    // neither side.
    // void comptest_apm_SrcScan(); // atfdb.comptest:apm.SrcScan

    // Select rows of a table by a field term in a package key, and check what each
    // key takes:
    // 1. Stand up a tree in the test's tempdir with the checkout's schema tables and
    // the three packages of test/apm/keyterm_pkg.ssim.
    // 2. Show the records of package termsel, whose key takes the fields of
    // apmtest.Rec that are arrays.  Check that it takes b and c, and leaves a.
    // 3. Run apm -check on termbad, whose term misspells its field, and on termlit,
    // whose literal key names a row that its term rules out.  Check that each
    // key reports apm.emptykey.
    // void comptest_apm_KeyTerm(); // atfdb.comptest:apm.KeyTerm

    // Link a file the package leaves out from a section the projection regenerates
    // and from a section written by hand, and check that apm -check reports the
    // second link alone:
    // 1. Stand up a tree in the test's tempdir with the checkout's schema tables and
    // package regen of test/apm/regenlink_pkg.ssim, which carries doc.md and the
    // dev.mdsection row that marks its Commands section as regenerated.
    // 2. Write doc.md with one link to target.md under Commands and one under
    // Description, and list target.md as a file regen does not carry.
    // 3. Run apm -check on regen.  Check that it reports the link on the
    // Description line and passes over the one under Commands.
    // void comptest_apm_RegenLink(); // atfdb.comptest:apm.RegenLink

    // Push a package that maps a file of this tree to another path of its projection, and
    // check what the origin holds and what apm -check reports:
    // 1. Stand up the tree of package pkg (ApmPkgTree).
    // 2. Push package pkg into a fresh origin, and log the exit code, every tracked file
    // and the origin's package rows.  Check that the mapped file lands at AGENTS.md,
    // that both of pkg's files go out at their own paths, that txt/README.md stays
    // base's, and that the origin marks pkg current and base not.
    // 3. Write the origin's README.md as the regenerate stage would, commit, drop the
    // mapping and push again.  Check that the push deletes AGENTS.md and keeps README.md.
    // 4. Give the definitions three faults: a mapping whose source is not in the tree, a
    // mapping onto a path the package carries from its own keys, and two carried
    // packages mapping different files to one path.  Check that apm -check exits 1 and
    // reports each.
    // A push of pkg carries base too, and the origin's abt_md copies pkg's front page to
    // README.md.
    // void comptest_apm_Pkgfile(); // atfdb.comptest:apm.Pkgfile

    // Build package pkg from a commit other than HEAD with apm -build -ref, and from the tree
    // as it stands without -ref, and check that each build holds its own source:
    // 1. Stand up the tree of package pkg (ApmPkgTree), give pkg the stubs bin/amc,
    // bin/update-hdr, bin/atf_ci, bin/abt_md and bin/ai that the regenerate and build
    // stages run in the build repository, and a stub bin/abt that logs its directory and
    // arguments to temp/abt.log, and make the tree a git repository.
    // 2. Commit txt/pkg/README.md as "one", then as "two", then write "three" and leave it
    // uncommitted.
    // 3. Run apm pkg -build -ref:HEAD~1.  Check that it exits 0, that the build repository
    // holds "one", that its commit says "Build pkg from <HEAD~1>", that its gitinfo
    // row names HEAD~1, and that the tools stage ran the tree's abt in temp/apm-src.
    // 4. Run apm pkg -build.  Check that the build repository holds "three", that its commit
    // names HEAD marked -dirty, that its gitinfo row names HEAD, and that the tools stage
    // ran the tree's abt in the tree.
    // void comptest_apm_BuildRef(); // atfdb.comptest:apm.BuildRef

    // -------------------------------------------------------------------
    // cpp/atf_comp/aqlite.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_aqlite_CompileOptions(); // atfdb.comptest:aqlite.CompileOptions
    // void comptest_aqlite_Constraints(); // atfdb.comptest:aqlite.Constraints
    // void comptest_aqlite_ErrorHandling(); // atfdb.comptest:aqlite.ErrorHandling
    // void comptest_aqlite_Joins(); // atfdb.comptest:aqlite.Joins
    // void comptest_aqlite_Number(); // atfdb.comptest:aqlite.Number
    // void comptest_aqlite_PatternMatching(); // atfdb.comptest:aqlite.PatternMatching
    // void comptest_aqlite_Performance(); // atfdb.comptest:aqlite.Performance
    // void comptest_aqlite_Smoke(); // atfdb.comptest:aqlite.Smoke

    // -------------------------------------------------------------------
    // cpp/atf_comp/atf_cmdline.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_atf_cmdline_Bare(); // atfdb.comptest:atf_cmdline.Bare
    // void comptest_atf_cmdline_Debug(); // atfdb.comptest:atf_cmdline.Debug
    // void comptest_atf_cmdline_Help(); // atfdb.comptest:atf_cmdline.Help
    // void comptest_atf_cmdline_Minimal(); // atfdb.comptest:atf_cmdline.Minimal
    // void comptest_atf_cmdline_MinimalExec(); // atfdb.comptest:atf_cmdline.MinimalExec
    // void comptest_atf_cmdline_Rich(); // atfdb.comptest:atf_cmdline.Rich
    // void comptest_atf_cmdline_RichExec(); // atfdb.comptest:atf_cmdline.RichExec
    // void comptest_atf_cmdline_Sig(); // atfdb.comptest:atf_cmdline.Sig
    // void comptest_atf_cmdline_Verbose(); // atfdb.comptest:atf_cmdline.Verbose
    // void comptest_atf_cmdline_Version(); // atfdb.comptest:atf_cmdline.Version

    // -------------------------------------------------------------------
    // cpp/atf_comp/atf_comp.cpp
    //

    // Return the part of LINE, a line a process printed, that holds its tuple.  A line
    // of a named logcat carries the logcat ahead of the tuple, as "warn: ", and a line
    // printed with amscat carries the process id ahead of that, as "<proc>: ".  Skip
    // up to two such prefixes, each a word of identifier characters, '-' and '.'
    // followed by ": ", so a filter keyed on a tuple head finds the head whichever
    // logcat and process printed the line.  A tuple's own head is followed by two spaces
    // or ends the line, so a prefix is never mistaken for one.
    strptr LinePrefixSkip(strptr line);

    // Return the part of LINE, a captured line, that holds its tuple.  A captured line
    // names the process that emitted it ahead of the tuple, as "acr -> "; skip that, then
    // the prefixes LinePrefixSkip skips.
    strptr LineTuple(strptr line);

    // Append the lines of RUN to OUT in sorted order, and empty RUN.  A run is a
    // handful of lines, such as the exits of one node's modules or the words of a
    // model's answer, so the selection sort, quadratic in the run, stays cheap.
    void FlushSorted(tempstr &run, algo::cstring &out);

    // Run every selected comptest and report how many passed.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:atf_comp

    // Open comptests in the editor by a SQL-style pattern and by -cijob, and check that -e
    // opens exactly the selected tests.  Each run works in a copy of the dataset under the
    // test's directory, with its own acr temp file, and the editor is a script that
    // prints the comptest records it was given, or, for the whole selection, whether the
    // names it was given are the names of the comptests of the dataset that a cijob runs.
    // 1. Run atf_comp amc_BadCascdelXref -e; check that the editor gets
    // amc.BadCascdelXref, which the pattern selects with `_` matching the dot.
    // 2. Run atf_comp acr.EditFile% -cijob:none -e; check that atf_comp refuses the
    // empty selection and the editor never runs.
    // 3. Run atf_comp % -e; check that the editor gets exactly the comptests that a cijob
    // runs, all named in one pattern.
    // void comptest_atf_comp_EditSelect(); // atfdb.comptest:atf_comp.EditSelect

    // Write a log under the tempdir, sub/proc.log, and a data file beside it, data.bin, and
    // record one check.  The atf_comp tests run this test in a nested atf_comp, and its
    // cijob none keeps it out of every other run.
    // void comptest_atf_comp_Subject(); // atfdb.comptest:atf_comp.Subject

    // Record one check.  It is the run after atf_comp.Subject in the atf_comp tests, a
    // test that a -maxerr stop leaves out.
    // void comptest_atf_comp_SubjectNext(); // atfdb.comptest:atf_comp.SubjectNext

    // Fail a run of atf_comp.Subject in a nested atf_comp, and check that its evidence
    // outlives the next run and that -keepfail bounds it.
    // 1. Run atf_comp.Subject against a wrong golden; check that the fail line names an
    // evidence directory and the mismatch line its diff.log.
    // 2. Check that the evidence directory holds out.log with the subject's check, diff.log
    // and run/sub/proc.log, the tempdir's log, and leaves out data.bin.
    // 3. Run it again; check that the first directory still holds its out.log beside the
    // second.
    // 4. Run it with -keepfail:1; check that one directory stays, the newest.
    // 5. Fail both subjects in one run with -keepfail:1; check that both directories stay,
    // since a run never deletes the evidence its own fail lines name.
    // void comptest_atf_comp_FailEvidence(); // atfdb.comptest:atf_comp.FailEvidence

    // Start a shell that forks a sleep into its own process group, write the sleep's pid
    // to sleep.pid, and wait on it; the subject of atf_comp.KillReap, which kills the
    // atf_comp running it.
    // void comptest_atf_comp_HangOrphan(); // atfdb.comptest:atf_comp.HangOrphan

    // Kill a nested atf_comp with SIGKILL in the middle of a test, and check that the
    // processes the test started end with it, though no harness is left to stop them.
    // 1. Run atf_comp.HangOrphan in a nested atf_comp; wait for its sleep.pid.
    // 2. Check that the sleep runs.
    // 3. Kill the nested atf_comp with SIGKILL.
    // 4. Check that the sleep ends within 10 seconds, long before the test's 30-second
    // budget, so atf_comp's death, not the deadline, ended it.
    // void comptest_atf_comp_KillReap(); // atfdb.comptest:atf_comp.KillReap

    // Leave a sleep in a session of its own holding the output of a shell that outlives
    // the test's budget, and write the sleep's pid to hold.pid; the subject of
    // atf_comp.EndAtBudget.
    // void comptest_atf_comp_HoldPipe(); // atfdb.comptest:atf_comp.HoldPipe

    // Run atf_comp.HoldPipe, whose output a sleep in its own session holds for 40 seconds,
    // and check that the run ends at the subject's 2-second budget.
    // 1. Run atf_comp.HoldPipe in a nested atf_comp; check that it fails.
    // 2. Check that the run took under 25 seconds, so the holder did not keep it open.
    // 3. Kill the holder.
    // void comptest_atf_comp_EndAtBudget(); // atfdb.comptest:atf_comp.EndAtBudget

    // Pass atf_comp.Subject in a nested atf_comp with and without -keeptemp, and check what
    // stays of its tempdir.
    // 1. Run atf_comp.Subject; check that it passes and its tempdir is gone.
    // 2. Run it with -keeptemp; check that the tempdir stays with sub/proc.log.
    // 3. Check that neither run made an evidence directory.
    // void comptest_atf_comp_PassDelete(); // atfdb.comptest:atf_comp.PassDelete

    // Stop a nested atf_comp at -maxerr, and check that it names the runs it left out and
    // fails.
    // 1. Run atf_comp.Subject%, both subjects, with atf_comp.Subject failing and -maxerr:1;
    // check that atf_comp.SubjectNext is reported unrun and counted in the report.
    // 2. Run both, passing, with -maxerr:0, which stops after the first run; check that the
    // run exits 1 and reports atf_comp.SubjectNext unrun.
    // 3. Run both, passing, with the default -maxerr; check that nothing is unrun and the
    // run exits 0.
    // void comptest_atf_comp_MaxerrUnrun(); // atfdb.comptest:atf_comp.MaxerrUnrun

    // Read a long line through ProcEval, and check the bound on the line length.
    // 1. Print a line of 100000 zeros; check that ProcEval returns it whole.
    // 2. Print a line of 5000000 zeros, over the 4 MiB bound; check that ProcEval fails
    // with atf_comp.line_too_long.
    // void comptest_atf_comp_LineLimit(); // atfdb.comptest:atf_comp.LineLimit

    // -------------------------------------------------------------------
    // cpp/atf_comp/atf_cov.cpp
    //

    // Run atf_cov over profile data that gcov refuses, and check that atf_cov names the
    // failed gcov command and reports the directory lost:
    // 1. Create bad.d holding one x.gcda that is garbage, so gcov refuses it and the
    // notes file beside it, exits 2 and produces no .gcov.
    // 2. Install a stand-in gcov that refuses every file the way GNU gcov does.
    // 3. Run atf_cov with -mergepath:$tempdir/bad.d, and check that it exits 1.
    // 4. Read its stderr back from a file, and check that the atf_cov.gcov_fail line
    // carries exit:2 and the lines gcov printed about x.gcda and x.gcno.
    // 5. Check that the atf_cov.merge line reports
    // n_gcda:1  n_gcov:0  n_fail:1  success:N.
    // The test reads stderr from a file because the harness drops every output line
    // that names a .gcda.  It uses a stand-in because LLVM's gcov on macOS words its
    // refusal differently and exits 0 on a file it fails to read.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_atf_cov_GcovFail(); // atfdb.comptest:atf_cov.GcovFail

    // Run atf_cov over a gcov report whose hit count exceeds the u32 hit field, and check that
    // the line still counts as hit:
    // 1. Create cov.d holding one x.gcda, and install a stand-in gcov that writes, beside each
    // .gcda it is given, x.gcov: cpp/atf_cov/atf_cov.cpp line 1 run 4294967296 times and
    // line 2 never.
    // 2. Run atf_cov with -mergepath:$tempdir/cov.d -gcov -ssim, and check that it exits 0.
    // 3. Check the line counts it wrote for the file: line 1 holds hit:4294967295, the most
    // the field holds, and line 2 hit:0.
    // void comptest_atf_cov_HitMax(); // atfdb.comptest:atf_cov.HitMax

    // -------------------------------------------------------------------
    // cpp/atf_comp/bash2html.cpp
    //

    // Convert a line holding a lone ESC before an img tag, and check that the tag
    // comes out escaped as text.
    // 1. Pipe the line through bash2html; keep the one body line of the page.
    // 2. Check that the body reads `ESC &lt;img`, with no live tag.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_bash2html_Escape(); // atfdb.comptest:bash2html.Escape

    // -------------------------------------------------------------------
    // cpp/atf_comp/credd.cpp
    //

    // Drive the store without a daemon, and check each change that credd takes or
    // refuses:
    // 1. Add a token of kind nosuch to an empty store, and check that credd refuses
    // it and writes no file of the store.  Add token gl with password pw1, and check that
    // this first change sets the master password.  List the store as a table, as ssim and as
    // json.
    // 2. Add a github token with the permission bogus, add gl a second time, add a
    // token with no kind, and add a token whose secret is on the command line.
    // Check that credd refuses each, since it checks a token's permissions against
    // its kind and takes a name once.
    // 3. Show gl, and check that credd refuses to show a secret with no daemon.
    // 4. Run -check with a long window and with a short one, and check that it finds
    // what expires.
    // 5. Add an aws credential, remove gl, and check that a second remove of gl fails.
    // 6. Change the password to pw2 with -passwd, which asks for the old one.  Check
    // that pw1 then fails to open the store and pw2 opens it.
    // 7. Dump what the files hold, and dump it as json.  Check that the json form has
    // one array per table, and that credd refuses -dump -format:text.
    // 8. List the store's files, and check that the removed row is gone from them.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_credd_Store(); // atfdb.comptest:credd.Store

    // Wait until the credd daemon of the scenario's home, $HOMEDIR, answers -status,
    // which it does once its socket is bound.  A daemon that never answers within 200
    // tries fails the test with what the last -status printed.
    void WaitCredd();

    // Run the credd daemon, and check that it serves tokens, survives a bad peer and a bad
    // reload, feeds its agent and follows links:
    // 1. Add token gl, and start credd -daemon in the foreground with the password in its environment.
    // 2. Show gl; check the daemon opens it.  Show nope; check it refuses the unknown token.
    // 3. Send a request from a peer that closes before it reads the reply; check the daemon goes on answering.
    // 4. Put a row of an unknown kind in the store and ask for a reload; check the daemon refuses
    // it and goes on serving gl.
    // 5. Make key k1 with -keygen, and add key k2 from a file.  Check both reach the agent at the
    // reload the command line sends.  Remove k1; check it leaves the agent.
    // 6. Link gli-mr to gl.  Check credd refuses a link to gli-mr and to an absent target, that
    // gli-mr answers with gl's secret, and that credd refuses to remove gl while a link points at it.
    // 7. Check that credd refuses to renew key k2 from the token file.  Renew gli-mr from stdin; check gl shows the renewed secret.
    // 8. Remove gli-mr and gl, and run -stop.  Check the daemon exits 0 and both sockets are gone.
    // -stop ends the daemon and the agent with it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_credd_Daemon(); // atfdb.comptest:credd.Daemon

    // Race credd -start and credd -daemon on one store, and check that one daemon wins
    // and every other credd stands down without touching its sockets:
    // 1. Add credential gl, which creates the store.
    // 2. Hold the store's lock and run credd -start under it.  Check that it prints
    // credd.starting, exits 0, and that no daemon answers.
    // 3. Run three credd -start at once.  Check that one prints the daemon's status and
    // that the other two stand down, as credd.starting or credd.running.
    // 4. Run credd -daemon.  Check that it prints credd.starting and exits 1, and that
    // the daemon still answers with gl.
    // 5. Run -stop.  Check that the store's lock is free and that both sockets are gone.
    // lock.pl takes the store's lock as a daemon does, says whether it took it, and
    // runs its command while it holds the lock.
    // void comptest_credd_Race(); // atfdb.comptest:credd.Race

    // Run the daemon that a service host runs, with -nostore, and check that it serves
    // what -seed sends over its socket and writes no table that holds a secret:
    // 1. Start credd -nostore -daemon with no password anywhere, and check its status and
    // that it runs no agent.
    // 2. Seed key ci, and check that the agent socket appears and the key reaches the agent.
    // 3. Seed ci again from another key, and check that the agent holds the new key
    // alone.
    // 4. Seed a file that holds no key, and check that the seed exits 1 and that the
    // agent still holds what it held.
    // 5. Seed ci under another kind, seed an empty file, and seed an unknown kind.
    // Check that each seed exits 1.
    // 6. Run -add, and check that credd refuses it outright.
    // 7. Seed an openai credential of two lines from a pipe with -src:-, and check that
    // -show answers with both lines.
    // 8. Check that the store holds no cred.ssim with content (no secret on disk).
    // 9. Stop the daemon, and check that it exits 0 and that both its sockets are gone.
    // 10. Start the daemon again, seed ci so it starts an agent, and kill it with SIGKILL,
    // which gives it no chance to stop its agent.  Check that the agent exits on its own.
    // A -nostore daemon reads and writes no store and serves only credentials that
    // arrive over its socket.  A refusal is a reply, so the exit code is what a caller
    // reads, and every refused seed exits 1, or a job would believe it had an identity.
    // Honoring -add would write the store that -nostore exists to avoid.
    // void comptest_credd_Nostore(); // atfdb.comptest:credd.Nostore

    // Walk a home with the guided path -add:%, add single files with -add:<file>, and check
    // what credd offers, takes and refuses:
    // 1. Write a home with gli.ssim (two token records, a record naming no server, an unparsed
    // line), an aws *.token file, a binary *.token file, a plain key and a passphrase-protected key.
    // 2. Add the plain key's public half with no password; check credd refuses it and writes no store.
    // 3. Walk the home.  Take one gli record, the aws token and the plain key; decline the other
    // record.  Check that the locked key fails on a wrong passphrase, and that the walk passes
    // over the binary file and, with a line, the record naming no server.
    // 4. Walk again; check the walk skips what the store holds and takes the locked key with the right passphrase.
    // 5. Write a token file, a key file and a suffixless token file.  Add each with -add:<file>; check credd offers it.
    // 6. Check that credd refuses an empty file, an option meant for -add:<name>, and a public key.
    // 7. Walk a third time.  Check the walk adds the declined record and drops its token from
    // gli.ssim, while the record bound in step 3 keeps its own.
    // 8. Add a file opening with the github prefix; check credd offers it as a github token.
    // 9. List the store, and print gli.ssim and the directory.  Check gli.ssim gains a binding
    // line and keeps its token, in the form an older gli reads.
    // void comptest_credd_Import(); // atfdb.comptest:credd.Import

    // Mint credentials that the tree declares, with no server to mint them at, and
    // check what -mint prints, takes and refuses:
    // 1. Write a tree under $tempdir/data that declares four credentials: bot, a group
    // token acting as developer with two scopes; pat, a personal token; norole, a
    // group token with no role; and acct, a group token that the test gives no
    // group.
    // 2. Mint bot and pat.  Check that -mint prints the steps a person follows, with
    // the name, role and scopes filled in, and takes the token per -src.
    // 3. Mint bot again, then ghost, norole and acct.  Check that credd refuses a name
    // already taken, a name the tree does not declare, a group token with no role,
    // and one with no group.
    // 4. List the store, and renew bot.  Check that -renew names the role the tree
    // gives bot.
    // The store holds no gitlab token to ask with, so -mint prints the steps.
    // void comptest_credd_Mint(); // atfdb.comptest:credd.Mint

    // -------------------------------------------------------------------
    // cpp/atf_comp/gcache.cpp -- Comptests for gcache
    //

    // Set the modification time of FILE under the tempdir to Backdate(), 2020-01-01.
    void BackdateTemp(strptr file);

    // Run gcache -enable on a cache directory that does not exist, wrapping the command
    // true, and check that gcache reports the missing directory and exits 1.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_gcache_CacheDirFail(); // atfdb.comptest:gcache.CacheDirFail

    // Restore a coverage cache hit with one half of the pair unwritable, and check that
    // gcache leaves neither half fresh on its own and fails the run:
    // 1. Publish x.cpp compiled with --coverage.
    // 2. Hold x.o with a directory, compile again, and check that the run exits 1 and
    // the state of x.gcno.
    // 3. Hold x.gcno with a directory, compile again, and check that the run exits 1 and
    // the state of x.o.
    // 4. Free both paths and compile again, and check that the pair restores and the
    // run succeeds.
    // void comptest_gcache_CoverageRestoreFail(); // atfdb.comptest:gcache.CoverageRestoreFail

    // Forge each kind of broken coverage entry, and check that gcache counts it as a
    // miss, compiles again and republishes the entry:
    // 1. Publish x.cpp compiled with --coverage.
    // 2. Per stage, forge one entry kind, mark x.gcno, remove x.o and compile.  Check
    // that the object is non-empty and the marked x.gcno is gone.
    // 3. WHOLE: leave the entry as published, and check that it reports a hit.
    // 4. Forge the notes half truncated away, an offset that describes an empty object
    // half, a bare .o under the coverage key, fewer bytes than the offset itself, and
    // the key held by a directory.  Check that each reports a miss.
    // 5. AGAIN: compile once more, and check that it reports a hit.
    // void comptest_gcache_CoverageBlobMiss(); // atfdb.comptest:gcache.CoverageBlobMiss

    // Compile through gcache with g++ under each spelling of the coverage flags and to
    // each kind of object name, and check which compiles get the coverage cache format:
    // 1. Compile x.cpp under --coverage, -coverage, -ftest-coverage, -fprofile-arcs and
    // no coverage flag.
    // 2. Compile x.cpp with --coverage to x.obj and to foo.
    // 3. GCHNAME: compile h.hpp with --coverage to h.hpp.gch.
    // Check that each compile's first run misses and the second hits, and that the notes
    // come back exactly for the compiles that write them.
    // void comptest_gcache_CoverageFlag(); // atfdb.comptest:gcache.CoverageFlag

    // Hit the cache in both formats over targets that are absent, backdated or
    // identical, and check that every file a hit writes carries the time of that hit:
    // 1. Publish x.cpp as a bare object.
    // 2. BAREABSENT: remove x.o and compile.
    // 3. BARESAME: backdate x.o to 2020 and compile over the same bytes.
    // 4. Publish x.cpp with --coverage.
    // 5. COVNONOTES: backdate x.o, remove x.gcno and compile.
    // 6. COVSAME: backdate x.o and x.gcno to 2020 and compile over the same bytes.
    // 7. PUBSAME: publish y.cpp with -frandom-seed=t, backdate its entry to 2020, and
    // publish it again under -force.  Check that the bytes stay the same and the
    // entry's time moves past the backdate.
    // In steps 2, 3, 5 and 6 check that the report says hit:Y and that each file the hit
    // writes is newer than the backdate.
    // void comptest_gcache_HitMtime(); // atfdb.comptest:gcache.HitMtime

    // Combine independent failures in one gcache run, and check that the exit code sums
    // them:
    // 1. CLEAN: compile x.cpp with --coverage, and check that the run exits 0.
    // 2. Hold the -install marker cache/.keep with a directory.
    // 3. MARKER: run -install with the command true, and check that the run exits 1.
    // 4. MARKER_CMD: run -install with the command `false`, and check that the run
    // exits 2.
    // 5. MARKER_RESTORE: hold x.o with a directory, compile with -install, and check
    // that the run exits 2.
    // 6. CMD: free the marker, run -install with the command `false`, and check that
    // the run exits 1.
    // 7. HIT: compile again, and check that the run exits 0.
    // void comptest_gcache_ExitCodeCount(); // atfdb.comptest:gcache.ExitCodeCount

    // Plant entries that no compile can use, an entry of no bytes or a directory at an
    // entry's path, and check that gcache misses on them in both formats and that the
    // cleanup plants none:
    // 1. RECREATE: publish an entry, delete it and run -gc.  Check that the cleanup
    // leaves the path absent.
    // 2. REFRESH: publish an entry, backdate it past the retention window and run -gc.
    // Check that the cleanup moves the entry's time up.
    // 3. PCHREFRESH: plant a file where a precompiled header would sit, rewrite the log
    // so its lines name it, backdate it past the retention window and run -gc.
    // Check that the cleanup keeps it.
    // 4. EMPTYHIT: publish an entry, truncate it and compile.  Check that the compile
    // misses, compiles, and republishes an entry with bytes.
    // 5. EMPTYCOV: do the same in the coverage format, and check that the compile misses.
    // 6. DIRBARE: put a directory at a bare entry's path and compile.  Check that the
    // compile misses and the publish takes the path back, and that the next build
    // with the same key hits.
    // 7. DIRCOV: do the same in the coverage format.
    // 8. NOPUBLISH: compile to e.o, a symlink to /dev/null, and check that gcache
    // publishes no entry for it.
    // 9. CONTROL: hit an ordinary entry that has bytes.
    // void comptest_gcache_EmptyEntry(); // atfdb.comptest:gcache.EmptyEntry

    // Run the cleanup on a cache with an entry and an empty hash directory, and check that
    // it deletes entries and keeps every directory, the one a compile in flight made included:
    // 1. Publish x.cpp, and make the empty hash directory cache/ef/01, as CachedFile does
    // before a compile.
    // 2. CLEAN: run -clean, and check that the entry is gone and both directories stay.
    // 3. GC: run -gc, and check that the empty directories stay.
    // 4. REPUBLISH: compile x.cpp again, and check that the entry is back.
    // void comptest_gcache_CleanKeepsDirs(); // atfdb.comptest:gcache.CleanKeepsDirs

    // Compile through test/gcache/cc under every spelling of the coverage flags that
    // gcache recognizes, and check which spellings select the coverage cache format:
    // 1. Compile each spelling twice, with the object and notes removed in between.
    // 2. Check that the first run misses and the second hits.
    // 3. Check that the notes are present after the hit for the four spellings that
    // write notes, and absent for the two -fprofile-arcs spellings and the plain
    // compile.
    // void comptest_gcache_CoverageSpelling(); // atfdb.comptest:gcache.CoverageSpelling

    // Compile one source in directory a, then in b, sharing one cache, and check that a
    // coverage entry serves the directory that wrote it while a bare entry serves every
    // directory:
    // 1. Install the cache from a and from b.
    // 2. Compile x.cpp without a coverage flag in a and then in b, and check that b
    // hits off a's entry.
    // 3. Compile x.cpp with --coverage in a and then in b, and check that b misses.
    // 4. Check that b's object names b's own directory in its profile name (cov_b_name).
    // 5. Compile with --coverage in a again, and check that it hits.
    // void comptest_gcache_CoverageCwd(); // atfdb.comptest:gcache.CoverageCwd

    // Fail each setup step of -install, -enable and -disable, and check that gcache
    // reads each step's status, prints `done` only after all of them, and leaves the
    // link as it was when it refuses a request:
    // 1. NODIR: run -install with a cache directory under nofile, a regular file.
    // Check that the marker write reports the failure once and the run exits 1.
    // 2. LINKDIR: put a directory where the .gcache link goes, and run -install.  Check
    // that gcache reports the link failure with its errno and exits 1.
    // 3. DISABLEDIR: run -disable on that directory.  Check that gcache reports one
    // gcache.error and exits 1.
    // 4. CONTROL: clear the way and run -install.  Check that it says `done`, exits 0
    // and leaves the link.
    // 5. BADDIR: run -enable on a directory that does not exist.  Check that the run
    // exits 1 and the working link is still there.
    // 6. DISABLE: run -disable, and check that it removes the link and exits 0.
    // 7. REDISABLE: run -disable again, and check that it exits 0.
    // void comptest_gcache_InstallFail(); // atfdb.comptest:gcache.InstallFail

    // Run gcache -install over a cache whose names hold the wrong modes, and check
    // that it gives each the mode gcache writes:
    // 1. Make a cache with a digest directory at 0700, entries at 0600, 0775 and 0200
    // (no read bit), a link that names nothing, and a link to directory outside (0700) that
    // holds a file at 0600.
    // 2. Run -install.  Check that it exits 0, that every directory is 2775 and every
    // entry 0664, that the links are still there, and that outside and its file
    // keep their modes.
    // 3. Plant -dir linked as a link to outside and run -install -dir:linked.  Check that it
    // exits 1, that outside keeps its mode and gets no .keep, and that .gcache still
    // names cache.
    // void comptest_gcache_InstallMode(); // atfdb.comptest:gcache.InstallMode

    // Compile two units that include a header marked with __gcache_pragma_pch_preprocess
    // first, and check that gcache precompiles the header once and every such unit
    // reuses it:
    // 1. BUILD: compile p.cpp on an empty cache.  Check that the object misses, that
    // gcache builds the header (pch_hit:N), pch_source names it, and the .gch is
    // present.
    // 2. REUSE: compile q.cpp, a different unit with the same header first.  Check that
    // the object misses and the header hits.
    // 3. HIT: compile p.cpp again, and check that gcache serves the object and consults
    // no header.
    // 4. FORCE: compile p.cpp under -force.  Check that gcache rebuilds the header into
    // the same entry that BUILD wrote (force_entry).
    // 5. WAIT: compile r.cpp, whose new header the driver holds, and s.cpp, which
    // includes the same header, meanwhile.  Check that s.cpp's compile waits on the
    // header's lock and then uses the header r.cpp's compile built (pch_hit:Y).
    // void comptest_gcache_Pch(); // atfdb.comptest:gcache.Pch

    // Run gcache under clang, through test/gcache/cc linked as clang++, and check that
    // it files no object for a source that changed while it compiled:
    // 1. Compile x.cpp twice, and check that the object names x.cpp and the second
    // compile hits.
    // 2. Compile edit.cpp, which the driver edits during the compile, twice, and check
    // that both compiles miss.
    // void comptest_gcache_ClangSource(); // atfdb.comptest:gcache.ClangSource

    // -------------------------------------------------------------------
    // cpp/atf_comp/jkv.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_jkv_ArrayFill(); // atfdb.comptest:jkv.ArrayFill
    // void comptest_jkv_ReverseSmoke(); // atfdb.comptest:jkv.ReverseSmoke

    // Ask jkv to write $tempdir/notadir/out.json, where a regular file stands in place
    // of the parent directory, and check that jkv names the file and the errno and exits
    // non-zero.
    // A tool that writes its output file has to check the write, or a full disk leaves no
    // output while the tool reports success.  The blocking file fails the write under any
    // filesystem state or privilege level.
    // void comptest_jkv_WriteFail(); // atfdb.comptest:jkv.WriteFail

    // Run jkv in the tempdir, which holds no data/ directory, and check that it
    // converts a json file there to key-value lines and exits 0.
    // jkv reads no ssim data, so it runs from any directory.
    // void comptest_jkv_AnyDir(); // atfdb.comptest:jkv.AnyDir

    // Give jkv key-values whose values are not json, and check that it refuses each:
    // 1. Run jkv -r with a:blah, a bare word, on the command line, and check that it
    // exits 1 naming jkv.badval and the key-value.
    // 2. Run jkv -r with a:1x, a number with text after it, and check the same.
    // 3. Feed jkv -r a file whose second line has no colon, and check the same.
    // void comptest_jkv_BadValue(); // atfdb.comptest:jkv.BadValue

    // Print field names that hold path characters, and nested arrays, and read
    // them back:
    // 1. Write a json file with the field names Content-Type, x.y, a:b, q"r, -n
    // and the empty name, and an array nested in an array.
    // 2. Run jkv on the file, and check that each such name prints as a json
    // string and the nested array prints one index per level.
    // 3. Feed that output to jkv -r, and check that the json it prints equals the
    // file's own.
    // 4. Run jkv -r on key-values that continue a quoted path with ., - and an
    // empty key, and check the json it builds.
    // 5. Run jkv -r on a quoted name with a bad escape, one with text after its
    // closing quote, and one that no quote closes, and check that jkv refuses
    // each.
    // void comptest_jkv_FieldName(); // atfdb.comptest:jkv.FieldName
    // void comptest_jkv_Smoke(); // atfdb.comptest:jkv.Smoke

    // Print long multi-line strings as heredocs and read them back, and check
    // which strings keep the escaped form:
    // 1. Write a json file whose field a is a string of four lines over 500
    // bytes, one line being EOF and the last empty, field b a short string of
    // three lines, and field c a long string with a carriage return.
    // 2. Run jkv on the file, and check that a prints as a heredoc ended by EOF1,
    // and b and c print escaped after ::.
    // 3. Feed that output to jkv -r, and check that the json it prints equals the
    // file's own.
    // 4. Feed jkv -r a heredoc that no line ends, and check that jkv refuses it.
    // 5. Pass jkv a command-line string of two lines and a command-line heredoc,
    // and check that each keeps all its lines.
    // void comptest_jkv_Heredoc(); // atfdb.comptest:jkv.Heredoc

    // -------------------------------------------------------------------
    // cpp/atf_comp/mdbg.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_mdbg_OutOfOrderArgs(); // atfdb.comptest:mdbg.OutOfOrderArgs
    // void comptest_mdbg_Smoke(); // atfdb.comptest:mdbg.Smoke
    // void comptest_mdbg_SmokeBreak(); // atfdb.comptest:mdbg.SmokeBreak
    // void comptest_mdbg_SmokeBreak2(); // atfdb.comptest:mdbg.SmokeBreak2

    // -------------------------------------------------------------------
    // cpp/atf_comp/orgfile.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_orgfile_Hash(); // atfdb.comptest:orgfile.Hash
    // void comptest_orgfile_MoveByDate(); // atfdb.comptest:orgfile.MoveByDate
    // void comptest_orgfile_Dedup(); // atfdb.comptest:orgfile.Dedup
    // void comptest_orgfile_DedupPathregx(); // atfdb.comptest:orgfile.DedupPathregx
    // void comptest_orgfile_MoveNoop(); // atfdb.comptest:orgfile.MoveNoop
    // void comptest_orgfile_ConsumeInput(); // atfdb.comptest:orgfile.ConsumeInput
    // void comptest_orgfile_MoveDot(); // atfdb.comptest:orgfile.MoveDot

    // -------------------------------------------------------------------
    // cpp/atf_comp/proc.cpp
    //

    // Set test variable and add to Replscope
    void SetVar(strptr name, strptr value);

    // Return S with every $-variable of the running test replaced by its value:
    // $tempdir is the test's directory, $bindir the build under test, and `$$`
    // stands for one dollar sign.  The result carries no trailing newline, because a
    // substituted value is a command, a message or an environment variable, and a
    // newline breaks every path a test builds under such a directory.
    tempstr Subst(strptr s);

    // Return S quoted for bash, with each dollar sign doubled, so a command that goes
    // through Subst passes S to the shell as it is.  strptr_ToBash writes S bare when
    // every character is quote-safe, '...' when only spaces are not, and $'...' otherwise;
    // doubling turns the $ of $'...' into $$, which Subst passes on as $.
    tempstr ShQuote(strptr s);

    // Return S quoted for bash with its $-variables left for Subst to fill in: the
    // dollar sign that opens strptr_ToBash's $'...' quoting is doubled, so it reaches
    // bash, and every other dollar sign stays as written.  Write a shell dollar sign
    // inside S as $$.  A bare or '...' quoted S comes back as strptr_ToBash writes it.
    tempstr ShQuoteVar(strptr s);

    // Return S with each dollar sign doubled, so that Subst passes it on as written: a NATS
    // subject such as `$JS.API...`, or a value already quoted for the shell.
    tempstr Literal(strptr s);

    // Return the path of FILE inside the running test's tempdir; an absolute FILE
    // is returned as it is.
    tempstr TempPath(strptr file);

    // Export the environment every test of this tree is run under, as the
    // atfdb.testenv table states it.  Each row names a variable and a value, which
    // goes through $-substitution, so a comptest that starts a cluster points it at the
    // test's own directory.  SLOW says the run is instrumented, which is when a row
    // marked slowonly applies, so startup graces stay out of the goldens.
    void SetTestenv(bool slow);

    // Append LINE to the test log, which the run compares with the comptest's golden
    // file.  With -v, also print it.  A test logs a verdict it computed, such as a
    // count or a Y/N, this way, because a process's raw output carries values that
    // differ from run to run.
    void Log(strptr line);

    // Set the environment variable NAME to VALUE for every process the test starts
    // from here on, and log it as `# setenv NAME:VALUE`.  VALUE is logged as the
    // test wrote it, so the golden shows `$HOMEDIR` and the process sees the
    // $-substituted path.  The first SetEnv of a name always logs, and a repeat with
    // the same value logs nothing while the environment holds its substitution.  A
    // SetVar that moves the substitution makes the repeat log again.  ClearEnv
    // restores the harness's own value.
    void SetEnv(strptr name, strptr value);

    // Remove the environment variable NAME from the environment of every process
    // the test starts from here on, and log it as `# unsetenv NAME`.  ClearEnv
    // restores the harness's own value.
    void UnsetEnv(strptr name);

    // Forget every SetEnv and UnsetEnv of the test and put the harness's own
    // environment back, logging `# clearenv` when there was anything to forget.
    // The harness calls it after every test's step, whether the step returned or
    // threw, so the wait, the comparison and the capture run in its own environment.
    void ClearEnv();

    // Record the start of the test stage NAME in the log, as `# stage NAME`, so a
    // reader of the golden can tell one run of the tool from the next.
    void Stage(strptr name);

    // Record a fact the test established in C++ in the log, as `# check NAME:VALUE`,
    // beside the lines the processes printed, so the golden pins it.
    void Check(strptr name, strptr value);

    // Return how many lines of TEXT, each trimmed, the SQL regex REGX matches whole,
    // which is the count `grep -c` prints.  REGX takes the form CheckMatch reads, so
    // `%pat%` counts the lines that hold PAT and `pat%` the lines that start with it.
    // `\%` in REGX matches a percent sign.
    int CountMatch(strptr text, strptr regx);

    // Return the position of the first element of ARY, which holds strings in ascending
    // byte order, that is not less than VALUE: where VALUE goes to keep the order, and
    // where an equal element already sits.  A test sorts what it records, so the golden
    // holds one order on every host.
    i64 SortedPos(algo::StringAry &ary, strptr value);

    // Insert VALUE into ARY, which holds strings in ascending byte order, where SortedPos
    // puts it, after any equal elements' first.  The order stays ascending.
    void InsertSorted(algo::StringAry &ary, strptr value);

    // Record each distinct line of TEXT that REGX matches whole, trimmed and in
    // sorted order, as `# check NAME:<line>`, and return how many lines it recorded.
    // REGX is an SQL regex in the form acr reads: `%` matches any run, `_` any
    // character, and `(a|b)` either branch.  This is the C++ form of
    // `| grep | sort -u`; a test that expects no line checks the count.
    int CheckMatch(strptr name, strptr text, strptr regx);

    // Record each line of TEXT that the SQL regex REGX matches whole, in the order TEXT
    // holds them and with their repeats, as `# check NAME:<line>`, and return how many
    // lines it recorded.  REGX takes the form CheckMatch reads and is matched against
    // the trimmed line, while the line is recorded as it stands apart from its trailing
    // space, so the golden keeps its indentation.  This is the C++ form of `| grep` on
    // output whose order and repeats the test pins, such as the stanzas of a generated
    // config; CheckMatch is the form of `| grep | sort -u`.
    int CheckLines(strptr name, strptr text, strptr regx);

    // Record the state of FILE, a path under the tempdir, as `# check NAME:<state>`:
    // `present` for a regular file holding bytes, `empty` for one holding none,
    // `directory` for a directory, and `absent`.
    void CheckFile(strptr name, strptr file);

    // Return the lines of TEXT that the SQL regex REGX does not match whole, each as
    // it stands and ended by a newline.  REGX takes the form CheckMatch reads, and
    // each line is trimmed before the match.  This is the C++ form of `grep -v`: the
    // test drops the lines it does not assert, then states the rest with CheckMatch
    // or writes them with WriteSsimText.
    tempstr DropMatch(strptr text, strptr regx);

    // Return the contents of the files in FILES, a space-separated list of paths,
    // $-substituted and one after the other.  This is the C++ form of `cat FILES`
    // that feeds a pipe: the test reads its fixture files and hands the text to
    // DropMatch or WriteSsimText.
    tempstr ReadFiles(strptr files);

    // Return TEXT with the value of every attribute NAME replaced by MASK, one line
    // at a time.  An attribute is a word `NAME:value` that starts a line or follows
    // a space, and its value runs to the next space.  Every other byte stays as it
    // is.  This is the C++ form of `sed 's/NAME:[^ ]*/NAME:MASK/'`, for a value that
    // differs from run to run in a line that atfdb.unstableattr does not cover.
    tempstr MaskAttr(strptr text, strptr name, strptr mask);

    // Make the directory TO, $-substituted, a fresh copy of the directory FROM, and
    // log the step as `# copy FROM TO`.  A test that edits a copy of data/ starts each
    // stage from a fresh one, so no stage sees the rows an earlier one added.
    void CopyDir(strptr from, strptr to);

    // Write the ssim row ROW into the database under the directory DIR with acr, as
    // one step of the test that ends when acr has written it.  ACTION is the acr
    // option that says how: -insert adds the row, -update sets the attrs it names on
    // the row with its key.
    void WriteSsimRow(strptr dir, strptr action, strptr row);

    // Write the ssim rows TEXT, one per line, into the database under the directory
    // DIR with acr -replace, as one step of the test that ends when acr has written
    // them.  A test loads its fixture this way, from files checked in beside it.  The
    // rows go to acr as written, with no $-substitution, and the log holds their count
    // rather than the rows, since the golden would only repeat the fixture files.
    void WriteSsimText(strptr dir, strptr text);

    // Record LINE, a line the test selected from FILE, in the log as `FILE -> LINE`,
    // with the fields atfdb.unstableattr names masked, so a golden pins a fragment
    // of a file without pinning the whole file.
    void Excerpt(strptr file, strptr line);

    // Record, in the order FILE holds them, each line of FILE that the SQL regex REGX
    // matches whole, each as an Excerpt.  REGX takes the form CheckMatch reads.  This
    // is the C++ form of `grep` on a file whose line order the test pins.
    void ExcerptMatch(strptr file, strptr regx);

    // Return the pids of the children of process PID, space-separated, as `ps`
    // lists them; empty when PID has none, is gone, or is no pid at all (0 or less).
    // A test names a process it did not start through its parent, never by a pattern
    // over every process on the machine.  A pid of 0 answers nothing because kill(0)
    // signals the caller's own process group.
    tempstr PsChildren(i32 pid);

    // Return the pid of the process PROC runs, the program its command line names:
    // PROC's own pid when bash exec'd the program, or else the child of PROC's shell
    // that runs program NAME.
    i32 ProcProgramPid(atf_comp::FProc &proc, strptr name);

    // Return the state letter of process PID as ps prints it -- R running, S
    // sleeping, T stopped, Z exited and unreaped -- or an empty string when PID is
    // gone.
    tempstr PsState(i32 pid);

    // True when process PID has ended: gone, or exited and not yet reaped.
    bool PidGoneQ(i32 pid);

    // Return the pid of the first descendant of process PID, nearest first, that
    // runs program NAME (algo_lib::GetProcName), or 0 when none does.
    i32 PsFind(i32 pid, strptr name);

    // Spawn the shell command CMD, $-substituted, and return its process.  KEEP,
    // when not empty, is a `|`-separated list of line prefixes: ProcRead skips a line
    // that starts with none of them, so the golden omits values that differ from run
    // to run, such as a rate.  The start line records KEEP.
    atf_comp::FProc &ProcStart(strptr cmd, strptr keep = "");

    // Write SCRIPT, one shell line per line, to NAME.sh in the test's tempdir and
    // start bash on it from the tempdir; return the process.  Each line is logged as
    // `# NAME.sh: <line>` before the start, with its $-variables unreplaced, so the
    // golden reads the same on every machine.
    atf_comp::FProc &ScriptStart(strptr name, strptr script);

    // Run SCRIPT as ScriptStart does, check that it exits with EXPECTED_EXIT, and return
    // everything it printed on stdout and stderr.  The log holds the script's lines, the
    // start, the quiet switch and the exit, and none of the output, which is the
    // ProcEval form of a script.  The test states the lines that concern it with
    // CheckLines or CheckMatch.
    tempstr ScriptEval(strptr name, strptr script, int expected_exit = 0);

    // Connect to ADDR, a $-substituted `host:port`, and return the connection as a
    // process named tcp, tcp-2 and so on.  ProcWrite sends a line over the socket,
    // ProcRead reads the server's lines with each trailing carriage return removed,
    // and ProcWait closes the socket at once, so the log holds exactly the lines the
    // test read.  KEEP, when not empty, is a `|`-separated list of line prefixes; a
    // line starting with none of them is read past and neither logged nor matched.
    // ProcWriteEof half-closes the socket, and a ProcRead to end of file then reads
    // until the server closes.
    // The harness holds the socket itself because nc waits out its own timeout while
    // the server holds the connection open, and every stanza built on it pays that bound.
    atf_comp::FProc &TcpStart(strptr addr, strptr keep = "");

    // Keep PROC's writes and reads out of the log while QUIET holds, and log the
    // switch as `# quiet PROC on` or `# quiet PROC off`.  For a probe that the test
    // repeats until the cluster answers, so the golden holds what the probe decided
    // and not how often it asked.  The connect and the close of a connection are
    // logged whatever QUIET says, so a probe runs all its rounds on one connection.
    void ProcQuiet(atf_comp::FProc &proc, bool quiet);

    // Wait SECS seconds, scaled by the build as a comptest's budget is, and log
    // `# sleep SECS`.  For a window whose length is the assertion: a test that
    // requires something not to happen waits out the time in which it would have.
    // The scale is four under coverage and memcheck, because a slower build needs a
    // longer window to show the same absence.  A pace the test keeps against a
    // server's clock calls algo::SleepMsec, since that clock runs the same in every build.
    void Sleep(double secs);

    // Write MSG to the stdin of PROC as one line, $-substituted, trimmed and ended by
    // TERMINATOR, and log it first as `<proc> <- <msg>` with MSG as the test wrote it, one
    // log line per line of MSG.  A MSG of several lines goes out in one write.  A CRLF
    // protocol passes "\r\n" as TERMINATOR.
    // A tool that rejects its command line exits before it reads fd 0, so the write can
    // meet a broken pipe.  The line is logged either way, and the broken pipe is the
    // tool's verdict, so it is no harness failure.  Any other write error aborts the test.
    // SIGPIPE is ignored only for the write, because the disposition survives exec into
    // every later child and would change how the tools under test react.
    void ProcWrite(atf_comp::FProc &proc, strptr msg, strptr terminator = "\n");

    // Send SIG to process PID, which WHAT names for the failure.  A pid of 0 or below ends
    // the test before any signal: kill(0) reaches the test's own process group and kill(-1)
    // every process of the user, and a pid read from a listing reads 0 or -1 when it names
    // no running process.  A failed delivery ends the test too.
    void SignalPid(i64 pid, int sig, algo::strptr what);

    // Send SIGNAL to the process group PROC leads, and report whether a live process
    // received it.  It is the one place that decides which pid reaches a comptest's
    // processes, and a signal handler may call it because kill is its only call.
    bool ProcSignal(atf_comp::FProc &proc, int signal);

    // Send SIGNAL to every process group this run created.
    void ProcSignalAll(int signal);

    // Send SIGNAL to the process group PROC leads, which holds the command's shell and
    // every tool it forked.  Record the kill so ProcWait reports the status as -1.
    void ProcKill(atf_comp::FProc &proc, int signal);

    // Close process stdin (signal EOF)
    void ProcWriteEof(atf_comp::FProc &proc);

    // Leave every line of PROC's output that holds one of DROP's texts, separated by
    // |, out of the log and out of what each read returns.  A test drops a line whose
    // presence another process's timing decides and whose subject the test leaves to
    // a test of its own; the driver names the reason beside the call.
    void ProcDrop(atf_comp::FProc &proc, strptr drop);

    // Read the output of PROC until the text UNTIL appears in it, and return everything
    // read.  Each line is logged as `<proc> -> <line>`.  An empty UNTIL reads to end of
    // file.  End of file before UNTIL fails the test with atf_comp.eof_before, and a line
    // longer than 4 MiB with atf_comp.line_too_long (GrowLineBuf).  A test
    // timeout during the read aborts the test; with KILL_ON_TIMEOUT it ends PROC instead,
    // SIGTERM then SIGKILL after five seconds, and the read goes on to end of file, or
    // until a pass with no complete line comes more than seven seconds after the SIGTERM.
    // No other process is read meanwhile, so the log's order across processes is the
    // order of the driver's reads, and a line the driver never waits for lands
    // wherever the next read of PROC falls.
    tempstr ProcRead(atf_comp::FProc &proc, strptr until, bool kill_on_timeout = false);

    // Take the variables the test's cluster wrote about itself into the replacement
    // scope.  A cluster picks its own ports and addresses, writes them to
    // data/atfdb/var.ssim under its instance directory, and each becomes a
    // $-substitution.  The atfdb.testenv row marked vardir names that directory.  Call
    // it once the cluster is ready, when the file is complete.
    void LoadClusterVar();

    // Wait for the cluster under PROC to print READY_FOR_TEST, then take the
    // variables that cluster wrote about itself into the replacement scope
    // (LoadClusterVar).  Return everything read up to READY_FOR_TEST, so a test
    // that waits for a line its cluster may print before readiness finds it there.
    tempstr WaitReadyForTest(atf_comp::FProc &proc);

    // Return the seconds left of the current test's timeout, scaled by the build, or
    // zero outside a test.
    double GetTimeLeft();

    // Wait until the file LOGNAME in the test's tempdir holds NREADY lines of
    // READY_FOR_TEST, then log `LOGNAME: ready`.  PROC started the cluster with its
    // output redirected to LOGNAME, and the shell that runs the redirection creates the
    // file, so a missing file is a cluster that is not ready yet.  Fail the test with
    // atf_comp.not_ready when PROC exits first, or when the test's time runs out
    // (GetTimeLeft).
    void WaitReadyLog(atf_comp::FProc &proc, strptr logname, int nready);

    // Wait for process to exit; verify it exited with EXPECTED_EXIT (default 0).
    // -1 means the process was killed (via ProcKill).  Procs that are never
    // passed to ProcWait are not checked — ProcWaitAll drains them silently.
    // OUT, the output a quiet process printed, ends the failure's message, since the log
    // holds none of it and it names why the process failed.
    void ProcWait(atf_comp::FProc &proc, int expected_exit = 0, strptr out = "");

    // Get process exit code
    int ProcStatus(atf_comp::FProc &proc);

    // Run the command CMD as a process of the test, check that it exits with
    // EXPECTED_EXIT, and return everything it printed on stdout and stderr.  The log
    // holds the start, the quiet switch and the exit but none of the output, since what
    // a tool reports about this tree moves with the tree.  The test states the lines
    // that concern it with CheckMatch, or a verdict with Check.
    tempstr ProcEval(strptr cmd, int expected_exit = 0);

    // Wait for all procs in reverse order; do not enforce exit codes here.
    // Tests assert exit codes with explicit ProcWait; this is the cleanup sweep.
    void ProcWaitAll();

    // Stop every daemon whose pidfile in TEMPDIR is still locked after the comptest, whatever path the
    // test ended on.  A process that is still stopping gets 5 scaled seconds to end on its own.  Then
    // each holder of a pidfile there gets SIGTERM and up to 10 scaled seconds, and the rest SIGKILL
    // and 5 more.  A node that a cluster started with -daemon leads its own session, so the process
    // groups ProcStart made never reach it.  Each pidfile still held after the grace is logged, so a
    // test that passes and leaves a process behind fails.
    void StopInstance(algo::strptr tempdir);

    // Begin part NAME of a comptest that runs several checks on one cluster: wait for
    // every process the previous part started, then log `# part NAME`.  A part that left
    // a client connected would carry it into the next part, which could then receive
    // what that part publishes.  The first call waits for nothing, because the processes
    // already running are the cluster the parts share.  atf_comp selects no single
    // part, so a comptest with parts runs and captures as a whole.
    void Part(strptr name);

    // Compose the deny-write scaffold: a bash line that prepares the test's tempdir with
    // a read-only directory ro/ and runs TOOL against it, so the tool's attempt to
    // rewrite a file under ro/ fails with EACCES.  SEED creates the fixture files under
    // ro/ before the directory is locked.
    // The EXIT trap restores the mode on normal exit, and the TERM trap on the harness's
    // timeout kill, because a directory left at 0555 breaks the next run's tempdir
    // cleanup.  The SIGKILL that follows 5s later still leaves it locked.
    // WARNING: chmod-based denial needs an unprivileged runner.  Under CAP_DAC_OVERRIDE
    // the write succeeds and every deny-write golden mismatches.
    tempstr DenyWriteCmd(strptr seed, strptr tool);

    // Return the platform the build under test was made for, as uname -s names it: the uname
    // that begins the key of the builddir that build/<cfg> links to.  A test of behavior that
    // one platform alone has (the jail of Landlock and seccomp, taskset) compares it with that
    // platform's dev.uname symbol first and calls SkipTest on any other.
    algo::strptr BuildUname();

    // Skip the test in progress for REASON.  The harness prints REASON as atf_comp.skip,
    // counts the run as skipped, and compares no log.  Call it before the test starts
    // anything, when it needs a program that neither this tree nor the bindir holds.
    void SkipTest(algo::strptr reason);

    // Run CMD under bash and return its wait status, as algo::SysCmd does (FAIL_OK, DRY_RUN,
    // ECHO), held to what is left of the test's timeout.  A command run out of the log has no
    // process the harness reads, so every such command comes here, and one that the bound
    // ends fails the test as atf_comp.timeout, naming CMD.
    int SysCmd(strptr cmd, algo::FailokQ fail_ok = algo::FailokQ(true), algo::DryrunQ dry_run = algo::DryrunQ(false), algo::EchoQ echo = algo::EchoQ(false));

    // Run CMD through atf_comp::SysCmd and return its stdout, as algo::SysEval does (FAIL_OK,
    // MAX_OUTPUT, ECHO, OUT_STATUS).  Stdout goes to a file, so a descendant that keeps it
    // open cannot hold the call past the bound; in a test the file lives in the test's tempdir,
    // so a call the bound ends leaves it with the test's evidence.
    tempstr SysEval(strptr cmd, algo::FailokQ fail_ok, int max_output = 1 << 24, bool echo = false, int *out_status = NULL);

    // Run CMD, with the test's variables substituted, out of the test log, and
    // return what it printed on stdout and stderr.  A command that fails fails the
    // test, naming CMD and its output (atf_comp::SysCmd bounds it).
    tempstr EvalUnlogged(algo::strptr cmd);

    // -------------------------------------------------------------------
    // cpp/atf_comp/samp_pcapjoin.cpp
    //

    // Join the two captures, print every record, and check that each publish the gateway
    // saw is a match and each publish it missed is a miss.  A match has an offset of
    // 2.5ms and a round trip of the service time plus two 40us crossings.  A miss
    // carries t1 alone.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_samp_pcapjoin_Replay(); // atfdb.comptest:samp_pcapjoin.Replay

    // Join the captures cut into 7-byte blocks and into 64K blocks, and check that each
    // join matches the join of the default 60K blocks.  At 7 bytes nearly every frame
    // and every file header spans several blocks.  At 64K each file is one block.
    // void comptest_samp_pcapjoin_Block(); // atfdb.comptest:samp_pcapjoin.Block

    // Restart the join from a snapshot after 1, 50, 117 and 200 frames, and check that
    // each run writes what an unbroken join writes:
    // 1. Join the captures in 1000-byte blocks without a break.
    // 2. Join them again with -resume_at at each of the four frames, the way a reader
    // killed there resumes from its checkpoint.
    // 3. Check that each run shows samp_pcapjoin.resume, and that the rest of its
    // output matches the unbroken join.
    // The snapshot holds each capture's half-read bytes and flows, and every request
    // still open.
    // void comptest_samp_pcapjoin_Resume(); // atfdb.comptest:samp_pcapjoin.Resume

    // Join the client's capture with gateway_skew.pcap, whose clock reads 25ms ahead,
    // past the 10ms window.  Count the records by kind, and check that every request
    // misses twice: once for the client's sightings and once for the gateway's.
    // void comptest_samp_pcapjoin_Skew(); // atfdb.comptest:samp_pcapjoin.Skew

    // Cut the gateway's capture at 12000 bytes, in the middle of a record a little past
    // half its bytes, and join it.  Check that each request the gateway's capture saw
    // whole is a match, that every later request is a miss, and that no match carries a
    // time past the cut.
    // void comptest_samp_pcapjoin_Cutoff(); // atfdb.comptest:samp_pcapjoin.Cutoff

    // Join two captures of 300 publishes sent 50ms apart, with three percent of them
    // missing from the gateway's capture, and check that no request id appears twice:
    // 1. Generate the client's and the gateway's captures with samp_pcapgen.
    // 2. Join them, and print the samp_pcapjoin.trace line.
    // 3. Count the request ids that appear in more than one record, and check that the
    // count is zero (nrepeat:0).
    // Each miss leaves the publishes after it behind a tcp gap until the gateway's next
    // frame, 50ms later, while the client's frames move the merge on.  Every request
    // that the captures saw whole is still one match.
    // void comptest_samp_pcapjoin_Quiet(); // atfdb.comptest:samp_pcapjoin.Quiet

    // Join captures whose requests tie at their first sighting, restart the join at
    // several frames, and check that every run writes the tied requests in one order:
    // 1. Generate a client's capture of 200 publishes sent half a microsecond apart, and
    // a gateway's capture whose clock reads 25ms ahead.
    // 2. Join them in 1000-byte blocks without a break.  Every request misses, and pairs
    // of them share a first sighting at the capture's microsecond resolution.
    // 3. Join them again from a snapshot at frames 23, 60, 150 and 300.  Check that each
    // run shows samp_pcapjoin.resume, and that the rest of its output matches the
    // unbroken join.
    // void comptest_samp_pcapjoin_Ties(); // atfdb.comptest:samp_pcapjoin.Ties

    // -------------------------------------------------------------------
    // cpp/atf_comp/sandbox.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_sandbox_Anon(); // atfdb.comptest:sandbox.Anon

    // Strip a sandbox with -clean in a scratch checkout, and check what stays (test/sandbox-clean
    // numbers the steps).
    // void comptest_sandbox_Clean(); // atfdb.comptest:sandbox.Clean
    // void comptest_sandbox_Command(); // atfdb.comptest:sandbox.Command
    // void comptest_sandbox_Create(); // atfdb.comptest:sandbox.Create
    // void comptest_sandbox_Del(); // atfdb.comptest:sandbox.Del
    // void comptest_sandbox_Diff(); // atfdb.comptest:sandbox.Diff
    // void comptest_sandbox_List(); // atfdb.comptest:sandbox.List
    // void comptest_sandbox_Reset(); // atfdb.comptest:sandbox.Reset

    // Reset a sandbox holding stale git locks and rebase state in its admin dir, and check the
    // reset clears them (test/sandbox-reset-stale numbers the steps).
    // void comptest_sandbox_ResetStale(); // atfdb.comptest:sandbox.ResetStale

    // Reset a sandbox under a fake rsync that exits 24, then 23, and check which reset succeeds
    // (test/sandbox-reset-vanish numbers the steps).
    // void comptest_sandbox_ResetVanish(); // atfdb.comptest:sandbox.ResetVanish

    // Reset a worktree sandbox in a scratch checkout with a dataset attached under run/, and check
    // that each reset links it and -del leaves it (test/sandbox-run-link numbers the steps).
    // void comptest_sandbox_RunLink(); // atfdb.comptest:sandbox.RunLink
    // void comptest_sandbox_StdinMulti(); // atfdb.comptest:sandbox.StdinMulti

    // Make sandboxes with -reuse in a scratch checkout, and check which directory each takes
    // (test/sandbox-reuse numbers the steps).
    // void comptest_sandbox_Reuse(); // atfdb.comptest:sandbox.Reuse

    // -------------------------------------------------------------------
    // cpp/atf_comp/src_ed.cpp -- Comptests for src_ed
    //

    // Run src_ed -proto -write on a header in a write-denied directory, and check that the
    // run fails and names the path.  The seed puts junk in the update-hdr block.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_src_ed_FileWriteFail(); // atfdb.comptest:src_ed.FileWriteFail

    // Run src_ed over a targsrc source file that does not exist, and check that the scan
    // fails the run and names the path.
    // void comptest_src_ed_FileReadFail(); // atfdb.comptest:src_ed.FileReadFail

    // Run src_ed -proto -write against a targsrc header that does not exist, and check
    // that the rewrite pass fails the run and names the path.
    // void comptest_src_ed_ProtoReadFail(); // atfdb.comptest:src_ed.ProtoReadFail

    // Run src_ed -createmissing with a targsrc source file that does not exist, and
    // check that it skips stub creation:
    // 1. Write src/y.cpp with xx::ExistingFunc.
    // 2. Run -createmissing -write over a universe that declares userfunc xx.NewFunc, and
    // check that it exits 1.
    // 3. Check that src/y.cpp is unchanged.
    // void comptest_src_ed_CreatemissingScanFail(); // atfdb.comptest:src_ed.CreatemissingScanFail

    // Run src_ed -createmissing -origin:gen, which selects no hand file, and check that it
    // still finds the functions the hand sources define.
    // 1. Write src/y.cpp with xx::ExistingFunc, and gen/z.cpp with a comment.
    // 2. Run -origin:gen -createmissing -write over a universe that declares userfunc
    // xx.ExistingFunc; check that it exits 0.
    // 3. Check that src/y.cpp is unchanged.
    // void comptest_src_ed_CreatemissingOrigin(); // atfdb.comptest:src_ed.CreatemissingOrigin

    // Run src_ed checks with -where on a file field and on none, and check which files each run
    // reads and checks.
    // 1. Write a/x.cpp of target xx, and c/e.cpp, an empty .cpp of no target; leave b/missing.cpp
    // of target yy unwritten.
    // 2. Run -where:target:xx -check:roundtrip; check that it exits 0, never reading
    // b/missing.cpp.
    // 3. Run -where:gitfile:c/% -check:stray_srcfile; check that it flags the empty c/e.cpp.
    // 4. Run -check:roundtrip; check that it exits 1 naming b/missing.cpp.
    // void comptest_src_ed_WhereScope(); // atfdb.comptest:src_ed.WhereScope

    // List four files of target xx with -select:gitfile and check each line's class in the
    // counts src_ed prints:
    // 1. Write src/x.cpp: a line comment, a block comment over two lines, a function with a
    // comment and one without, a block comment opened after code and closed before code,
    // and "/*" inside a string.  Check that ncode is 8, ncomment 4, nblank 2 and
    // nfunc_nocmt 1.
    // 2. Write src/x.h with an update-hdr section of three lines; check that ngen is 3.
    // 3. Write src/y.py with a #! line, a # comment, a # inside a string and no line end
    // after its last line; check that ncode is 2, ncomment 2 and nblank 1.
    // 4. Write gen/z.cpp under a dev.gendir; check that ngen counts its every line.
    // In every row ncode, ncomment, nblank and ngen sum to nline.
    // void comptest_src_ed_LineCount(); // atfdb.comptest:src_ed.LineCount

    // List the files of src_ed.LineCount with -select:gitfile and a -where on a block field, and
    // check that each file's counts cover only the blocks the condition keeps.
    // 1. Write src/x.cpp, a header of five lines then function xx::A with its comment (7 lines)
    // and xx::B (2 lines), and src/x.h, whose update-hdr section is its one protosect.
    // 2. Run -where:srcblocktype:func; check that src/x.cpp alone prints, with nline 9, nblock 2
    // and nfunc 2, and src/x.h, which holds no function, is left out.
    // 3. Run -where:srcblocktype:protosect; check that src/x.h prints with nline 3, all ngen.
    // 4. Run -where:srcblocktype:func -where:name:xx.B; check that src/x.cpp prints with nline 2.
    // 5. Run -where:name:xx.C; check that no file prints and the run exits 0.
    // void comptest_src_ed_LineCountBlock(); // atfdb.comptest:src_ed.LineCountBlock

    // Run checks over files of two origins, and check that each check covers the origins its
    // dev.srccheck row names.
    // 1. Write gen/z.cpp and a/x.cpp, each with an invalid UTF-8 byte and a signature split over
    // two lines.
    // 2. Run -origin:% -check:(encoding|baddecl); check that encoding, which covers every
    // origin, flags both files, and baddecl, which covers hand files, flags a/x.cpp alone;
    // check that it exits 3, one per finding.
    // void comptest_src_ed_CheckOrigin(); // atfdb.comptest:src_ed.CheckOrigin

    // Run the shebang check over a script with a #! line and a Python file that opens with a
    // coding comment, and check that it flags only the non-portable #! line.
    // 1. Write a/bash.sh opening with #!/bin/bash, and a/coding.py opening with a coding comment.
    // 2. Run -check:shebang; check that it flags a/bash.sh alone and exits 1.
    // void comptest_src_ed_ShebangCoding(); // atfdb.comptest:src_ed.ShebangCoding

    // Run src_ed -createmissing -e without -write, and check that -e implies -write, so the
    // editor opens the stub on disk.  bin/amc and bin/errlist in the tempdir stand in for the
    // tools: amc prints the prototype, errlist runs its command, which prints the locations.
    // 1. Write src/y.cpp with xx::Existing, and the two stand-ins.
    // 2. Run -createmissing -e over a universe that declares userfunc xx.NewFunc; check that
    // it prints the stub's location, src/y.cpp:4.
    // 3. Check that src/y.cpp now holds the stub.
    // void comptest_src_ed_CreatemissingEdit(); // atfdb.comptest:src_ed.CreatemissingEdit

    // Run src_ed -proto -write on a header whose second update-hdr section is unterminated
    // after the first one closed, and check that the run names the file, exits 1 and leaves
    // the header unchanged.
    // void comptest_src_ed_ProtoUnterminated(); // atfdb.comptest:src_ed.ProtoUnterminated

    // Run src_ed -proto -write over a source that ends inside a function, and check that the
    // run exits 1 and leaves the header unchanged, since the scan is incomplete.
    // 1. Write src/y.cpp with a function cut off before its closing brace.
    // 2. Write hdr/x.h with a section, run src_ed -proto -write, and check that it exits 1
    // and leaves the header unchanged.
    // void comptest_src_ed_UnfinishedFunc(); // atfdb.comptest:src_ed.UnfinishedFunc

    // Scan functions whose template list holds a parenthesized default argument beside a
    // function-pointer parameter.  Print the index rows, and check that they key the
    // functions as xx.Paren and xx.Fnptr.
    // void comptest_src_ed_TemplateParenDefault(); // atfdb.comptest:src_ed.TemplateParenDefault

    // Scan one function per return-type shape with src_ed -check:iffy, and check that
    // the iffy 'bigret' check reports exactly the functions that return cstring by value,
    // and that the run exits with their count, 4.
    // The check strips the template list before it finds the parameter list, because that
    // list can hold parens of its own.  The fixture holds these shapes in source order:
    //
    // signature shape                                | expected
    // ------------------------------------------------ --------
    // cstring ret                                    | bigret
    // tempstr ret                                    | silent
    // cstring & ret                                  | silent
    // cstring * ret                                  | silent
    // template<class T> cstring ret                  | bigret
    // template<typename T, void (*F)(T)> cstring ret  | bigret
    // template<cstring (*F)(int)> void ret           | silent
    // template<class T, int *P> cstring ret          | bigret
    // template<typename T, void (*F)(T)> cstring & ret | silent
    // void comptest_src_ed_TemplateIffyRet(); // atfdb.comptest:src_ed.TemplateIffyRet

    // Run src_ed -proto -write with a targsrc source file that does not exist, and check
    // that the run exits 1 and leaves the header unchanged, prototype included.
    // void comptest_src_ed_ProtoScanFail(); // atfdb.comptest:src_ed.ProtoScanFail

    // Load gendb.cppsym keys across the whole 250-character width, and check that each
    // key stays its own row:
    // 1. Write four functions to src/y.cpp.
    // 2. Run src_ed -where:srcblocktype:func over cppsym_width.ssim, and check that its four keys
    // load as distinct rows, each bound to its own function and acrkey.
    // 3. Run src_ed over cppsym_toolong.ssim, and check that it rejects the key naming
    // the limit and exits 1.
    // void comptest_src_ed_CppsymKeyWidth(); // atfdb.comptest:src_ed.CppsymKeyWidth

    // Scan one function per comment-line shape with src_ed -proto -write, print the
    // header, and check which comment lines the header mirrors.  A divider line ends the
    // comment above it; a table rule or a section title is comment text, so a rule line
    // breaks its dashes with another character.  The fixture holds these shapes in order:
    //
    // comment line in the middle of a comment  | mirrored
    // ------------------------------------------ ------------------
    // none, a one-line comment                 | the line
    // a divider of dashes                      | below the divider
    // a banner of slashes                      | below the banner
    // a banner of slashes behind a `//`        | below the banner
    // a slash run under the seventeen bound    | every line
    // a slash run around a word                | every line
    // a table rule of two dash runs            | every line
    // a section marker, dashes around a word   | every line
    // a dash run under the twenty-dash bound   | every line
    // a table rule broken by a pipe            | every line
    // a table rule of dashes alone             | below the rule
    // void comptest_src_ed_Precomment(); // atfdb.comptest:src_ed.Precomment

    // Locate the closing brace of an update-hdr section over one header that carries every
    // shape the rule must place.  A section closes on the lines that return the body to the
    // nesting level its marker opened, and braces inside comments, strings, character
    // literals and raw strings nest no C++.  The golden pins that hand-written lines below
    // a section come back verbatim, and that a section opened over two lines keeps its
    // brace line.
    // void comptest_src_ed_SectionClose(); // atfdb.comptest:src_ed.SectionClose

    // Rewrite a header whose update-hdr sections cover the shapes a marker line can take,
    // and check which namespace's functions each section receives:
    // 1. Copy sectionns.hdr to hdr/x.h.  Write src/y.cpp with one function in every
    // namespace the markers name, in each namespace a raw-byte reader would name, and
    // at global scope.
    // 2. Run src_ed -proto -write, and print hdr/x.h.
    // 3. Check that the sections opening one, two and three namespaces, and the one whose
    // brace stands on the next line, each hold exactly one prototype.
    // 4. Check the same for the five spellings: `scope1::scope2`, an attribute, an
    // attribute with a string argument, a qualified attribute, and a comment.
    // 5. Check the same for the five sections with comment or literal text after the name.
    // 6. Check that no section declares the functions in `deprecated`, `visibility`, `run`,
    // `rest` and `bar`, or the global function.
    // A section's body stands inside its innermost namespace, so the prototypes are those
    // whose definition names that namespace.
    // void comptest_src_ed_SectionNs(); // atfdb.comptest:src_ed.SectionNs

    // Rewrite a header whose update-hdr marker line names no namespace, and check that
    // src_ed refuses to fill it:
    // 1. Write src/y.cpp with a function Global at global scope and named::Named.
    // 2. In stage anon, write `namespace { // update-hdr` to hdr/x.h, run src_ed
    // -proto -write, and check that the run exits 1 and leaves the header unchanged.
    // 3. In stage named, write `namespace named { // update-hdr`, run it, check that it
    // rewrites the header at exit 0, and print it.
    // void comptest_src_ed_SectionUnnamed(); // atfdb.comptest:src_ed.SectionUnnamed

    // Rewrite headers whose update-hdr marker line closes its own section or leaves open a
    // brace that none of its namespaces opened, and check that src_ed refuses each:
    // 1. In stage selfclose, run -proto -write on `namespace foo { void A(); } // update-hdr`,
    // and check that the run exits 1 and leaves the header unchanged.
    // 2. In stage closeouter, do the same for `namespace inner { void A(); }} // update-hdr`.
    // 3. In stage structopen, do the same for `namespace foo { struct S { // update-hdr`.
    // 4. In stage innerclosed, do the same for
    // `namespace one { namespace two { } // update-hdr`.
    // 5. In stage control, run it on an ordinary section, and check that it rewrites at exit 0.
    // 6. In stage innerbrace, run it on `namespace foo { struct S {}; // update-hdr`, check
    // that it rewrites the header at exit 0, and print the header.
    // The prototypes go above the line that closes the section, which these shapes leave
    // no place.
    // void comptest_src_ed_SectionBodyless(); // atfdb.comptest:src_ed.SectionBodyless

    // Refuse the shapes where the depth an update-hdr section reaches and the text of its
    // closing line disagree, such as a hand-written declaration on the namespace's brace
    // line, a stray brace after a section, or a macro brace (src_ed.SectionNested).  Each
    // refused stage checks the exit code and that the header is unchanged.  The last stage
    // is the control: an ordinary section rewritten at exit 0 and printed.
    // void comptest_src_ed_SectionUneven(); // atfdb.comptest:src_ed.SectionUneven

    // Refuse a section whose body holds hand-written code that carries a brace, which the
    // rewrite would drop.  The stages are an inline definition on one line and on three, a
    // struct, a pair of block macros, a namespace the body opens, and a line that closes the
    // marker's namespace and opens another.  Each refused stage checks the exit code and that
    // the header is unchanged; the control moves the definition below the section.
    // void comptest_src_ed_SectionNested(); // atfdb.comptest:src_ed.SectionNested

    // Rewrite one header that holds every shape the update-hdr section-open rule must
    // judge, and check that only the real markers open a section:
    // 1. Copy sectionopen.hdr to hdr/x.h, and write src/y.cpp with requoted::Requoted.
    // 2. Run src_ed -proto -write, and print hdr/x.h.
    // 3. Check that the look-alike markers open no section: in a block comment, behind a
    // `//`, in an unclosed block comment, and in a string literal.
    // 4. Check that the tags inside raw strings open no section, including one spanning lines.
    // 5. Check that two look-alike markers after a `//` comment ending in a backslash open
    // no section.
    // 6. Check that `namespace requoted { /* was: // update-hdr */ // update-hdr` rewrites
    // and holds the prototype of requoted::Requoted under the banner of src/y.cpp.
    // 7. Check that a real marker whose trailing comment ends in a backslash rewrites.
    // 8. Check that every other line comes back byte for byte.
    // A line opens a section only when the compiler reads its namespace and tag as code.
    // void comptest_src_ed_SectionOpen(); // atfdb.comptest:src_ed.SectionOpen

    // Run src_ed -proto -write on a header whose first update-hdr section never closes
    // and whose second one does.  Check that the run exits 1 and leaves the file
    // unchanged, because a write would lose every line between the two markers.
    // void comptest_src_ed_SectionOpenTwice(); // atfdb.comptest:src_ed.SectionOpenTwice

    // Select generated functions by the key amc writes above each one, and check that the
    // name still selects them:
    // 1. Write a generated source with a step-list function, a step function, and a
    // function whose comment has no key line.
    // 2. Select by xx.FDb._db.Steps, by xx.FDb.cd_elect.%, and by xx.Steps.
    // 3. Check that each run prints only the functions its pattern names.
    // void comptest_src_ed_GenKey(); // atfdb.comptest:src_ed.GenKey

    // Run src_ed -hdr -write twice over a headerless script, and check that the second run
    // leaves the file unchanged.
    // void comptest_src_ed_HdrConverge(); // atfdb.comptest:src_ed.HdrConverge

    // Run src_ed -hdr -proto -write over a headerless header, and check that one run writes
    // both the header and the prototypes.
    // 1. Write y.cpp with xx::First, and x.h with no header and an empty update-hdr section.
    // 2. Run src_ed -hdr -proto -write; check that x.h holds the prototype of First.
    // 3. Run it again; check that x.h is unchanged.
    // void comptest_src_ed_HdrProto(); // atfdb.comptest:src_ed.HdrProto

    // Run src_ed -hdr -write against a scriptfile row whose file does not exist, and check
    // that the run fails naming the path.
    // void comptest_src_ed_HdrFileReadFail(); // atfdb.comptest:src_ed.HdrFileReadFail

    // Run src_ed -hdr -write against a script in a write-denied directory (DenyWriteCmd), and
    // check that the run fails naming the path.
    // void comptest_src_ed_HdrFileWriteFail(); // atfdb.comptest:src_ed.HdrFileWriteFail

    // Run src_ed -hdr -write against a .json scriptfile, whose comment syntax is unknown, and
    // check that the run exits 1 naming the file and leaves the file unchanged.
    // void comptest_src_ed_HdrNoCmtstring(); // atfdb.comptest:src_ed.HdrNoCmtstring

    // Print the srccomment of a script, and check that it prints the header comment and writes
    // nothing:
    // 1. Write ro/x.sh with a shebang, a copyright line, a comment of two paragraphs, the
    // second an indented table, and a body.
    // 2. Run src_ed -where:srcblocktype:srccomment -text -field:comment on it, and check that it
    // prints the comment lines without the comment string, the table keeping its columns,
    // and leaves out the copyright.
    // 3. Check that the script is unchanged.
    // void comptest_src_ed_HdrComment(); // atfdb.comptest:src_ed.HdrComment

    // Run src_ed -hdr -write on a script whose header comment has a blank line and an indented
    // usage table, and check that the rewritten header keeps both:
    // 1. Write the script with no license.
    // 2. Run src_ed -hdr -write on it.
    // 3. Print the script, and check that the blank line and the columns survive.
    // void comptest_src_ed_HdrCommentLayout(); // atfdb.comptest:src_ed.HdrCommentLayout

    // Run src_ed -hdr -write on sources in five languages, and check that each header takes the
    // comment syntax of its file and that a doc comment stays in the body:
    // 1. Write x.go, v.go, y.go, z.go, x.rs, x.py, w.py, x.toml and the #!/bin/sh launcher l.ts,
    // each with its own kind of leading comment.
    // 2. Run src_ed -hdr -write twice, and check that the second run changes no file.
    // 3. Print the files, and check that package docs and directives keep their place, y.go's
    // comment moves into the header, x.py and x.toml take a # header, and l.ts keeps its
    // exec line next to #!/bin/sh.
    // void comptest_src_ed_HdrCmtstringExt(); // atfdb.comptest:src_ed.HdrCmtstringExt

    // Run a badline whose lib is libx over four targets: libx, a linking libx, b linking a,
    // and d linking none, each holding one matching line, and check that src_ed flags the
    // line in libx, a and b with -check:badline, passes d, and fails the run.
    // void comptest_src_ed_BadlineLib(); // atfdb.comptest:src_ed.BadlineLib

    // Print two functions with -field lists and -where on the parts of the key, and check
    // which fields each prints and in what order.
    // 1. Write y.cpp with xx::First on line 1 and xx::Second on line 3.
    // 2. Print the blocks; check that the parts of the key, gitfile and line, are left out.
    // 3. Print -field:srcblock,body; check that the key and body print, in that order.
    // 4. Select with -where:line:3 and print -field:gitfile,line,name; check that only the
    // second function prints, its key parts read from the key.
    // 5. Print -field:%line,block; check that line, protoline and isinline print in tuple
    // order, then block, each once.
    // 6. Print -field:nosuch; check that src_ed refuses it and exits 1.
    // void comptest_src_ed_FieldRegx(); // atfdb.comptest:src_ed.FieldRegx

    // Run src_ed -write with and without an action over a source and a header, and check that
    // -write selects exactly the blocks an action wrote.
    // 1. Write y.cpp with xx::First, and x.h with an empty update-hdr section between two
    // comment lines.
    // 2. Run src_ed -write with no action; check that it prints no block.
    // 3. Run src_ed -proto -write; check that it prints the section it filled, and neither the
    // comment lines around it nor the function.
    // 4. Run src_ed -proto -write again; check that it prints no block, since the section holds.
    // void comptest_src_ed_WriteDirty(); // atfdb.comptest:src_ed.WriteDirty

    // -------------------------------------------------------------------
    // cpp/atf_comp/ssimfilt.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_ssimfilt_Csv(); // atfdb.comptest:ssimfilt.Csv
    // void comptest_ssimfilt_CsvField(); // atfdb.comptest:ssimfilt.CsvField
    // void comptest_ssimfilt_FirstTag(); // atfdb.comptest:ssimfilt.FirstTag
    // void comptest_ssimfilt_Json(); // atfdb.comptest:ssimfilt.Json
    // void comptest_ssimfilt_JsonRecursive(); // atfdb.comptest:ssimfilt.JsonRecursive
    // void comptest_ssimfilt_MatchField(); // atfdb.comptest:ssimfilt.MatchField
    // void comptest_ssimfilt_MatchTag(); // atfdb.comptest:ssimfilt.MatchTag
    // void comptest_ssimfilt_SelectField(); // atfdb.comptest:ssimfilt.SelectField
    // void comptest_ssimfilt_Stable(); // atfdb.comptest:ssimfilt.Stable
    // void comptest_ssimfilt_Table(); // atfdb.comptest:ssimfilt.Table

    // -------------------------------------------------------------------
    // cpp/atf_comp/sv2ssim.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_sv2ssim_Convert1(); // atfdb.comptest:sv2ssim.Convert1
    // void comptest_sv2ssim_Convert1Signed(); // atfdb.comptest:sv2ssim.Convert1Signed
    // void comptest_sv2ssim_Convert2(); // atfdb.comptest:sv2ssim.Convert2
    // void comptest_sv2ssim_Convert2Tsv(); // atfdb.comptest:sv2ssim.Convert2Tsv
    // void comptest_sv2ssim_UniqueFieldName(); // atfdb.comptest:sv2ssim.UniqueFieldName

    // -------------------------------------------------------------------
    // cpp/atf_comp/wt.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_wt_Del(); // atfdb.comptest:wt.Del
    // void comptest_wt_Hook(); // atfdb.comptest:wt.Hook
    // void comptest_wt_Merged(); // atfdb.comptest:wt.Merged
    // void comptest_wt_Reclaim(); // atfdb.comptest:wt.Reclaim

    // Make a branch worktree in a scratch checkout, and check which tools of the
    // checkout's build the new worktree's build links to:
    // 1. Give the scratch checkout a build directory with abt, gcache, llmtool, wt, acr_dm
    // and amc.
    // 2. Run wt x -create.
    // 3. Check that wt/x's build links to abt, gcache, llmtool, wt and acr_dm, and not amc.
    // acr_dm is linked because git runs it as the merge driver of every ssimfile.
    // void comptest_wt_WireBuild(); // atfdb.comptest:wt.WireBuild

    // Rename a branch worktree of a scratch checkout with wt -rename, and check what moved and
    // what refuses:
    // 1. Make checkout co on master with branch b, its worktree wt/b, a detached worktree nested
    // at wt/b/temp/sandbox/s1 as a task's sandbox is, a scratch link and the branch file
    // .llt/branch/b.md.
    // 2. Run wt b -rename:team/c; check that it prints wt.rename, that wt/team/c checks out branch
    // team/c and wt/b is gone, that git lists the nested worktree at its new path, that the
    // scratch link resolves, and that the branch file moved.
    // 3. Make branch d; run wt team/c -rename:d; check that it refuses with wt.exists and that
    // team/c keeps its worktree.
    // 4. Run wt b -rename:x; check that it refuses with wt.nomatch, since b is gone.
    // void comptest_wt_Rename(); // atfdb.comptest:wt.Rename

    // -------------------------------------------------------------------
    // cpp/atf_comp/x2_lang.cpp -- Build each language's client of the SDK
    //

    // Build, vet and test every package of the Go client, and skip where the host has no Go
    // toolchain:
    // 1. Build every package under go/.
    // 2. Run go vet over them.
    // 3. Run their tests.
    // A failed step fails the test with the step's output.
    //     (user-implemented function, prototype is in amc-generated header)
    // void comptest_x2_GoBuild(); // atfdb.comptest:x2.GoBuild

    // Build every target of the Rust workspace, its tests and examples included, and skip
    // where the host has no cargo.  A failed build fails the test with cargo's output.
    // void comptest_x2_RsBuild(); // atfdb.comptest:x2.RsBuild

    // Typecheck the TypeScript client and run its unit tests:
    // 1. Install the tree's TypeScript packages when ts/x2cli has none.
    // 2. Typecheck ts/x2cli with tsc.
    // 3. Run its vitest suites.
    // A failed step fails the test with the step's output.
    // void comptest_x2_TsBuild(); // atfdb.comptest:x2.TsBuild

    // Install the Python client with pip, and import its modules from the install.  Skip
    // where the host has no pip, or no setuptools 64 or later, which py/pyproject.toml
    // requires; an older one installs an empty UNKNOWN distribution:
    // 1. Copy py/ into the test's tempdir, without the build directories setuptools writes.
    // 2. Install the copy into the tempdir with the host's setuptools.
    // 3. Import x2, x2.x2cli, x2.aio and the generated codecs from that directory.
    // A module the package leaves out fails the import, with Python's output.  A fresh copy
    // keeps a stale build/ from shipping a module the package dropped.
    // void comptest_x2_PyBuild(); // atfdb.comptest:x2.PyBuild
}
