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
// Source: cpp/atf_comp/src_ed.cpp -- Comptests for src_ed
//
// Comptests for src_ed, which reads, checks and rewrites source files as blocks.  A test
// writes its files into its tempdir, runs src_ed from there (RunSrcEd) on a dataset under
// test/src_ed/ that names them by relative path, and checks each result with one C++ line.
// Write denial is composed by DenyWriteCmd, and read failure by a missing file.

#include "include/algo.h"
#include "include/atf_comp.h"

// -----------------------------------------------------------------------------

// Write TEXT to FILE, a path under the test's tempdir, creating its directory.
static void WriteTempFile(strptr file, strptr text) {
    tempstr path(atf_comp::TempPath(file));
    algo::CreateDirRecurse(algo::GetDirName(path));
    algo::StringToFile(text, path);
}

// -----------------------------------------------------------------------------

// Return the text of FILE, a path under the test's tempdir.
static tempstr ReadTempFile(strptr file) {
    return algo::FileToString(atf_comp::TempPath(file), algo::FileFlags());
}

// -----------------------------------------------------------------------------

// Log each line of FILE, a path under the test's tempdir, as `FILE: <line>`, and an empty
// line as `FILE:`.
static void PrintTempFile(strptr file) {
    tempstr text(ReadTempFile(file));
    ind_beg(algo::Line_curs, line, text) {
        atf_comp::Log(tempstr() << file << ":" << (ch_N(line) > 0 ? " " : "") << line);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Copy FIXTURE, a dataset under test/src_ed/ that names files by relative path, into the
// test's tempdir, run src_ed there on it with ARGS, and check that it exits with CODE.
static void RunSrcEd(strptr fixture, strptr args, int code) {
    WriteTempFile(fixture, algo::FileToString(tempstr() << "test/src_ed/" << fixture, algo::FileFlags()));
    atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "cd $tempdir && $topdir/$bindir/src_ed -in:" << fixture << " " << args), code);
}

// -----------------------------------------------------------------------------

// Record as `# check NAME:unchanged` or `NAME:rewritten` whether FILE, a path under the
// test's tempdir, still holds TEXT.
static void CheckUnchanged(strptr name, strptr file, strptr text) {
    atf_comp::Check(name, ReadTempFile(file) == text ? "unchanged" : "rewritten");
}

// -----------------------------------------------------------------------------

// Write TEXT to hdr/x.h, run src_ed -proto -write over FIXTURE, check that it exits with
// CODE, and record as NAME whether the header still holds TEXT.
static void ProtoStage(strptr name, strptr fixture, strptr text, int code) {
    WriteTempFile("hdr/x.h", text);
    RunSrcEd(fixture, "-proto -write", code);
    CheckUnchanged(name, "hdr/x.h", text);
}

// Run src_ed -proto -write on a header in a write-denied directory, and check that the
// run fails and names the path.  The seed puts junk in the update-hdr block.
void atf_comp::comptest_src_ed_FileWriteFail() {
    atf_comp::ProcStart(DenyWriteCmd("printf \"namespace xx { // update-hdr\\njunk\\n}\\n\" > ro/x.h",
                                     "$topdir/$bindir/src_ed -in:$topdir/test/src_ed/writefail.ssim -proto -write"));
}

// Run src_ed over a targsrc source file that does not exist, and check that the scan
// fails the run and names the path.
void atf_comp::comptest_src_ed_FileReadFail() {
    atf_comp::ProcStart("$bindir/src_ed -in:test/src_ed/readfail.ssim");
}

// Run src_ed -proto -write against a targsrc header that does not exist, and check
// that the rewrite pass fails the run and names the path.
void atf_comp::comptest_src_ed_ProtoReadFail() {
    atf_comp::ProcStart("$bindir/src_ed -in:test/src_ed/hdr_readfail.ssim -proto -write");
}

// Run src_ed -createmissing with a targsrc source file that does not exist, and
// check that it skips stub creation:
// 1. Write src/y.cpp with xx::ExistingFunc.
// 2. Run -createmissing -write over a universe that declares userfunc xx.NewFunc, and
//    check that it exits 1.
// 3. Check that src/y.cpp is unchanged.
void atf_comp::comptest_src_ed_CreatemissingScanFail() {
    tempstr text("void xx::ExistingFunc() {\n}\n");
    WriteTempFile("src/y.cpp", text);
    RunSrcEd("createmissing_readfail.ssim", "-createmissing -write", 1);
    CheckUnchanged("source", "src/y.cpp", text);
}

// Run src_ed -createmissing -origin:gen, which selects no hand file, and check that it
// still finds the functions the hand sources define.
// 1. Write src/y.cpp with xx::ExistingFunc, and gen/z.cpp with a comment.
// 2. Run -origin:gen -createmissing -write over a universe that declares userfunc
//    xx.ExistingFunc; check that it exits 0.
// 3. Check that src/y.cpp is unchanged.
void atf_comp::comptest_src_ed_CreatemissingOrigin() {
    tempstr text("void xx::ExistingFunc() {\n}\n");
    WriteTempFile("src/y.cpp", text);
    WriteTempFile("gen/z.cpp", "// generated\n");
    RunSrcEd("createmissing_origin.ssim", "-origin:gen -createmissing -write", 0);
    CheckUnchanged("source", "src/y.cpp", text);
}

