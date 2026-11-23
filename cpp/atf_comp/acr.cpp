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
// Source: cpp/atf_comp/acr.cpp
//

#include "include/algo.h"
#include "include/atf_comp.h"

void atf_comp::comptest_acr_BadInsert() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -insert ns:ns%");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe      license:xx   comment:\"This record will be inserted\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:lib      license:yy   comment:\"This record will not\"");
}

// Feed acr a file with a line the tuple parser rejects, and check that the line
// fails the run and blocks the -write:
// 1. Write a three-line file whose second line has an unterminated quote.
// 2. Insert a record into the file with acr -insert -write.
// 3. Check that acr reports the bad line with its file:line and exits nonzero.
// 4. Check that the file still holds every line, the failed one included.
void atf_comp::comptest_acr_BadLine() {
    atf_comp::ProcStart("bash -c 'printf \"gendb.dispsig  dispsig:a.X  signature:1\\ngendb.dispsig  dispsig:b.Y  signature:\\042unterminated\\ngendb.dispsig  dispsig:c.Z  signature:3\\n\" > $tempdir/t.ssim"
                        "; echo gendb.dispsig  dispsig:d.W  signature:4 | $bindir/acr -insert -write -in:$tempdir/t.ssim %"
                        "; echo acr_exit:$$?; cat $tempdir/t.ssim'");
}

// Run acr -version with its stdout closed, and check that acr exits nonzero,
// because a tool whose output was lost has failed its job.
void atf_comp::comptest_acr_OutputLost() {
    atf_comp::ProcStart("bash -c '$bindir/acr -version >&-; echo acr_exit:$$?'");
}

void atf_comp::comptest_acr_BadNs() {
    // Check against a small fixed namespace set fed via -in, so the
    // "Valid values" suggestion does not depend on the live namespace list.
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:<(echo 'dmmeta.ns  ns:foo  nstype:exe  license:GPL  comment:\"\"' && echo 'dmmeta.ns  ns:bar  nstype:lib  license:GPL  comment:\"\"') -insert -check");
    atf_comp::ProcWrite(proc, "dmmeta.ctype ctype:x.Y");
}

// Insert a dmmeta.cpbuf row whose syntax is Proto3, a misspelling, and check that
// acr -insert -check rejects the row, names the attribute and lists proto2 and
// proto3 as the valid values.  The pbsyntax and ctype rows come in through -in, so
// the valid values do not depend on the live database.
void atf_comp::comptest_acr_BadPbufSyntax() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:<(echo 'dmmeta.pbsyntax  pbsyntax:proto2  comment:\"\"' && echo 'dmmeta.pbsyntax  pbsyntax:proto3  comment:\"\"' && echo 'dmmeta.ctype  ctype:pbt.Msg  comment:\"\"') -insert -check");
    atf_comp::ProcWrite(proc, "dmmeta.cpbuf  ctype:pbt.Msg  syntax:Proto3");
}

void atf_comp::comptest_acr_BadPkey() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -insert -check");
    atf_comp::ProcWrite(proc, "dmmeta.ctype");
}

void atf_comp::comptest_acr_BadReftype() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -insert -check");
    atf_comp::ProcWrite(proc, "dmmeta.field field:command.acr_ed.blah arg:bool reftype:Bogus");
}

void atf_comp::comptest_acr_CascDel() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- ns:ns1 -del");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe      license:GPL   comment:''");
    atf_comp::ProcWrite(proc, "dmmeta.ctype  ctype:ns1.c comment:\"Will be deleted as well\"");
    atf_comp::ProcWrite(proc, "dmmeta.field  field:ns1.c.d arg:i32 reftype:Val comment:\"Will be deleted as well\"");
}