// Run src_ed checks with -where on a file field and on none, and check which files each run
// reads and checks.
// 1. Write a/x.cpp of target xx, and c/e.cpp, an empty .cpp of no target; leave b/missing.cpp
//    of target yy unwritten.
// 2. Run -where:target:xx -check:roundtrip; check that it exits 0, never reading
//    b/missing.cpp.
// 3. Run -where:gitfile:c/% -check:stray_srcfile; check that it flags the empty c/e.cpp.
// 4. Run -check:roundtrip; check that it exits 1 naming b/missing.cpp.
void atf_comp::comptest_src_ed_WhereScope() {
    WriteTempFile("a/x.cpp", "void xx::First() {\n}\n");
    WriteTempFile("c/e.cpp", "");
    RunSrcEd("wherescope.ssim", "-where:target:xx -check:roundtrip", 0);
    RunSrcEd("wherescope.ssim", "-where:gitfile:c/% -check:stray_srcfile", 1);
    RunSrcEd("wherescope.ssim", "-check:roundtrip", 1);
}

// List four files of target xx with -select:gitfile and check each line's class in the
// counts src_ed prints:
// 1. Write src/x.cpp: a line comment, a block comment over two lines, a function with a
//    comment and one without, a block comment opened after code and closed before code,
//    and "/*" inside a string.  Check that ncode is 8, ncomment 4, nblank 2 and
//    nfunc_nocmt 1.
// 2. Write src/x.h with an update-hdr section of three lines; check that ngen is 3.
// 3. Write src/y.py with a #! line, a # comment, a # inside a string and no line end
//    after its last line; check that ncode is 2, ncomment 2 and nblank 1.
// 4. Write gen/z.cpp under a dev.gendir; check that ngen counts its every line.
// In every row ncode, ncomment, nblank and ngen sum to nline.
void atf_comp::comptest_src_ed_LineCount() {
    WriteTempFile("src/x.cpp", "// File comment\n#include \"x.h\"\n\n/* a block comment\n   over two lines */\n"
                  "// Commented function\nvoid xx::A() {\n    int x = 1; /* opens a block\n"
                  "    still comment */ int y = 2;\n    const char *s = \"/* not a comment\";\n\n}\n"
                  "void xx::B() {\n}\n");
    WriteTempFile("src/x.h", "// Header\n#pragma once\n\nnamespace xx { // update-hdr\n    void A();\n}\nint z; // trailing\n");
    WriteTempFile("src/y.py", "#!/usr/bin/env python3\n# comment\nx = \"# not\"  # trailing\n\n'''docstring'''");
    WriteTempFile("gen/z.cpp", "// gen\nint a;\n\n");
    RunSrcEd("linecount.ssim", "-origin:% -select:gitfile", 0);
}

// -----------------------------------------------------------------------------

// List the files of src_ed.LineCount with -select:gitfile and a -where on a block field, and
// check that each file's counts cover only the blocks the condition keeps.
// 1. Write src/x.cpp, a header of five lines then function xx::A with its comment (7 lines)
//    and xx::B (2 lines), and src/x.h, whose update-hdr section is its one protosect.
// 2. Run -where:srcblocktype:func; check that src/x.cpp alone prints, with nline 9, nblock 2
//    and nfunc 2, and src/x.h, which holds no function, is left out.
// 3. Run -where:srcblocktype:protosect; check that src/x.h prints with nline 3, all ngen.
// 4. Run -where:srcblocktype:func -where:name:xx.B; check that src/x.cpp prints with nline 2.
// 5. Run -where:name:xx.C; check that no file prints and the run exits 0.
void atf_comp::comptest_src_ed_LineCountBlock() {
    WriteTempFile("src/x.cpp", "// File comment\n#include \"x.h\"\n\n/* a block comment\n   over two lines */\n"
                  "// Commented function\nvoid xx::A() {\n    int x = 1; /* opens a block\n"
                  "    still comment */ int y = 2;\n    const char *s = \"/* not a comment\";\n\n}\n"
                  "void xx::B() {\n}\n");
    WriteTempFile("src/x.h", "// Header\n#pragma once\n\nnamespace xx { // update-hdr\n    void A();\n}\nint z; // trailing\n");
    RunSrcEd("linecount.ssim", "src/x.% -select:gitfile -where:srcblocktype:func", 0);
    RunSrcEd("linecount.ssim", "src/x.% -select:gitfile -where:srcblocktype:protosect", 0);
    RunSrcEd("linecount.ssim", "src/x.% -select:gitfile -where:srcblocktype:func -where:name:xx.B", 0);
    RunSrcEd("linecount.ssim", "src/x.% -select:gitfile -where:name:xx.C", 0);
}

// -----------------------------------------------------------------------------

// Run checks over files of two origins, and check that each check covers the origins its
// dev.srccheck row names.
// 1. Write gen/z.cpp and a/x.cpp, each with an invalid UTF-8 byte and a signature split over
//    two lines.
// 2. Run -origin:% -check:(encoding|baddecl); check that encoding, which covers every
//    origin, flags both files, and baddecl, which covers hand files, flags a/x.cpp alone;
//    check that it exits 3, one per finding.
void atf_comp::comptest_src_ed_CheckOrigin() {
    tempstr text("// \xff\nvoid xx::Split(int a,\n    int b) {\n}\n");
    WriteTempFile("gen/z.cpp", text);
    WriteTempFile("a/x.cpp", text);
    RunSrcEd("checkorigin.ssim", "-origin:% -check:'(encoding|baddecl)'", 3);
}