void atf_comp::comptest_acr_CascDel2() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -insert");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe      license:GPL   comment:\"Will be inserted and deleted\"");
    atf_comp::ProcWrite(proc, "dmmeta.ctype  ctype:ns1.c comment:\"Will be deleted as well\"");
    atf_comp::ProcWrite(proc, "dmmeta.field  field:ns1.c.d arg:i32 reftype:Val comment:\"Will be deleted as well\"");
    atf_comp::ProcWrite(proc, "acr.delete dmmeta.ns  ns:ns1");
}

void atf_comp::comptest_acr_CascDel3() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -replace");
    atf_comp::ProcWrite(proc, "acr.delete dmmeta.field  field:acr.FBltin.base");
}

void atf_comp::comptest_acr_DelField() {
    atf_comp::ProcStart("$bindir/acr field:dmmeta.Ns.license -del");
}

void atf_comp::comptest_acr_DelRecord() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- target:samp -del");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:samp  nstype:exe  license:GPL  comment:''");
    atf_comp::ProcWrite(proc, "dev.target  target:samp  license:GPL  compat:%-%g%.%-%");
    atf_comp::ProcWrite(proc, "dev.targdep  targdep:samp.algo_lib  comment:''");
    atf_comp::ProcWrite(proc, "dev.targsrc  targsrc:samp/cpp/samp/1.cpp          comment:''");
    atf_comp::ProcWrite(proc, "dev.targsrc  targsrc:samp/cpp/samp/2.cpp      comment:''");
}

void atf_comp::comptest_acr_DeleteReinsert() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -insert");
    atf_comp::ProcWrite(proc, "acr.delete dmmeta.ns  ns:amc");
    atf_comp::ProcWrite(proc, "acr.insert dmmeta.ns  ns:amc  nstype:exe  license:GPL  comment:\"Algo Cross-Reference - ssimfile database & update tool\"");
}

// Point acr's -in at a dataset directory under several modes, and check that acr
// fails naming the directory whenever it lacks search permission:
// 1. Make dataset directory d with one ssimfile, a symlink dlink to d, and a
//    symlink dangling to the missing path nowhere.
// 2. Query through dlink, and check that the query succeeds.
// 3. Install an EXIT trap that restores the mode of d, and a TERM trap that
//    reaches it.
// 4. Query d under mode 500 and mode 100, and check that both succeed.
// 5. Query d under mode 400 and mode 000, and check that each names the directory
//    and exits nonzero.
// 6. Run acr -check over d under mode 000, and check that it names the directory
//    and exits nonzero.
// 7. Restore mode 755, query through dangling, and check that it exits nonzero.
// Every mode set on d withholds write permission, so the traps restore it for the
// next run's tempdir wipe.  The test assumes an unprivileged runner.
void atf_comp::comptest_acr_DsetDirReadDeny() {
    atf_comp::ProcStart("bash -c 'cd $tempdir && mkdir -p d/gendb"
                        " && printf \"gendb.dispsig  dispsig:xx.aa  signature:1\\n\" > d/gendb/dispsig.ssim"
                        " && ln -s d dlink && ln -s nowhere dangling"
                        " && $topdir/$bindir/acr -in:dlink -schema:$topdir/data dispsig:% -print:N && echo symlinked_dir_ok"
                        " && trap \"chmod 755 d\" EXIT && trap \"exit 1\" TERM"
                        " && chmod 500 d"
                        " && $topdir/$bindir/acr -in:d -schema:$topdir/data dispsig:% -print:N && echo readable_dir_ok"
                        " && chmod 100 d"
                        " && $topdir/$bindir/acr -in:d -schema:$topdir/data dispsig:% -print:N && echo searchonly_dir_ok;"
                        " chmod 400 d;"
                        " $topdir/$bindir/acr -in:d -schema:$topdir/data dispsig:% -print:N;"
                        " test $$? != 0 && echo listonly_dir_failed;"
                        " chmod 000 d;"
                        " $topdir/$bindir/acr -in:d -schema:$topdir/data dispsig:% -print:N;"
                        " test $$? != 0 && echo denied_dir_failed;"
                        " $topdir/$bindir/acr -in:d -schema:$topdir/data -check -print:N;"
                        " test $$? != 0 && echo denied_dir_check_failed;"
                        " chmod 755 d;"
                        " $topdir/$bindir/acr -in:dangling -schema:$topdir/data dispsig:% -print:N;"
                        " test $$? != 0 && echo dangling_symlink_failed'");
}

// Load a dataset that holds unreadable ssimfiles, and check that every read of one
// fails the run naming the path and leaves the file and the worktree alone:
// 1. Make dataset d with one dispsig row, and keep a copy of its ssimfile.
// 2. Query an empty ssimfile and an absent one, and check that each loads as an
//    empty table and exits 0.
// 3. Insert a dev.gitfile row with acr -insert -write -g.  Check that the script
//    runs and creates the marker, and that acr exits 1 with acr.git_script.
// 4. Keep a copy of dev/gitfile.ssim, and chmod 000 it and the dispsig ssimfile.
// 5. Query dispsig, and check that the query names the path and exits 1.
// 6. Insert a dispsig row with -insert -write, and check that the run exits 1.
// 7. Edit dispsig with -e -write, and check that the run exits 1 and the editor
//    never launches.
// 8. Insert a dev.gitfile row with -g, and check that the run exits 1 and the
//    script never runs.
// 9. Restore both modes, and check with cmp that both ssimfiles are unchanged.
// The test assumes an unprivileged runner.
void atf_comp::comptest_acr_DsetFileReadDeny() {
    atf_comp::ProcStart("bash -c 'cd $tempdir && mkdir -p d/dmmeta d/gendb d/dev temp"
                        " && printf \"gendb.dispsig  dispsig:xx.aa  signature:1\\n\" > d/gendb/dispsig.ssim"
                        " && cp d/gendb/dispsig.ssim orig"
                        " && printf \"\" > d/dmmeta/ctype.ssim"
                        " && $topdir/$bindir/acr -in:d -schema:$topdir/data ctype:% -print:N && echo empty_ssimfile_ok"
                        " && $topdir/$bindir/acr -in:d -schema:$topdir/data ssimfile:% -print:N && echo absent_ssimfile_ok"
                        " && printf \"dev.gitfile  gitfile:added_src\\n\" | $topdir/$bindir/acr -in:d -schema:$topdir/data -insert -write -g -print:N 2>giterr;"
                        " test $$? = 1 && test -f added_src && echo git_script_failed;"
                        " grep git_script giterr;"
                        " cp d/dev/gitfile.ssim gitorig;"
                        " chmod 000 d/gendb/dispsig.ssim d/dev/gitfile.ssim;"
                        " $topdir/$bindir/acr -in:d -schema:$topdir/data dispsig:% -print:N;"
                        " test $$? = 1 && echo query_failed;"
                        " printf \"gendb.dispsig  dispsig:xx.bb  signature:2\\n\" | $topdir/$bindir/acr -in:d -schema:$topdir/data -insert -write -print:N;"
                        " test $$? = 1 && echo write_failed;"
                        " EDITOR=\"touch editor_ran\" $topdir/$bindir/acr -in:d -schema:$topdir/data dispsig:% -e -write -print:N;"
                        " test $$? = 1 && test ! -f editor_ran && echo editor_not_launched;"
                        " printf \"dev.gitfile  gitfile:denied_src\\n\" | $topdir/$bindir/acr -in:d -schema:$topdir/data -insert -write -g -print:N;"
                        " test $$? = 1 && test ! -f denied_src && echo git_script_not_run;"
                        " chmod 644 d/gendb/dispsig.ssim d/dev/gitfile.ssim;"
                        " cmp d/gendb/dispsig.ssim orig && echo ssimfile_unchanged;"
                        " cmp d/dev/gitfile.ssim gitorig && echo gitfile_unchanged'");
}