// Run the shebang check over a script with a #! line and a Python file that opens with a
// coding comment, and check that it flags only the non-portable #! line.
// 1. Write a/bash.sh opening with #!/bin/bash, and a/coding.py opening with a coding comment.
// 2. Run -check:shebang; check that it flags a/bash.sh alone and exits 1.
void atf_comp::comptest_src_ed_ShebangCoding() {
    WriteTempFile("a/bash.sh", "#!/bin/bash\necho hi\n");
    WriteTempFile("a/coding.py", "# -*- coding: utf-8 -*-\nprint(1)\n");
    RunSrcEd("shebang.ssim", "-check:shebang", 1);
}

// Run src_ed -createmissing -e without -write, and check that -e implies -write, so the
// editor opens the stub on disk.  bin/amc and bin/errlist in the tempdir stand in for the
// tools: amc prints the prototype, errlist runs its command, which prints the locations.
// 1. Write src/y.cpp with xx::Existing, and the two stand-ins.
// 2. Run -createmissing -e over a universe that declares userfunc xx.NewFunc; check that
//    it prints the stub's location, src/y.cpp:4.
// 3. Check that src/y.cpp now holds the stub.
void atf_comp::comptest_src_ed_CreatemissingEdit() {
    tempstr text("void xx::Existing() {\n}\n");
    WriteTempFile("src/y.cpp", text);
    WriteTempFile("bin/amc", "#!/bin/sh\necho 'void xx::NewFunc();'\n");
    WriteTempFile("bin/errlist", "#!/bin/sh\n\"$@\"\n");
    atf_comp::ProcWait(atf_comp::ProcStart("chmod +x $tempdir/bin/amc $tempdir/bin/errlist"));
    RunSrcEd("createmissing_edit.ssim", "-createmissing -e", 0);
    atf_comp::Check("stub", ReadTempFile("src/y.cpp") != text ? "written" : "missing");
}

// Run src_ed -proto -write on a header whose second update-hdr section is unterminated
// after the first one closed, and check that the run names the file, exits 1 and leaves
// the header unchanged.
void atf_comp::comptest_src_ed_ProtoUnterminated() {
    ProtoStage("header", "unterminated.ssim", "namespace xx { // update-hdr\n}\nnamespace yy { // update-hdr\nvoid Dropped();\n", 1);
}

// Run src_ed -proto -write over a source that ends inside a function, and check that the
// run exits 1 and leaves the header unchanged, since the scan is incomplete.
// 1. Write src/y.cpp with a function cut off before its closing brace.
// 2. Write hdr/x.h with a section, run src_ed -proto -write, and check that it exits 1
//    and leaves the header unchanged.
void atf_comp::comptest_src_ed_UnfinishedFunc() {
    WriteTempFile("src/y.cpp", "void xx::Foo() {\n    body();\n");
    ProtoStage("header", "unfinished.ssim", "namespace xx { // update-hdr\nvoid OldFunc();\n}\n", 1);
}

// Scan functions whose template list holds a parenthesized default argument beside a
// function-pointer parameter.  Print the index rows, and check that they key the
// functions as xx.Paren and xx.Fnptr.
void atf_comp::comptest_src_ed_TemplateParenDefault() {
    WriteTempFile("src/y.cpp", "template<bool B = (4 > 2), void (*F)(int)> inline void xx::Paren(int a) {\n}\n"
                  "template<typename T, void (*F)(T)> inline void xx::Fnptr(T t) {\n}\n");
    RunSrcEd("template.ssim", "-where:srcblocktype:func", 0);
}

// Scan one function per return-type shape with src_ed -check:iffy, and check that
// the iffy 'bigret' check reports exactly the functions that return cstring by value,
// and that the run exits with their count, 4.
// The check strips the template list before it finds the parameter list, because that
// list can hold parens of its own.  The fixture holds these shapes in source order:
//
//   signature shape                                | expected
//   ------------------------------------------------ --------
//   cstring ret                                    | bigret
//   tempstr ret                                    | silent
//   cstring & ret                                  | silent
//   cstring * ret                                  | silent
//   template<class T> cstring ret                  | bigret
//   template<typename T, void (*F)(T)> cstring ret  | bigret
//   template<cstring (*F)(int)> void ret           | silent
//   template<class T, int *P> cstring ret          | bigret
//   template<typename T, void (*F)(T)> cstring & ret | silent
void atf_comp::comptest_src_ed_TemplateIffyRet() {
    WriteTempFile("src/y.cpp", "cstring xx::PlainRet() {\n}\n"
                  "tempstr xx::PlainTempstr() {\n}\n"
                  "cstring &xx::PlainRef() {\n}\n"
                  "cstring *xx::PlainPtr() {\n}\n"
                  "template<class T> cstring xx::TmplRet(T t) {\n}\n"
                  "template<typename T, void (*F)(T)> cstring xx::FnptrRet(T t) {\n}\n"
                  "template<cstring (*F)(int)> void xx::FnptrCstringParam(int a) {\n}\n"
                  "template<class T, int *P> cstring xx::TmplPtrParam(T t) {\n}\n"
                  "template<typename T, void (*F)(T)> cstring &xx::FnptrRetRef(T t) {\n}\n");
    RunSrcEd("template.ssim", "-check:iffy", 4);
}