// Run acr -e with an editor that changes records in two ssimfiles, and check that
// acr writes the edit back, reports n_file_mod:2 and exits 0.  The editor is a cp
// command that replaces the edit buffer with the two edited records.
void atf_comp::comptest_acr_EditFileModCount() {
    atf_comp::ProcStart("bash -c 'cd $tempdir && mkdir temp d d/dmmeta d/gendb"
                        " && printf \"gendb.dispsig  dispsig:xx.aa  signature:1\\n\" > d/gendb/dispsig.ssim"
                        " && printf \"dmmeta.ctype  ctype:xx.Bb  comment:hello\\n\" > d/dmmeta/ctype.ssim"
                        " && printf \"gendb.dispsig  dispsig:xx.aa  signature:2\\ndmmeta.ctype  ctype:xx.Bb  comment:world\\n\" > edited.ssim"
                        " && EDITOR=\"cp edited.ssim\" $topdir/$bindir/acr -in:d -schema:$topdir/data %:xx% -e -print:N'");
}

// Run acr -e with a missing -in path, and check that acr skips the editor session
// and exits nonzero.  The editor is a touch command whose marker file must stay
// absent.
void atf_comp::comptest_acr_EditFileReadFail() {
    atf_comp::ProcStart("bash -c 'cd $tempdir && mkdir temp"
                        " && EDITOR=\"touch editor_ran\" $topdir/$bindir/acr -in:missing -schema:$topdir/data ns:% -e -print:N;"
                        " rc=$$?; test ! -f editor_ran && echo editor_not_launched; exit $$rc'");
}

// Run acr -e with an editor that inserts a record whose ssimfile write fails, and
// check that acr reports n_file_mod:0 and exits nonzero.  A file named gendb
// occupies the path of the gendb directory and blocks the write.
void atf_comp::comptest_acr_EditFileWriteFail() {
    atf_comp::ProcStart("bash -c 'cd $tempdir && mkdir temp d && touch d/gendb"
                        " && printf \"gendb.dispsig  dispsig:xx.yy  signature:9\\n\" > edited.ssim"
                        " && EDITOR=\"cp edited.ssim\" $topdir/$bindir/acr -in:d -schema:$topdir/data dispsig:% -e -print:N'");
}

void atf_comp::comptest_acr_Fields() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- ns -field:nstype -field:comment");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe       comment:\"comment 1\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns2      nstype:ssimdb    comment:\"comment 2\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns3         nstype:protocol  comment:\"comment 3\"");
}

void atf_comp::comptest_acr_FieldsComma() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- ns -field:nstype,comment");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe       comment:\"comment 1\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns2      nstype:ssimdb    comment:\"comment 2\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns3         nstype:protocol  comment:\"comment 3\"");
}

// Insert two records that land in two ssimfiles with acr -insert -write, and check
// that the report's n_file_mod counts both files.
void atf_comp::comptest_acr_FileModCount() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:$tempdir -insert -write -print:N");
    atf_comp::ProcWrite(proc, "gendb.dispsig  dispsig:xx.yy  signature:9");
    atf_comp::ProcWrite(proc, "dmmeta.ctype  ctype:xx.Yy  comment:''");
}

// Run acr with an -in path that names neither a file nor a dataset directory, and
// check that acr fails naming the path.
void atf_comp::comptest_acr_FileReadFail() {
    atf_comp::ProcStart("$bindir/acr -in:test/acr/missing ns:%");
}

// Run acr with an -in file of mode 000, and check that acr fails naming the path.
// The test leaves the file behind without a restore trap, because the tempdir wipe
// unlinks it with write permission on its directory only.  The test assumes an
// unprivileged runner.
void atf_comp::comptest_acr_FileReadDeny() {
    atf_comp::ProcStart("bash -c 'touch $tempdir/in.ssim && chmod 000 $tempdir/in.ssim"
                        " && $bindir/acr -in:$tempdir/in.ssim ns:%'");
}