// Run src_ed -proto -write with a targsrc source file that does not exist, and check
// that the run exits 1 and leaves the header unchanged, prototype included.
void atf_comp::comptest_src_ed_ProtoScanFail() {
    ProtoStage("header", "scan_readfail.ssim", "namespace xx { // update-hdr\nvoid OldFunc();\n}\n", 1);
}

// Load gendb.cppsym keys across the whole 250-character width, and check that each
// key stays its own row:
// 1. Write four functions to src/y.cpp.
// 2. Run src_ed -where:srcblocktype:func over cppsym_width.ssim, and check that its four keys
//    load as distinct rows, each bound to its own function and acrkey.
// 3. Run src_ed over cppsym_toolong.ssim, and check that it rejects the key naming
//    the limit and exits 1.
void atf_comp::comptest_src_ed_CppsymKeyWidth() {
    WriteTempFile("src/y.cpp", "void xx::ShortName() {\n}\n"
                  "void xx::NearTwinKeyThatAgreesUpToTheFiftiethCharacterThenAlpha() {\n}\n"
                  "void xx::NearTwinKeyThatAgreesUpToTheFiftiethCharacterThenBravo() {\n}\n"
                  "void xx::CppsymKeyExactlyAtTheLimitPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadPadP() {\n}\n");
    RunSrcEd("cppsym_width.ssim", "-where:srcblocktype:func", 0);
    RunSrcEd("cppsym_toolong.ssim", "-where:srcblocktype:func", 1);
}

// Scan one function per comment-line shape with src_ed -proto -write, print the
// header, and check which comment lines the header mirrors.  A divider line ends the
// comment above it; a table rule or a section title is comment text, so a rule line
// breaks its dashes with another character.  The fixture holds these shapes in order:
//
//   comment line in the middle of a comment  | mirrored
//   ------------------------------------------ ------------------
//   none, a one-line comment                 | the line
//   a divider of dashes                      | below the divider
//   a banner of slashes                      | below the banner
//   a banner of slashes behind a `//`        | below the banner
//   a slash run under the seventeen bound    | every line
//   a slash run around a word                | every line
//   a table rule of two dash runs            | every line
//   a section marker, dashes around a word   | every line
//   a dash run under the twenty-dash bound   | every line
//   a table rule broken by a pipe            | every line
//   a table rule of dashes alone             | below the rule
void atf_comp::comptest_src_ed_Precomment() {
    WriteTempFile("src/x.h", "namespace xx { // update-hdr\n}\n");
    WriteTempFile("src/y.cpp", "// plain leading comment\nvoid xx::Plain() {\n}\n"
                  "// above the divider\n// ----------------------------------------\n// below the divider\nvoid xx::Divider() {\n}\n"
                  "// above the banner\n/////////////////////////////////////////\n// below the banner\nvoid xx::Banner() {\n}\n"
                  "// above the comment banner\n// //////////////////////////////////////\n// below the comment banner\nvoid xx::CommentBanner() {\n}\n"
                  "// above the short slash run\n// //////////\n// below the short slash run\nvoid xx::ShortSlashRun() {\n}\n"
                  "// above the slash title\n// //////// Section ////////////////////\n// below the slash title\nvoid xx::SlashTitle() {\n}\n"
                  "// what TableRule does\n//\n//   shape                  | expected\n//   ---------------------- ----------\n//   a row                  | a result\nvoid xx::TableRule() {\n}\n"
                  "// above the section marker\n// ---- Section ------------------------\n// below the section marker\nvoid xx::Section() {\n}\n"
                  "// above the short run\n// ----------\n// below the short run\nvoid xx::ShortRun() {\n}\n"
                  "// above the pipe rule\n//   ----------------------|----------------------\n// below the pipe rule\nvoid xx::PipeRule() {\n}\n"
                  "// above the bare rule\n//   ----------------------------------------\n// below the bare rule\nvoid xx::BareRule() {\n}\n");
    RunSrcEd("precomment.ssim", "-proto -write", 0);
    PrintTempFile("src/x.h");
}

// Locate the closing brace of an update-hdr section over one header that carries every
// shape the rule must place.  A section closes on the lines that return the body to the
// nesting level its marker opened, and braces inside comments, strings, character
// literals and raw strings nest no C++.  The golden pins that hand-written lines below
// a section come back verbatim, and that a section opened over two lines keeps its
// brace line.
void atf_comp::comptest_src_ed_SectionClose() {
    WriteTempFile("hdr/x.h", algo::FileToString("test/src_ed/sectionclose.hdr", algo::FileFlags()));
    RunSrcEd("sectionclose.ssim", "-proto -write", 0);
    PrintTempFile("hdr/x.h");
}

// Rewrite a header whose update-hdr sections cover the shapes a marker line can take,
// and check which namespace's functions each section receives:
// 1. Copy sectionns.hdr to hdr/x.h.  Write src/y.cpp with one function in every
//    namespace the markers name, in each namespace a raw-byte reader would name, and
//    at global scope.
// 2. Run src_ed -proto -write, and print hdr/x.h.
// 3. Check that the sections opening one, two and three namespaces, and the one whose
//    brace stands on the next line, each hold exactly one prototype.
// 4. Check the same for the five spellings: `scope1::scope2`, an attribute, an
//    attribute with a string argument, a qualified attribute, and a comment.
// 5. Check the same for the five sections with comment or literal text after the name.
// 6. Check that no section declares the functions in `deprecated`, `visibility`, `run`,
//    `rest` and `bar`, or the global function.
// A section's body stands inside its innermost namespace, so the prototypes are those
// whose definition names that namespace.
void atf_comp::comptest_src_ed_SectionNs() {
    WriteTempFile("hdr/x.h", algo::FileToString("test/src_ed/sectionns.hdr", algo::FileFlags()));
    WriteTempFile("src/y.cpp", "void solo::Solo() {\n}\nvoid outer::Outer() {\n}\nvoid inner::Inner() {\n}\n"
                  "void deep1::Deep1() {\n}\nvoid deep2::Deep2() {\n}\nvoid deep3::Deep3() {\n}\n"
                  "void twoline::Twoline() {\n}\nvoid scope2::Scope2() {\n}\nvoid attr::Attr() {\n}\n"
                  "void cmt::Cmt() {\n}\nvoid attrarg::Attrarg() {\n}\nvoid attrqual::Attrqual() {\n}\n"
                  "void cmtparen::Cmtparen() {\n}\nvoid cmtword::Cmtword() {\n}\nvoid lastword::Lastword() {\n}\n"
                  "void litword::Litword() {\n}\nvoid rawword::Rawword() {\n}\nvoid deprecated::Deprecated() {\n}\n"
                  "void visibility::Visibility() {\n}\nvoid run::Run() {\n}\nvoid rest::Rest() {\n}\n"
                  "void bar::Bar() {\n}\nvoid Global() {\n}\n");
    RunSrcEd("sectionns.ssim", "-proto -write", 0);
    PrintTempFile("hdr/x.h");
}

// Rewrite a header whose update-hdr marker line names no namespace, and check that
// src_ed refuses to fill it:
// 1. Write src/y.cpp with a function Global at global scope and named::Named.
// 2. In stage anon, write `namespace { // update-hdr` to hdr/x.h, run src_ed
//    -proto -write, and check that the run exits 1 and leaves the header unchanged.
// 3. In stage named, write `namespace named { // update-hdr`, run it, check that it
//    rewrites the header at exit 0, and print it.
void atf_comp::comptest_src_ed_SectionUnnamed() {
    WriteTempFile("src/y.cpp", "void Global() {\n}\nvoid named::Named() {\n}\n");
    ProtoStage("anon", "sectionns.ssim", "namespace { // update-hdr\nvoid Old();\n}\n", 1);
    ProtoStage("named", "sectionns.ssim", "namespace named { // update-hdr\nvoid Old();\n}\n", 0);
    PrintTempFile("hdr/x.h");
}

// Rewrite headers whose update-hdr marker line closes its own section or leaves open a
// brace that none of its namespaces opened, and check that src_ed refuses each:
// 1. In stage selfclose, run -proto -write on `namespace foo { void A(); } // update-hdr`,
//    and check that the run exits 1 and leaves the header unchanged.
// 2. In stage closeouter, do the same for `namespace inner { void A(); }} // update-hdr`.
// 3. In stage structopen, do the same for `namespace foo { struct S { // update-hdr`.
// 4. In stage innerclosed, do the same for
//    `namespace one { namespace two { } // update-hdr`.
// 5. In stage control, run it on an ordinary section, and check that it rewrites at exit 0.
// 6. In stage innerbrace, run it on `namespace foo { struct S {}; // update-hdr`, check
//    that it rewrites the header at exit 0, and print the header.
// The prototypes go above the line that closes the section, which these shapes leave
// no place.
void atf_comp::comptest_src_ed_SectionBodyless() {
    ProtoStage("selfclose", "unterminated.ssim", "namespace foo { void A(); } // update-hdr\nvoid KeepMe();\n", 1);
    ProtoStage("closeouter", "unterminated.ssim", "namespace outer {\nnamespace inner { void A(); }} // update-hdr\nnamespace zz {\nstruct S {\n    int a;\n};\n}\n", 1);
    ProtoStage("structopen", "unterminated.ssim", "namespace foo { struct S { // update-hdr\n    int a;\n};\nvoid Old();\n}\n", 1);
    ProtoStage("innerclosed", "unterminated.ssim", "namespace one { namespace two { } // update-hdr\nvoid Old();\n}\n", 1);
    ProtoStage("control", "unterminated.ssim", "namespace foo { // update-hdr\nvoid A();\n}\n", 0);
    ProtoStage("innerbrace", "unterminated.ssim", "namespace foo { struct S {}; // update-hdr\nvoid A();\n}\nvoid KeepMe();\n", 0);
    PrintTempFile("hdr/x.h");
}