// Insert a dispsig row and a dev.gitfile row with acr -insert -write -g into a
// dataset whose ssimfile writes fail.  Check that acr names both paths, exits 2
// and prints the git script for -g in place of running it.
// The checked-in fixture holds a file named gendb and another named dev where each
// ssimfile's parent directory would go, so the writes fail.  Running the script
// while the row is off disk would move the worktree away from the database.
void atf_comp::comptest_acr_FileWriteFail() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:test/acr/writefail -insert -write -g -print:N");
    atf_comp::ProcWrite(proc, "gendb.dispsig  dispsig:xx.yy  signature:9");
    atf_comp::ProcWrite(proc, "dev.gitfile  gitfile:test/acr/writefail/newsrc");
}

void atf_comp::comptest_acr_GitTrigger1() {
    atf_comp::ProcStart("$bindir/acr gitfile:cpp/acr/git.cpp -del -g");
}

// Rename a dev.gitfile row into a directory that is still missing, and check that
// acr -g moves the file there:
// 1. Make a git repository in the tempdir, and stage a/x.txt in it.
// 2. Make a dataset whose one dev.gitfile row names a/x.txt.
// 3. Rename the row to b/c/x.txt with acr -rename -write -g.
// 4. Check that acr exits 0, that b/c/x.txt holds the file, and that the row
//    names b/c/x.txt.
void atf_comp::comptest_acr_GitRenameNewDir() {
    atf_comp::ProcStart("bash -c 'cd $tempdir && git init -q . && mkdir -p d/dev a"
                        " && echo hello > a/x.txt && git add a/x.txt"
                        " && printf \"dev.gitfile  gitfile:a/x.txt\\n\" > d/dev/gitfile.ssim"
                        " && $topdir/$bindir/acr -in:d -schema:$topdir/data gitfile:a/x.txt -rename:b/c/x.txt -write -g -print:N;"
                        " echo acr_exit:$$?; cat b/c/x.txt; cat d/dev/gitfile.ssim'");
}

void atf_comp::comptest_acr_Insert() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -insert ns:ns%");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe      license:GPL   comment:\"This record will be inserted\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns2        nstype:lib      license:GPL   comment:\"So will this one\"");
}

void atf_comp::comptest_acr_InsertDelete() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -insert");
    atf_comp::ProcWrite(proc, "acr.insert dmmeta.ns ns:ttt");
    atf_comp::ProcWrite(proc, "acr.delete dmmeta.ns ns:ttt");
}

void atf_comp::comptest_acr_Merge() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -merge ns:acr");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:acr        nstype:lib         comment:\"nstype attribute will be updated\"");
}

void atf_comp::comptest_acr_Meta1() {
    atf_comp::ProcStart("$bindir/acr anonfld -meta -report:N");
}

// Run acr -meta over a dataset given by -in, and check that it answers from the
// directory that -schema names:
// 1. Make dataset d with one dev.license row, and query license:% over it.
// 2. Query license:% with -meta, and check that the ctype dev.License and its
//    fields print as they do against the tree.
// 3. Query % with -meta, and check that 2 lines name the ctype dev.License and 3
//    name dmmeta.Ctype.
// 4. Copy the schema's dmmeta, and run -meta -write with -schema naming the copy.
// 5. Check that the run reports n_file_mod:0, that the dataset keeps its one file,
//    and that the copy stays identical to the original.
// The test strips the padding from the counts, which BSD wc adds and GNU wc omits.
void atf_comp::comptest_acr_MetaDset() {
    atf_comp::ProcStart("bash -c 'cd $tempdir && mkdir -p d/dev"
                        " && printf \"dev.license  license:MIT  proprietary:N  copyleft:N  comment:\\\"\\\"\\n\" > d/dev/license.ssim"
                        " && $topdir/$bindir/acr -in:d -schema:$topdir/data license:% -report:N"
                        " && $topdir/$bindir/acr -in:d -schema:$topdir/data license:% -meta -report:N"
                        " && $topdir/$bindir/acr -in:d -schema:$topdir/data % -meta -report:N > all.txt"
                        " && grep -c \"ctype:dev.License \" all.txt && grep -c \"ctype:dmmeta.Ctype \" all.txt"
                        " && mkdir s && cp -r $topdir/data/dmmeta s/dmmeta"
                        " && $topdir/$bindir/acr -in:d -schema:s license:% -meta -write -print:N | grep -o \"n_file_mod:[0-9]*\""
                        " && find d -type f | wc -l | tr -d \" \" && diff -rq $topdir/data/dmmeta s/dmmeta | wc -l | tr -d \" \"'");
}