// Refuse the shapes where the depth an update-hdr section reaches and the text of its
// closing line disagree, such as a hand-written declaration on the namespace's brace
// line, a stray brace after a section, or a macro brace (src_ed.SectionNested).  Each
// refused stage checks the exit code and that the header is unchanged.  The last stage
// is the control: an ordinary section rewritten at exit 0 and printed.
void atf_comp::comptest_src_ed_SectionUneven() {
    ProtoStage("sharedline", "unterminated.ssim", "namespace foo { // update-hdr\nvoid B(); }\nvoid KeepMe();\n", 1);
    ProtoStage("strayafter", "unterminated.ssim", "namespace foo { // update-hdr\nvoid A();\n}\n#define OPENBLOCK {\n", 1);
    ProtoStage("control", "unterminated.ssim", "namespace foo { // update-hdr\nvoid Old();\n}\nvoid KeepMe();\n", 0);
    PrintTempFile("hdr/x.h");
}

// Refuse a section whose body holds hand-written code that carries a brace, which the
// rewrite would drop.  The stages are an inline definition on one line and on three, a
// struct, a pair of block macros, a namespace the body opens, and a line that closes the
// marker's namespace and opens another.  Each refused stage checks the exit code and that
// the header is unchanged; the control moves the definition below the section.
void atf_comp::comptest_src_ed_SectionNested() {
    ProtoStage("oneline", "unterminated.ssim", "namespace xx { // update-hdr\ninline int Bar() { return 1; }\n}\n", 1);
    ProtoStage("threeline", "unterminated.ssim", "namespace xx { // update-hdr\ninline int Bar() {\n    return 1;\n}\n}\n", 1);
    ProtoStage("struct", "unterminated.ssim", "namespace xx { // update-hdr\nstruct S {\n    int a;\n};\nvoid Old();\n}\n", 1);
    ProtoStage("macro", "unterminated.ssim", "namespace xx { // update-hdr\n#define BEGIN {\n#define END }\nvoid Old();\n}\n", 1);
    ProtoStage("namespace", "unterminated.ssim", "namespace xx { // update-hdr\nnamespace body {\nvoid Old();\n}\n}\n", 1);
    ProtoStage("reopen", "unterminated.ssim", "namespace xx { // update-hdr\n} namespace yy {\nvoid Old();\n}\n", 1);
    ProtoStage("control", "unterminated.ssim", "namespace xx { // update-hdr\n}\nnamespace xx {\ninline int Bar() { return 1; }\n}\n", 0);
    PrintTempFile("hdr/x.h");
}

// Rewrite one header that holds every shape the update-hdr section-open rule must
// judge, and check that only the real markers open a section:
// 1. Copy sectionopen.hdr to hdr/x.h, and write src/y.cpp with requoted::Requoted.
// 2. Run src_ed -proto -write, and print hdr/x.h.
// 3. Check that the look-alike markers open no section: in a block comment, behind a
//    `//`, in an unclosed block comment, and in a string literal.
// 4. Check that the tags inside raw strings open no section, including one spanning lines.
// 5. Check that two look-alike markers after a `//` comment ending in a backslash open
//    no section.
// 6. Check that `namespace requoted { /* was: // update-hdr */ // update-hdr` rewrites
//    and holds the prototype of requoted::Requoted under the banner of src/y.cpp.
// 7. Check that a real marker whose trailing comment ends in a backslash rewrites.
// 8. Check that every other line comes back byte for byte.
// A line opens a section only when the compiler reads its namespace and tag as code.
void atf_comp::comptest_src_ed_SectionOpen() {
    WriteTempFile("hdr/x.h", algo::FileToString("test/src_ed/sectionopen.hdr", algo::FileFlags()));
    WriteTempFile("src/y.cpp", "void requoted::Requoted() {\n}\n");
    RunSrcEd("sectionns.ssim", "-proto -write", 0);
    PrintTempFile("hdr/x.h");
}

// Run src_ed -proto -write on a header whose first update-hdr section never closes
// and whose second one does.  Check that the run exits 1 and leaves the file
// unchanged, because a write would lose every line between the two markers.
void atf_comp::comptest_src_ed_SectionOpenTwice() {
    ProtoStage("header", "sectionclose.ssim", "namespace c1 { // update-hdr\nvoid Dropped();\nnamespace c2 { // update-hdr\n}\n", 1);
}

// Select generated functions by the key amc writes above each one, and check that the
// name still selects them:
// 1. Write a generated source with a step-list function, a step function, and a
//    function whose comment has no key line.
// 2. Select by xx.FDb._db.Steps, by xx.FDb.cd_elect.%, and by xx.Steps.
// 3. Check that each run prints only the functions its pattern names.
void atf_comp::comptest_src_ed_GenKey() {
    WriteTempFile("src/gen/xx_gen.cpp", "// --- xx.FDb._db.Steps\n// Call every step\nvoid xx::Steps() {\n}\n\n"
                  "// --- xx.FDb.cd_elect.Call\ninline static void xx::cd_elect_Call() {\n}\n\n"
                  "// a function with no key line\nvoid xx::Plain() {\n}\n");
    RunSrcEd("genkey.ssim", "-origin:% -where:genkey:xx.FDb._db.Steps -loc", 0);
    RunSrcEd("genkey.ssim", "-origin:% -where:genkey:xx.FDb.cd_elect.% -loc", 0);
    RunSrcEd("genkey.ssim", "-origin:% -where:name:xx.Steps -loc", 0);
}

// Run src_ed -hdr -write twice over a headerless script, and check that the second run
// leaves the file unchanged.
void atf_comp::comptest_src_ed_HdrConverge() {
    WriteTempFile("ro/x.sh", "echo hi\n");
    RunSrcEd("hdr_onescript.ssim", "-hdr -write", 0);
    tempstr first(ReadTempFile("ro/x.sh"));
    RunSrcEd("hdr_onescript.ssim", "-hdr -write", 0);
    CheckUnchanged("second_run", "ro/x.sh", first);
}

// Run src_ed -hdr -proto -write over a headerless header, and check that one run writes
// both the header and the prototypes.
// 1. Write y.cpp with xx::First, and x.h with no header and an empty update-hdr section.
// 2. Run src_ed -hdr -proto -write; check that x.h holds the prototype of First.
// 3. Run it again; check that x.h is unchanged.
void atf_comp::comptest_src_ed_HdrProto() {
    WriteTempFile("y.cpp", "void xx::First() {\n}\n");
    WriteTempFile("x.h", "namespace xx { // update-hdr\n}\n");
    RunSrcEd("hdrproto.ssim", "-hdr -proto -write", 0);
    tempstr first(ReadTempFile("x.h"));
    atf_comp::Check("proto", FindStr(first, "void First();") != -1 ? "written" : "missing");
    RunSrcEd("hdrproto.ssim", "-hdr -proto -write", 0);
    CheckUnchanged("second_run", "x.h", first);
}

// Run src_ed -hdr -write against a scriptfile row whose file does not exist, and check
// that the run fails naming the path.
void atf_comp::comptest_src_ed_HdrFileReadFail() {
    RunSrcEd("hdr_onescript.ssim", "-hdr -write", 1);
}

// Run src_ed -hdr -write against a script in a write-denied directory (DenyWriteCmd), and
// check that the run fails naming the path.
void atf_comp::comptest_src_ed_HdrFileWriteFail() {
    atf_comp::ProcStart(DenyWriteCmd("echo \"echo hi\" > ro/x.sh",
                                     "$topdir/$bindir/src_ed -in:$topdir/test/src_ed/hdr_onescript.ssim -hdr -write"));
}

// Run src_ed -hdr -write against a .json scriptfile, whose comment syntax is unknown, and
// check that the run exits 1 naming the file and leaves the file unchanged.
void atf_comp::comptest_src_ed_HdrNoCmtstring() {
    WriteTempFile("ro/x.json", "{}\n");
    RunSrcEd("hdr_nocmt.ssim", "-hdr -write", 1);
    CheckUnchanged("file", "ro/x.json", "{}\n");
}

// Print the srccomment of a script, and check that it prints the header comment and writes
// nothing:
// 1. Write ro/x.sh with a shebang, a copyright line, a comment of two paragraphs, the
//    second an indented table, and a body.
// 2. Run src_ed -where:srcblocktype:srccomment -text -field:comment on it, and check that it
//    prints the comment lines without the comment string, the table keeping its columns,
//    and leaves out the copyright.
// 3. Check that the script is unchanged.
void atf_comp::comptest_src_ed_HdrComment() {
    tempstr text("#!/bin/bash\n# Copyright (C) 2024 X\n#\n# Run x.\n#\n#   x.sh run    start it\n\necho hi\n");
    WriteTempFile("ro/x.sh", text);
    RunSrcEd("hdr_onescript.ssim", "-where:srcblocktype:srccomment -text -field:comment", 0);
    CheckUnchanged("script", "ro/x.sh", text);
}

// Run src_ed -hdr -write on a script whose header comment has a blank line and an indented
// usage table, and check that the rewritten header keeps both:
// 1. Write the script with no license.
// 2. Run src_ed -hdr -write on it.
// 3. Print the script, and check that the blank line and the columns survive.
void atf_comp::comptest_src_ed_HdrCommentLayout() {
    WriteTempFile("ro/x.sh", "# Run x.\n#\n#   x.sh run    start it\n#   x.sh stop   stop it\n\necho hi\n");
    RunSrcEd("hdr_onescript.ssim", "-hdr -write", 0);
    PrintTempFile("ro/x.sh");
}