void atf_comp::comptest_acr_Meta2() {
    atf_comp::ProcStart("$bindir/acr ftuple -meta");
}

void atf_comp::comptest_acr_Meta3() {
    atf_comp::ProcStart("$bindir/acr ftuple -meta -cmt");
}

void atf_comp::comptest_acr_NullTrunc() {
    atf_comp::ProcStart("$bindir/acr ns -report:N | $bindir/acr -trunc -insert");
}

void atf_comp::comptest_acr_QueryCtype() {
    atf_comp::ProcStart("$bindir/acr dmmeta.ctype:dmmeta.Ctype");
}

// Print a table whose rows refer to rows of the same table, and check that it
// prints before every table that refers to it:
// 1. Copy dmmeta, and add dsmp.node, whose row names its parent node, and
//    dsmp.grant, whose row names a node, with acr -insert -write.
// 2. Feed acr one grant and three nodes, dependents first, and print them all.
// 3. Check that the nodes print first, sorted by key with a parent before its
//    children, and that the grant prints after them.
void atf_comp::comptest_acr_SelfRefOrder() {
    atf_comp::FProc &setup = atf_comp::ProcStart("bash -c 'rm -rf $tempdir/s && mkdir -p $tempdir/s && cp -r data/dmmeta $tempdir/s/dmmeta"
                                                 " && $bindir/acr -in:$tempdir/s -insert -write -print:N -report:N'");
    atf_comp::ProcWrite(setup, "dmmeta.ns  ns:dsmp  nstype:ssimdb  license:GPL  comment:''");
    atf_comp::ProcWrite(setup, "dmmeta.ctype  ctype:dsmp.Grant  comment:''");
    atf_comp::ProcWrite(setup, "dmmeta.ctype  ctype:dsmp.Node  comment:''");
    atf_comp::ProcWrite(setup, "dmmeta.field  field:dsmp.Grant.grant  arg:algo.cstring  reftype:Val  dflt:''  comment:''");
    atf_comp::ProcWrite(setup, "dmmeta.field  field:dsmp.Grant.node  arg:dsmp.Node  reftype:Pkey  dflt:''  comment:''");
    atf_comp::ProcWrite(setup, "dmmeta.field  field:dsmp.Node.node  arg:algo.cstring  reftype:Val  dflt:''  comment:''");
    atf_comp::ProcWrite(setup, "dmmeta.field  field:dsmp.Node.parent  arg:dsmp.Node  reftype:Pkey  dflt:''  comment:''");
    atf_comp::ProcWrite(setup, "dmmeta.ssimfile  ssimfile:dsmp.grant  ctype:dsmp.Grant");
    atf_comp::ProcWrite(setup, "dmmeta.ssimfile  ssimfile:dsmp.node  ctype:dsmp.Node");
    atf_comp::ProcWrite(setup, "dmmeta.ssimsort  ssimfile:dsmp.node  sortfld:dsmp.Node.node  comment:''");
    atf_comp::ProcWriteEof(setup);
    atf_comp::ProcWait(setup);
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- -schema:$tempdir/s % -report:N");
    atf_comp::ProcWrite(proc, "dsmp.grant  grant:g1  node:a/b");
    atf_comp::ProcWrite(proc, "dsmp.node  node:a/b  parent:a");
    atf_comp::ProcWrite(proc, "dsmp.node  node:a  parent:''");
    atf_comp::ProcWrite(proc, "dsmp.node  node:''  parent:''");
}