// Run src_ed -hdr -write on sources in five languages, and check that each header takes the
// comment syntax of its file and that a doc comment stays in the body:
// 1. Write x.go, v.go, y.go, z.go, x.rs, x.py, w.py, x.toml and the #!/bin/sh launcher l.ts,
//    each with its own kind of leading comment.
// 2. Run src_ed -hdr -write twice, and check that the second run changes no file.
// 3. Print the files, and check that package docs and directives keep their place, y.go's
//    comment moves into the header, x.py and x.toml take a # header, and l.ts keeps its
//    exec line next to #!/bin/sh.
void atf_comp::comptest_src_ed_HdrCmtstringExt() {
    WriteTempFile("ro/l.ts", "#!/bin/sh\n\":\" //; exec tsx \"$0\" \"$@\"\nconst x = 1;\n");
    WriteTempFile("ro/v.go", "// Package v reads a feed.\n// Source: a public market feed.\npackage v\n");
    WriteTempFile("ro/w.py", "#!/usr/bin/env python3\n# -*- coding: latin-1 -*-\nx = 1\n");
    WriteTempFile("ro/x.go", "// Package x does y.\npackage x\n");
    WriteTempFile("ro/x.py", "x = 1\n");
    WriteTempFile("ro/x.rs", "//! Crate x does y.\n\npub fn f() {}\n");
    WriteTempFile("ro/x.toml", "[package]\n");
    WriteTempFile("ro/y.go", "// How x is tested.\n\npackage x\n");
    WriteTempFile("ro/z.go", "//go:build linux\n\npackage x\n");
    RunSrcEd("hdr_langsrc.ssim", "-hdr -write", 0);
    tempstr first(atf_comp::ReadFiles("$tempdir/ro/l.ts $tempdir/ro/v.go $tempdir/ro/w.py $tempdir/ro/x.go $tempdir/ro/x.py $tempdir/ro/x.rs $tempdir/ro/x.toml $tempdir/ro/y.go $tempdir/ro/z.go"));
    RunSrcEd("hdr_langsrc.ssim", "-hdr -write", 0);
    tempstr second(atf_comp::ReadFiles("$tempdir/ro/l.ts $tempdir/ro/v.go $tempdir/ro/w.py $tempdir/ro/x.go $tempdir/ro/x.py $tempdir/ro/x.rs $tempdir/ro/x.toml $tempdir/ro/y.go $tempdir/ro/z.go"));
    atf_comp::Check("second_run", first == second ? "unchanged" : "rewritten");
    PrintTempFile("ro/l.ts");
    PrintTempFile("ro/v.go");
    PrintTempFile("ro/w.py");
    PrintTempFile("ro/x.go");
    PrintTempFile("ro/x.py");
    PrintTempFile("ro/x.rs");
    PrintTempFile("ro/x.toml");
    PrintTempFile("ro/y.go");
    PrintTempFile("ro/z.go");
}

// Run a badline whose lib is libx over four targets: libx, a linking libx, b linking a,
// and d linking none, each holding one matching line, and check that src_ed flags the
// line in libx, a and b with -check:badline, passes d, and fails the run.
void atf_comp::comptest_src_ed_BadlineLib() {
    atf_comp::ProcStart("$bindir/src_ed -in:test/src_ed/badlinelib -check:badline");
}

// -----------------------------------------------------------------------------

// Write the dataset of target xx, whose sources are the files SRCFILES, comma-separated
// paths, into fx.ssim in the test's tempdir.
static void WriteSrcFixture(strptr srcfiles) {
    tempstr text("dev.target  target:xx\n");
    ind_beg(algo::Sep_curs,srcfile,srcfiles,',') {
        text << "dev.gitfile  gitfile:" << srcfile << "\n";
        text << "dev.targsrc  targsrc:xx/" << srcfile << "  comment:\"\"\n";
    }ind_end;
    algo::StringToFile(text, atf_comp::TempPath("fx.ssim"));
}

// -----------------------------------------------------------------------------

// Print two functions with -field lists and -where on the parts of the key, and check
// which fields each prints and in what order.
// 1. Write y.cpp with xx::First on line 1 and xx::Second on line 3.
// 2. Print the blocks; check that the parts of the key, gitfile and line, are left out.
// 3. Print -field:srcblock,body; check that the key and body print, in that order.
// 4. Select with -where:line:3 and print -field:gitfile,line,name; check that only the
//    second function prints, its key parts read from the key.
// 5. Print -field:%line,block; check that line, protoline and isinline print in tuple
//    order, then block, each once.
// 6. Print -field:nosuch; check that src_ed refuses it and exits 1.
void atf_comp::comptest_src_ed_FieldRegx() {
    tempstr src(atf_comp::TempPath("y.cpp"));
    algo::StringToFile("void xx::First() {\n}\nvoid xx::Second() {\n}\n", src);
    WriteSrcFixture(src);
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/src_ed -in:$tempdir/fx.ssim -where:srcblocktype:func"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/src_ed -in:$tempdir/fx.ssim -where:srcblocktype:func -field:srcblock,body"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/src_ed -in:$tempdir/fx.ssim -where:line:3 -field:gitfile,line,name"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/src_ed -in:$tempdir/fx.ssim -where:srcblocktype:func -field:%line,srcblock"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/src_ed -in:$tempdir/fx.ssim -field:nosuch"), 1);
}

// -----------------------------------------------------------------------------

// Run src_ed -write with and without an action over a source and a header, and check that
// -write selects exactly the blocks an action wrote.
// 1. Write y.cpp with xx::First, and x.h with an empty update-hdr section between two
//    comment lines.
// 2. Run src_ed -write with no action; check that it prints no block.
// 3. Run src_ed -proto -write; check that it prints the section it filled, and neither the
//    comment lines around it nor the function.
// 4. Run src_ed -proto -write again; check that it prints no block, since the section holds.
void atf_comp::comptest_src_ed_WriteDirty() {
    tempstr src(atf_comp::TempPath("y.cpp"));
    tempstr hdr(atf_comp::TempPath("x.h"));
    algo::StringToFile("void xx::First() {\n}\n", src);
    algo::StringToFile("// keep\nnamespace xx { // update-hdr\n}\n// tail\n", hdr);
    WriteSrcFixture(tempstr() << hdr << "," << src);
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/src_ed -in:$tempdir/fx.ssim -write"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/src_ed -in:$tempdir/fx.ssim -proto -write"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/src_ed -in:$tempdir/fx.ssim -proto -write"));
}