void atf_comp::comptest_acr_RenameCollision() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- ns:ns1 -rename ns2");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe      license:GPL   comment:''");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns2      nstype:ssimdb    license:GPL  comment:''");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns3         nstype:protocol    license:GPL   comment:''");
}

void atf_comp::comptest_acr_RenameField() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- field:dmmeta.Ns.nstype -rename dmmeta.Ns.blah");
    atf_comp::ProcWrite(proc, "dmmeta.field  field:dmmeta.Ns.nstype  arg:dmmeta.Nstype  reftype:Pkey  dflt:''  comment:\"Namespace type\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe      license:GPL   comment:''");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns2      nstype:ssimdb    license:GPL  comment:''");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns3         nstype:protocol    license:GPL   comment:''");
}

void atf_comp::comptest_acr_RenameRecord() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- target:samp -rename:xyz");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:samp  nstype:exe  license:GPL  comment:''");
    atf_comp::ProcWrite(proc, "dev.target  target:samp  compat:%-%g%.%-%");
    atf_comp::ProcWrite(proc, "dev.targdep  targdep:samp.algo_lib  comment:''");
    atf_comp::ProcWrite(proc, "dev.targsrc  targsrc:samp/cpp/samp/1.cpp          comment:''");
    atf_comp::ProcWrite(proc, "dev.targsrc  targsrc:samp/cpp/samp/2.cpp      comment:''");
}

void atf_comp::comptest_acr_Replace() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -replace ns:ns%");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe      license:xx   comment:\"This record will be replaced\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:lib      license:yy   comment:\"This record will remain\"");
}

void atf_comp::comptest_acr_Select() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- ns:nsi%");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns3         nstype:protocol    license:GPL   comment:\"This will NOT be selected\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:nsi1        nstype:exe      license:GPL   comment:\"This will be selected\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:nsi2      nstype:ssimdb    license:GPL  comment:\"This will be selected\"");
}

void atf_comp::comptest_acr_SelectInProcSubst() {
    atf_comp::ProcStart("$bindir/acr -in:<(echo 'dmmeta.ns  ns:nsi1  nstype:exe  license:GPL  comment:\"This will be selected\"' && echo 'dmmeta.ns  ns:other  nstype:lib  license:GPL  comment:\"This will NOT be selected\"') ns:nsi%");
}

void atf_comp::comptest_acr_SelectStdin() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -sel");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:acr");
}

void atf_comp::comptest_acr_SelectTree() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- ctype:command.acr -t");
    atf_comp::ProcWrite(proc, "dev.license  license:GPL  comment:''");
    atf_comp::ProcWrite(proc, "dmmeta.nstype  nstype:protocol  comment:\"Protocol (not a target)\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:command  nstype:protocol  license:GPL  comment:\"Command line descriptions\"");
    atf_comp::ProcWrite(proc, "dmmeta.ctype  ctype:command.acr  comment:''");
    atf_comp::ProcWrite(proc, "dmmeta.field  field:command.acr.query  arg:algo.cstring  reftype:Val  dflt:'\"\"'  comment:\"Regx to match record\"");
    atf_comp::ProcWrite(proc, "dmmeta.anonfld  field:command.acr.query  comment:''");
    atf_comp::ProcWrite(proc, "dmmeta.field  field:command.acr.schema    arg:algo.cstring  reftype:Val  dflt:'\"data\"'  comment:\"Directory for initializing acr meta-data\"");
    atf_comp::ProcWrite(proc, "dmmeta.floadtuples  field:command.acr.schema    comment:''");
    atf_comp::ProcWrite(proc, "gendb.ctypelen  ctype:command.acr  len:192  alignment:8  padbytes:21");
    atf_comp::ProcWrite(proc, "dmmeta.field  field:acr.FDb.cmdline  arg:command.acr  reftype:Val  dflt:''  comment:\"command line\"");
    atf_comp::ProcWrite(proc, "dmmeta.ccmdline  ctype:command.acr  read:Y  basecmdline:algo_lib.FDb.cmdline  comment:''");
}

void atf_comp::comptest_acr_TooManyArgs() {
    atf_comp::ProcStart("$bindir/acr x y");
}

void atf_comp::comptest_acr_Trunc() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -insert -trunc -report:N");
    atf_comp::ProcWrite(proc, "dev.timefmt timefmt:xyz");
}

// Run acr % -write over a file that holds a blank line, a comment line and a tuple
// of an unknown ctype.  Check that acr reports the unknown tuple, exits nonzero
// and leaves the file as it was, and that the other lines draw no report.
void atf_comp::comptest_acr_UnknownCtype() {
    atf_comp::ProcStart("bash -c 'printf \"\\n# comment line\\ndmmeta.nss  nss:foo\\ndmmeta.ns  ns:zzz  nstype:exe  license:GPL\\n\" > $tempdir/t.ssim"
                        "; $bindir/acr % -write -in:$tempdir/t.ssim"
                        "; echo acr_exit:$$?; cat $tempdir/t.ssim'");
}

void atf_comp::comptest_acr_UpdateBad() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -update ns:ns%");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe      license:GPL   comment:\"Namespace doesn't exist, but not a failure\"");
}

void atf_comp::comptest_acr_UpdateGood() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -update ns:acr");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:acr        nstype:lib      license:zzz   comment:\"Namespace exists, attribute will be updated\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:acr        nstype:ssimdb   comment:\"Namespace exists, attribute will be updated\"");
}

void atf_comp::comptest_acr_Where() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -in:- ns -where:nstype:protocol");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe      license:GPL   comment:''");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns2      nstype:ssimdb    license:GPL  comment:''");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns3         nstype:protocol    license:GPL   comment:''");
}

// Insert a citest row that leaves out its cijob under acr -insert -check, and
// check that the row passes at its default cijob:normalize.
void atf_comp::comptest_acr_CheckDflt() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -insert -check");
    atf_comp::ProcWrite(proc, "atfdb.citest citest:checkdflt");
}

// Write a row that holds an attribute its ctype does not declare.
// 1. Write a one-row file whose row has the attribute bogus, with acr -write.
// 2. Check that acr prints nothing about the attribute and exits 0.
// 3. Check that the file no longer holds the attribute.
void atf_comp::comptest_acr_DropAttr() {
    atf_comp::ProcStart("bash -c 'printf \"gendb.dispsig  dispsig:a.X  signature:1  bogus:7\\n\" > $tempdir/t.ssim"
                        "; $bindir/acr -write -in:$tempdir/t.ssim % 2>&1"
                        "; echo acr_exit:$$?; cat $tempdir/t.ssim'");
}

// Insert a row that names acr.rowid twice, as acr_dm -rowid prints a row read with -rowid.
// 1. Write an unsorted file with rows A and C.
// 2. Insert row B with acr.rowid:0.5, then acr.rowid:9, with acr -insert -write.
// 3. Check that acr reports no acr.attr_drop and exits 0.
// 4. Check that the file holds A, B, C: the first rowid placed B.
void atf_comp::comptest_acr_RowidRepeat() {
    atf_comp::ProcStart("bash -c 'printf \"dmmeta.sorttype  sorttype:A  comment:\\\"\\\"\\ndmmeta.sorttype  sorttype:C  comment:\\\"\\\"\\n\" > $tempdir/t.ssim"
                        "; printf \"dmmeta.sorttype  sorttype:B  comment:\\\"\\\"  acr.rowid:0.5  acr.rowid:9\\n\""
                        " | $bindir/acr -insert -write -in:$tempdir/t.ssim 2>&1"
                        "; echo acr_exit:$$?; cat $tempdir/t.ssim'");
}
