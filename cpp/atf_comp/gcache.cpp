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
// Source: cpp/atf_comp/gcache.cpp -- Comptests for gcache
//
// Comptests for gcache, the compiler cache.  Each test builds its own cache
// directory inside the test's tempdir and runs gcache there once per stage.

#include "include/algo.h"
#include "include/atf_comp.h"
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

// Whether the bytes of NEEDLE occur in HAY, either of which may hold NUL bytes.
static bool ContainsBytesQ(strptr hay, strptr needle) {
    return memmem(hay.elems, hay.n_elems, needle.elems, needle.n_elems) != NULL;
}

// Write TEXT to FILE under the tempdir, creating or replacing it.
static void WriteTemp(strptr file, strptr text) {
    StringToFile(text, atf_comp::TempPath(file));
}

// Return every byte of FILE under the tempdir, NUL bytes included.
static tempstr ReadTemp(strptr file) {
    algo_lib::FFildes fd;
    fd.fd = OpenRead(atf_comp::TempPath(file));
    return algo::FdToString(fd.fd);
}

// Remove FILE under the tempdir, a file or a directory tree; an absent path is fine.
static void RemoveTemp(strptr file) {
    tempstr path = atf_comp::TempPath(file);
    if (DirectoryQ(path)) {
        RemDirRecurse(path, true);
    } else {
        DeleteFile(path);
    }
}

// Create directory DIR under the tempdir, and the directories leading to it.
static void MkdirTemp(strptr dir) {
    CreateDirRecurse(atf_comp::TempPath(dir));
}

// Link NAME under the tempdir to the tree's data directory, which gcache reads
// its tables from.
static void LinkData(strptr name) {
    errno_vrfy_(symlink(algo::Zeroterm(algo::GetFullPath("data")), algo::Zeroterm(atf_comp::TempPath(name))) == 0);
}

// Return the moment every backdated file is set to, the start of 2020.
static algo::UnTime Backdate() {
    algo::UnixTime t;
    t.value = 1577836800;
    return algo::ToUnTime(t);
}

// Set the modification time of FILE under the tempdir to Backdate(), 2020-01-01.
void atf_comp::BackdateTemp(strptr file) {
    struct timeval tv[2];
    tv[0].tv_sec = algo::ToUnixTime(Backdate()).value;
    tv[0].tv_usec = 0;
    tv[1] = tv[0];
    (void)utimes(Zeroterm(atf_comp::TempPath(file)), tv);
}

// Record whether FILE under the tempdir was written since it was backdated, as
// `# check NAME:fresh`, `stale` or `absent`.
static void CheckFresh(strptr name, strptr file) {
    tempstr path = atf_comp::TempPath(file);
    strptr state = "absent";
    if (FileQ(path)) {
        state = ModTime(path) > Backdate() ? "fresh" : "stale";
    }
    atf_comp::Check(name, state);
}

// Read PROC, a gcache run, to its end, wait for exit code EXPECTED, and fill
// REPORT with the report.gcache line, blank when the run printed none.
static void FinishGcache(atf_comp::FProc &proc, int expected, report::gcache &report) {
    tempstr out = atf_comp::ProcRead(proc, "");
    atf_comp::ProcWait(proc, expected);
    report = report::gcache();
    ind_beg(algo::Line_curs, line, out) {
        (void)report::gcache_ReadStrptrMaybe(report, line);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Run gcache with ARGS from directory DIR under the tempdir (the tempdir itself when
// empty) as test stage STAGE, and wait for exit code EXPECTED.
// REPORT receives the report.gcache line, blank when the run printed none.
static void RunGcache(strptr stage, strptr dir, strptr args, report::gcache &report, int expected = 0) {
    atf_comp::Stage(stage);
    tempstr cmd;
    cmd << "cd $tempdir";
    if (ch_N(dir)) {
        cmd << "/" << dir;
    }
    cmd << " && $topdir/$bindir/gcache " << args;
    atf_comp::FProc &proc = atf_comp::ProcStart(cmd);
    FinishGcache(proc, expected, report);
}

// Return the gcache arguments compiling SOURCE to OBJECT with COMPILER under
// FLAGS, the report requested.
static tempstr CompileArgs(strptr compiler, strptr flags, strptr source, strptr object) {
    tempstr args;
    algo::ListSep ls(" ");
    args << "-report -- " << compiler;
    if (ch_N(flags)) {
        args << " " << flags;
    }
    args << " -c " << source << " -o " << object;
    return args;
}

// Set up the cache every test starts from: the data link and gcache -install on a
// directory named cache under the tempdir.
static void InstallCache() {
    LinkData("data");
    report::gcache report;
    RunGcache("install", "", "-install -dir:cache", report);
}

// Compile SOURCE to OBJECT twice with COMPILER under FLAGS, removing OBJECT and
// NOTES in between, as stages STAGE_first and STAGE_second, then record both files.
static void TryCompile(strptr stage, strptr compiler, strptr flags, strptr source, strptr object, strptr notes) {
    report::gcache report;
    RemoveTemp(object);
    RemoveTemp(notes);
    RunGcache(tempstr() << stage << "_first", "", CompileArgs(compiler, flags, source, object), report);
    RemoveTemp(object);
    RemoveTemp(notes);
    RunGcache(tempstr() << stage << "_second", "", CompileArgs(compiler, flags, source, object), report);
    atf_comp::CheckFile(tempstr() << stage << "_o", object);
    atf_comp::CheckFile(tempstr() << stage << "_gcno", notes);
}

// Run gcache -enable on a cache directory that does not exist, wrapping the command
// true, and check that gcache reports the missing directory and exits 1.
void atf_comp::comptest_gcache_CacheDirFail() {
    LinkData("data");
    report::gcache report;
    RunGcache("enable", "", "-enable -dir:nosuchdir -- true", report, 1);
}

// Restore a coverage cache hit with one half of the pair unwritable, and check that
// gcache leaves neither half fresh on its own and fails the run:
// 1. Publish x.cpp compiled with --coverage.
// 2. Hold x.o with a directory, compile again, and check that the run exits 1 and
//    the state of x.gcno.
// 3. Hold x.gcno with a directory, compile again, and check that the run exits 1 and
//    the state of x.o.
// 4. Free both paths and compile again, and check that the pair restores and the
//    run succeeds.
void atf_comp::comptest_gcache_CoverageRestoreFail() {
    InstallCache();
    WriteTemp("x.cpp", "int f(){return 1;}\n");
    report::gcache report;
    strptr compile = "-- g++ --coverage -c x.cpp -o x.o";
    RunGcache("publish", "", compile, report);
    RemoveTemp("x.o");
    RemoveTemp("x.gcno");
    MkdirTemp("x.o");
    RunGcache("ofail", "", compile, report, 1);
    atf_comp::CheckFile("ofail_gcno", "x.gcno");
    RemoveTemp("x.o");
    RemoveTemp("x.gcno");
    MkdirTemp("x.gcno");
    RunGcache("gcnofail", "", compile, report, 1);
    atf_comp::CheckFile("gcnofail_o", "x.o");
    RemoveTemp("x.gcno");
    RemoveTemp("x.o");
    RunGcache("hit", "", compile, report);
    atf_comp::CheckFile("hit_o", "x.o");
    atf_comp::CheckFile("hit_gcno", "x.gcno");
}

// One stage of gcache.CoverageBlobMiss, named STAGE: remove the object, mark the
// notes, and run the coverage compile.  The object must have bytes and the mark
// must be gone.
static void TryBlob(strptr stage) {
    report::gcache report;
    RemoveTemp("x.o");
    WriteTemp("x.gcno", "stalenotes\n");
    RunGcache(stage, "", "-report -- g++ --coverage -c x.cpp -o x.o", report);
    atf_comp::CheckFile(tempstr() << stage << "_o", "x.o");
    bool stale = ContainsBytesQ(ReadTemp("x.gcno"), "stalenotes");
    atf_comp::Check(tempstr() << stage << "_gcno", stale ? "stale" : "fresh");
}

// Forge each kind of broken coverage entry, and check that gcache counts it as a
// miss, compiles again and republishes the entry:
// 1. Publish x.cpp compiled with --coverage.
// 2. Per stage, forge one entry kind, mark x.gcno, remove x.o and compile.  Check
//    that the object is non-empty and the marked x.gcno is gone.
// 3. WHOLE: leave the entry as published, and check that it reports a hit.
// 4. Forge the notes half truncated away, an offset that describes an empty object
//    half, a bare .o under the coverage key, fewer bytes than the offset itself, and
//    the key held by a directory.  Check that each reports a miss.
// 5. AGAIN: compile once more, and check that it reports a hit.
void atf_comp::comptest_gcache_CoverageBlobMiss() {
    InstallCache();
    WriteTemp("x.cpp", "int f(){return 1;}\n");
    report::gcache report;
    RunGcache("publish", "", "-report -- g++ --coverage -c x.cpp -o x.o", report);
    tempstr blob(report.cached_file);
    TryBlob("whole");
    tempstr whole = ReadTemp(blob);
    WriteTemp(blob, ch_FirstN(whole, ch_N(whole) - GetFileSize(atf_comp::TempPath("x.gcno"))));
    TryBlob("nogcno");
    tempstr noo;
    noo << strptr("\010\0\0\0\0\0\0\0", 8) << ReadTemp("x.gcno");
    WriteTemp(blob, noo);
    TryBlob("noo");
    WriteTemp(blob, ReadTemp("x.o"));
    TryBlob("legacy");
    WriteTemp(blob, "abc");
    TryBlob("short");
    RemoveTemp(blob);
    MkdirTemp(blob);
    TryBlob("dir");
    TryBlob("again");
}

// Compile through gcache with g++ under each spelling of the coverage flags and to
// each kind of object name, and check which compiles get the coverage cache format:
// 1. Compile x.cpp under --coverage, -coverage, -ftest-coverage, -fprofile-arcs and
//    no coverage flag.
// 2. Compile x.cpp with --coverage to x.obj and to foo.
// 3. GCHNAME: compile h.hpp with --coverage to h.hpp.gch.
// Check that each compile's first run misses and the second hits, and that the notes
// come back exactly for the compiles that write them.
void atf_comp::comptest_gcache_CoverageFlag() {
    InstallCache();
    WriteTemp("x.cpp", "int f(){return 1;}\n");
    WriteTemp("h.hpp", "inline int g(){return 2;}\n");
    TryCompile("both", "g++", "--coverage", "x.cpp", "x.o", "x.gcno");
    TryCompile("dashboth", "g++", "-coverage", "x.cpp", "x.o", "x.gcno");
    TryCompile("notesonly", "g++", "-ftest-coverage", "x.cpp", "x.o", "x.gcno");
    TryCompile("arcsonly", "g++", "-fprofile-arcs", "x.cpp", "x.o", "x.gcno");
    TryCompile("plain", "g++", "", "x.cpp", "x.o", "x.gcno");
    TryCompile("obj", "g++", "--coverage", "x.cpp", "x.obj", "x.gcno");
    TryCompile("noext", "g++", "--coverage", "x.cpp", "foo", "foo.gcno");
    TryCompile("gchname", "g++", "--coverage", "h.hpp", "h.hpp.gch", "h.hpp.gcno");
}

// One stage of gcache.HitMtime, named STAGE: compile x.cpp under FLAGS and record
// whether the object and the notes were written since their backdate.
static void TryMtime(strptr stage, strptr flags) {
    report::gcache report;
    RunGcache(stage, "", CompileArgs("g++", flags, "x.cpp", "x.o"), report);
    CheckFresh(tempstr() << stage << "_o", "x.o");
    CheckFresh(tempstr() << stage << "_gcno", "x.gcno");
}

// Hit the cache in both formats over targets that are absent, backdated or
// identical, and check that every file a hit writes carries the time of that hit:
// 1. Publish x.cpp as a bare object.
// 2. BAREABSENT: remove x.o and compile.
// 3. BARESAME: backdate x.o to 2020 and compile over the same bytes.
// 4. Publish x.cpp with --coverage.
// 5. COVNONOTES: backdate x.o, remove x.gcno and compile.
// 6. COVSAME: backdate x.o and x.gcno to 2020 and compile over the same bytes.
// 7. PUBSAME: publish y.cpp with -frandom-seed=t, backdate its entry to 2020, and
//    publish it again under -force.  Check that the bytes stay the same and the
//    entry's time moves past the backdate.
// In steps 2, 3, 5 and 6 check that the report says hit:Y and that each file the hit
// writes is newer than the backdate.
void atf_comp::comptest_gcache_HitMtime() {
    InstallCache();
    WriteTemp("x.cpp", "int f(){return 1;}\n");
    report::gcache report;
    RunGcache("publish_bare", "", "-- g++ -c x.cpp -o x.o", report);
    RemoveTemp("x.o");
    TryMtime("bareabsent", "");
    atf_comp::BackdateTemp("x.o");
    TryMtime("baresame", "");
    RemoveTemp("x.o");
    RemoveTemp("x.gcno");
    RunGcache("publish_cov", "", "-- g++ --coverage -c x.cpp -o x.o", report);
    atf_comp::BackdateTemp("x.o");
    RemoveTemp("x.gcno");
    TryMtime("covnonotes", "--coverage");
    atf_comp::BackdateTemp("x.o");
    atf_comp::BackdateTemp("x.gcno");
    TryMtime("covsame", "--coverage");
    WriteTemp("y.cpp", "int g(){return 2;}\n");
    RunGcache("publish_seeded", "", "-report -- g++ --coverage -frandom-seed=t -c y.cpp -o y.o", report);
    tempstr blob(report.cached_file);
    tempstr before = ReadTemp(blob);
    atf_comp::BackdateTemp(blob);
    RunGcache("pubsame", "", "-report -force -- g++ --coverage -frandom-seed=t -c y.cpp -o y.o", report);
    atf_comp::Check("pubsame_bytes", ReadTemp(blob) == before ? "same" : "changed");
    CheckFresh("pubsame_entry", blob);
}

// Combine independent failures in one gcache run, and check that the exit code sums
// them:
// 1. CLEAN: compile x.cpp with --coverage, and check that the run exits 0.
// 2. Hold the -install marker cache/.keep with a directory.
// 3. MARKER: run -install with the command true, and check that the run exits 1.
// 4. MARKER_CMD: run -install with the command `false`, and check that the run
//    exits 2.
// 5. MARKER_RESTORE: hold x.o with a directory, compile with -install, and check
//    that the run exits 2.
// 6. CMD: free the marker, run -install with the command `false`, and check that
//    the run exits 1.
// 7. HIT: compile again, and check that the run exits 0.
void atf_comp::comptest_gcache_ExitCodeCount() {
    InstallCache();
    WriteTemp("x.cpp", "int f(){return 1;}\n");
    report::gcache report;
    RunGcache("clean", "", "-- g++ --coverage -c x.cpp -o x.o", report);
    RemoveTemp("cache/.keep");
    MkdirTemp("cache/.keep");
    RunGcache("marker", "", "-install -dir:cache -- true", report, 1);
    RunGcache("marker_cmd", "", "-install -dir:cache -- false", report, 2);
    RemoveTemp("x.o");
    RemoveTemp("x.gcno");
    MkdirTemp("x.o");
    RunGcache("marker_restore", "", "-install -dir:cache -- g++ --coverage -c x.cpp -o x.o", report, 2);
    RemoveTemp("x.o");
    RemoveTemp("cache/.keep");
    RunGcache("cmd", "", "-install -dir:cache -- false", report, 1);
    RemoveTemp("x.o");
    RemoveTemp("x.gcno");
    RunGcache("hit", "", "-install -dir:cache -- g++ --coverage -c x.cpp -o x.o", report);
}

// Publish x.cpp under FLAGS as stage STAGE, with the object and notes removed first
// so the compile runs, and return the path of the entry it wrote.
static tempstr Publish(strptr stage, strptr flags) {
    report::gcache report;
    RemoveTemp("x.o");
    RemoveTemp("x.gcno");
    RunGcache(stage, "", CompileArgs("g++", flags, "x.cpp", "x.o"), report);
    return tempstr(report.cached_file);
}

// Rewrite the cache log under the tempdir so every line names PCH_FILE as the
// precompiled header the compile used.
static void ForgePchLog(strptr pch_file) {
    tempstr log = atf_comp::TempPath("cache/log.ssim");
    tempstr out;
    ind_beg(algo::FileLine_curs, line, log) {
        report::gcache report;
        if (report::gcache_ReadStrptrMaybe(report, line)) {
            report.pch_file = pch_file;
            out << report << eol;
        } else {
            out << line << eol;
        }
    }ind_end;
    StringToFile(out, log);
}

// Plant entries that no compile can use, an entry of no bytes or a directory at an
// entry's path, and check that gcache misses on them in both formats and that the
// cleanup plants none:
// 1. RECREATE: publish an entry, delete it and run -gc.  Check that the cleanup
//    leaves the path absent.
// 2. REFRESH: publish an entry, backdate it past the retention window and run -gc.
//    Check that the cleanup moves the entry's time up.
// 3. PCHREFRESH: plant a file where a precompiled header would sit, rewrite the log
//    so its lines name it, backdate it past the retention window and run -gc.
//    Check that the cleanup keeps it.
// 4. EMPTYHIT: publish an entry, truncate it and compile.  Check that the compile
//    misses, compiles, and republishes an entry with bytes.
// 5. EMPTYCOV: do the same in the coverage format, and check that the compile misses.
// 6. DIRBARE: put a directory at a bare entry's path and compile.  Check that the
//    compile misses and the publish takes the path back, and that the next build
//    with the same key hits.
// 7. DIRCOV: do the same in the coverage format.
// 8. NOPUBLISH: compile to e.o, a symlink to /dev/null, and check that gcache
//    publishes no entry for it.
// 9. CONTROL: hit an ordinary entry that has bytes.
void atf_comp::comptest_gcache_EmptyEntry() {
    InstallCache();
    WriteTemp("x.cpp", "int f(){return 1;}\n");
    report::gcache report;
    tempstr entry = Publish("recreate_publish", "");
    RemoveTemp(entry);
    RunGcache("recreate_gc", "", "-gc", report);
    atf_comp::CheckFile("recreate", entry);
    entry = Publish("refresh_publish", "");
    atf_comp::BackdateTemp(entry);
    RunGcache("refresh_gc", "", "-gc", report);
    CheckFresh("refresh", entry);
    strptr pch = "cache/ab/cd/abcd.gch";
    MkdirTemp("cache/ab/cd");
    WriteTemp(pch, "header\n");
    ForgePchLog(pch);
    atf_comp::BackdateTemp(pch);
    RunGcache("pchrefresh_gc", "", "-gc", report);
    CheckFresh("pchrefresh", pch);
    entry = Publish("emptyhit_publish", "");
    WriteTemp(entry, "");
    RemoveTemp("x.o");
    RunGcache("emptyhit", "", "-report -- g++ -c x.cpp -o x.o", report);
    atf_comp::CheckFile("emptyhit_o", "x.o");
    atf_comp::CheckFile("emptyhit_entry", entry);
    entry = Publish("emptycov_publish", "--coverage");
    WriteTemp(entry, "");
    RemoveTemp("x.o");
    RemoveTemp("x.gcno");
    RunGcache("emptycov", "", "-report -- g++ --coverage -c x.cpp -o x.o", report);
    atf_comp::CheckFile("emptycov_o", "x.o");
    atf_comp::CheckFile("emptycov_gcno", "x.gcno");
    entry = Publish("dirbare_publish", "");
    RemoveTemp(entry);
    MkdirTemp(entry);
    RemoveTemp("x.o");
    RunGcache("dirbare", "", "-report -- g++ -c x.cpp -o x.o", report);
    atf_comp::CheckFile("dirbare_o", "x.o");
    atf_comp::CheckFile("dirbare_entry", entry);
    RemoveTemp("x.o");
    RunGcache("dirbare_again", "", "-report -- g++ -c x.cpp -o x.o", report);
    entry = Publish("dircov_publish", "--coverage");
    RemoveTemp(entry);
    MkdirTemp(entry);
    RemoveTemp("x.o");
    RemoveTemp("x.gcno");
    RunGcache("dircov", "", "-report -- g++ --coverage -c x.cpp -o x.o", report);
    atf_comp::CheckFile("dircov_gcno", "x.gcno");
    atf_comp::CheckFile("dircov_entry", entry);
    RemoveTemp("e.o");
    errno_vrfy_(symlink("/dev/null", Zeroterm(atf_comp::TempPath("e.o"))) == 0);
    RunGcache("nopublish", "", "-report -- g++ -c x.cpp -o e.o", report);
    atf_comp::CheckFile("nopublish_entry", report.cached_file);
    entry = Publish("control_publish", "");
    RemoveTemp("x.o");
    RunGcache("control", "", "-report -- g++ -c x.cpp -o x.o", report);
    atf_comp::CheckFile("control_o", "x.o");
}

// Run the cleanup on a cache with an entry and an empty hash directory, and check that
// it deletes entries and keeps every directory, the one a compile in flight made included:
// 1. Publish x.cpp, and make the empty hash directory cache/ef/01, as CachedFile does
//    before a compile.
// 2. CLEAN: run -clean, and check that the entry is gone and both directories stay.
// 3. GC: run -gc, and check that the empty directories stay.
// 4. REPUBLISH: compile x.cpp again, and check that the entry is back.
void atf_comp::comptest_gcache_CleanKeepsDirs() {
    InstallCache();
    WriteTemp("x.cpp", "int f(){return 1;}\n");
    report::gcache report;
    tempstr entry = Publish("publish", "");
    tempstr entry_dir(GetDirName(entry));
    MkdirTemp("cache/ef/01");
    RunGcache("clean", "", "-clean", report);
    atf_comp::CheckFile("clean_entry", entry);
    atf_comp::CheckFile("clean_entry_dir", entry_dir);
    atf_comp::CheckFile("clean_empty_dir", "cache/ef/01");
    RunGcache("gc", "", "-gc", report);
    atf_comp::CheckFile("gc_entry_dir", entry_dir);
    atf_comp::CheckFile("gc_empty_dir", "cache/ef/01");
    entry = Publish("republish", "");
    atf_comp::CheckFile("republish_entry", entry);
}

// Compile through test/gcache/cc under every spelling of the coverage flags that
// gcache recognizes, and check which spellings select the coverage cache format:
// 1. Compile each spelling twice, with the object and notes removed in between.
// 2. Check that the first run misses and the second hits.
// 3. Check that the notes are present after the hit for the four spellings that
//    write notes, and absent for the two -fprofile-arcs spellings and the plain
//    compile.
void atf_comp::comptest_gcache_CoverageSpelling() {
    InstallCache();
    WriteTemp("x.cpp", "int f(){return 1;}\n");
    strptr cc = "$topdir/test/gcache/cc";
    TryCompile("both", cc, "--coverage", "x.cpp", "x.o", "x.gcno");
    TryCompile("dashboth", cc, "-coverage", "x.cpp", "x.o", "x.gcno");
    TryCompile("notesonly", cc, "-ftest-coverage", "x.cpp", "x.o", "x.gcno");
    TryCompile("dashnotesonly", cc, "--test-coverage", "x.cpp", "x.o", "x.gcno");
    TryCompile("arcsonly", cc, "-fprofile-arcs", "x.cpp", "x.o", "x.gcno");
    TryCompile("dasharcsonly", cc, "--profile-arcs", "x.cpp", "x.o", "x.gcno");
    TryCompile("plain", cc, "", "x.cpp", "x.o", "x.gcno");
}

// One stage of gcache.CoverageCwd, named STAGE: compile x.cpp under FLAGS in
// directory DIR, with its object and notes removed first.
static void TryCwd(strptr stage, strptr dir, strptr flags) {
    report::gcache report;
    RemoveTemp(tempstr() << dir << "/x.o");
    RemoveTemp(tempstr() << dir << "/x.gcno");
    RunGcache(stage, dir, CompileArgs("g++", flags, "x.cpp", "x.o"), report);
}

// Compile one source in directory a, then in b, sharing one cache, and check that a
// coverage entry serves the directory that wrote it while a bare entry serves every
// directory:
// 1. Install the cache from a and from b.
// 2. Compile x.cpp without a coverage flag in a and then in b, and check that b
//    hits off a's entry.
// 3. Compile x.cpp with --coverage in a and then in b, and check that b misses.
// 4. Check that b's object names b's own directory in its profile name (cov_b_name).
// 5. Compile with --coverage in a again, and check that it hits.
void atf_comp::comptest_gcache_CoverageCwd() {
    report::gcache report;
    MkdirTemp("a");
    MkdirTemp("b");
    WriteTemp("a/x.cpp", "int f(){return 1;}\n");
    WriteTemp("b/x.cpp", "int f(){return 1;}\n");
    LinkData("a/data");
    LinkData("b/data");
    RunGcache("install_a", "a", "-install -dir:../cache", report);
    RunGcache("install_b", "b", "-install -dir:../cache", report);
    TryCwd("bare_a", "a", "");
    TryCwd("bare_b", "b", "");
    TryCwd("cov_a", "a", "--coverage");
    TryCwd("cov_b", "b", "--coverage");
    bool own = ContainsBytesQ(ReadTemp("b/x.o"), "b/x.gcda");
    atf_comp::Check("cov_b_name", own ? "own" : "foreign");
    TryCwd("cov_a2", "a", "--coverage");
}

// Record whether the .gcache link under the tempdir is there, as `# check NAME:present|absent`.
static void CheckLink(strptr name) {
    tempstr path = atf_comp::TempPath(".gcache");
    bool present = ch_N(ReadLink(path)) > 0 || DirectoryQ(path) || FileQ(path);
    atf_comp::Check(name, present ? "present" : "absent");
}

// Fail each setup step of -install, -enable and -disable, and check that gcache
// reads each step's status, prints `done` only after all of them, and leaves the
// link as it was when it refuses a request:
// 1. NODIR: run -install with a cache directory under nofile, a regular file.
//    Check that the marker write reports the failure once and the run exits 1.
// 2. LINKDIR: put a directory where the .gcache link goes, and run -install.  Check
//    that gcache reports the link failure with its errno and exits 1.
// 3. DISABLEDIR: run -disable on that directory.  Check that gcache reports one
//    gcache.error and exits 1.
// 4. CONTROL: clear the way and run -install.  Check that it says `done`, exits 0
//    and leaves the link.
// 5. BADDIR: run -enable on a directory that does not exist.  Check that the run
//    exits 1 and the working link is still there.
// 6. DISABLE: run -disable, and check that it removes the link and exits 0.
// 7. REDISABLE: run -disable again, and check that it exits 0.
void atf_comp::comptest_gcache_InstallFail() {
    LinkData("data");
    report::gcache report;
    WriteTemp("nofile", "");
    RunGcache("nodir", "", "-install -dir:nofile/cache", report, 1);
    MkdirTemp(".gcache");
    RunGcache("linkdir", "", "-install -dir:cache", report, 1);
    RunGcache("disabledir", "", "-disable", report, 1);
    RemoveTemp(".gcache");
    RunGcache("control", "", "-install -dir:cache", report);
    CheckLink("control_link");
    // a name in the cache that is gone by the time chmod reaches it
    vrfy_(symlink("missing", Zeroterm(atf_comp::TempPath("cache/gone"))) == 0);
    RunGcache("gone", "", "-install -dir:cache", report);
    RemoveTemp("cache/gone");
    RunGcache("baddir", "", "-enable -dir:missing", report, 1);
    CheckLink("baddir_link");
    RunGcache("disable", "", "-disable", report);
    CheckLink("disable_link");
    RunGcache("redisable", "", "-disable", report);
}

// Return the permission bits of FILE under the tempdir as four octal digits, read
// without following a link.
static tempstr GetTempMode(strptr file) {
    StatStruct st;
    algo::ZeroBytes(st);
    (void)lstat(Zeroterm(atf_comp::TempPath(file)), &st);
    tempstr out;
    for (int shift = 9; shift >= 0; shift -= 3) {
        out << char('0' + ((st.st_mode >> shift) & 7));
    }
    return out;
}

// Run gcache -install over a cache whose names hold the wrong modes, and check
// that it gives each the mode gcache writes:
// 1. Make a cache with a digest directory at 0700, entries at 0600, 0775 and 0200
//    (no read bit), a link that names nothing, and a link to directory outside (0700) that
//    holds a file at 0600.
// 2. Run -install.  Check that it exits 0, that every directory is 2775 and every
//    entry 0664, that the links are still there, and that outside and its file
//    keep their modes.
// 3. Plant -dir linked as a link to outside and run -install -dir:linked.  Check that it
//    exits 1, that outside keeps its mode and gets no .keep, and that .gcache still
//    names cache.
void atf_comp::comptest_gcache_InstallMode() {
    LinkData("data");
    report::gcache report;
    MkdirTemp("cache/ab/cd");
    WriteTemp("cache/ab/cd/private", "x");
    WriteTemp("cache/ab/cd/exec", "x");
    WriteTemp("cache/ab/cd/wonly", "x");
    vrfy_(chmod(Zeroterm(atf_comp::TempPath("cache/ab/cd/wonly")), 0200) == 0);
    vrfy_(chmod(Zeroterm(atf_comp::TempPath("cache/ab/cd/private")), 0600) == 0);
    vrfy_(chmod(Zeroterm(atf_comp::TempPath("cache/ab/cd/exec")), 0775) == 0);
    vrfy_(chmod(Zeroterm(atf_comp::TempPath("cache/ab")), 0700) == 0);
    vrfy_(symlink("missing", Zeroterm(atf_comp::TempPath("cache/ab/cd/gone"))) == 0);
    MkdirTemp("outside");
    WriteTemp("outside/key", "x");
    vrfy_(chmod(Zeroterm(atf_comp::TempPath("outside/key")), 0600) == 0);
    vrfy_(chmod(Zeroterm(atf_comp::TempPath("outside")), 0700) == 0);
    vrfy_(symlink("../../outside", Zeroterm(atf_comp::TempPath("cache/ab/out"))) == 0);
    RunGcache("install", "", "-install -dir:cache", report);
    atf_comp::Check("cache", GetTempMode("cache"));
    atf_comp::Check("ab", GetTempMode("cache/ab"));
    atf_comp::Check("cd", GetTempMode("cache/ab/cd"));
    atf_comp::Check("private", GetTempMode("cache/ab/cd/private"));
    atf_comp::Check("exec", GetTempMode("cache/ab/cd/exec"));
    atf_comp::Check("wonly", GetTempMode("cache/ab/cd/wonly"));
    atf_comp::Check("gone", ch_N(ReadLink(atf_comp::TempPath("cache/ab/cd/gone"))) > 0 ? "link" : "absent");
    atf_comp::Check("outside", GetTempMode("outside"));
    atf_comp::Check("outside_key", GetTempMode("outside/key"));
    vrfy_(symlink("outside", Zeroterm(atf_comp::TempPath("linked"))) == 0);
    RunGcache("linkdir", "", "-install -dir:linked", report, 1);
    atf_comp::Check("linked_outside", GetTempMode("outside"));
    atf_comp::Check("linked_keep", algo::FileQ(atf_comp::TempPath("outside/.keep")) ? "written" : "absent");
    atf_comp::Check("kept_link", algo::StripDirName(ReadLink(atf_comp::TempPath(".gcache"))));
}

// One stage of gcache.Pch, named STAGE: compile UNIT.cpp through the driver that
// runs no compiler, with EXTRA gcache options ahead of the report, and record the
// precompiled header and the object.  Return the header's path, blank when none.
static tempstr TryPch(strptr stage, strptr unit, strptr extra) {
    report::gcache report;
    tempstr object;
    object << unit << ".o";
    RemoveTemp(object);
    RemoveTemp(tempstr() << unit << ".gcno");
    tempstr args;
    if (ch_N(extra)) {
        args << extra << " ";
    }
    args << CompileArgs("$topdir/test/gcache/cc", "", tempstr() << unit << ".cpp", object);
    RunGcache(stage, "", args, report);
    if (ch_N(report.pch_file)) {
        atf_comp::CheckFile(tempstr() << stage << "_gch", report.pch_file);
    } else {
        atf_comp::Check(tempstr() << stage << "_gch", "none");
    }
    atf_comp::CheckFile(tempstr() << stage << "_o", object);
    return tempstr(report.pch_file);
}

// Start gcache on compiling UNIT.cpp to UNIT.o through the driver that runs no
// compiler, and return the process.
static atf_comp::FProc &StartPch(strptr unit) {
    tempstr cmd;
    cmd << "cd $tempdir && $topdir/$bindir/gcache "
        << CompileArgs("$topdir/test/gcache/cc", "", tempstr() << unit << ".cpp", tempstr() << unit << ".o");
    return atf_comp::ProcStart(cmd);
}

// True when a process waits for a flock on FILE: /proc/locks lists a blocked
// request as a "-> FLOCK" line whose device field ends in the file's inode.  The
// inode, and not a pid, names the waiter, since memcheck runs gcache under valgrind.
// A platform with no /proc/locks (Darwin) shows no waiter, so there it is true
// while another process holds FILE and the waiting compile has not written OUT.
static bool FlockWaitQ(strptr file, strptr out) {
    bool ret = false;
    struct stat st;
    if (algo::FileQ("/proc/locks") && stat(Zeroterm(tempstr(file)), &st) == 0) {
        tempstr locks(algo::FileToString("/proc/locks"));
        tempstr inode;
        inode << ":" << u64(st.st_ino) << " ";
        ind_beg(algo::Line_curs, line, locks) {
            ret = ret || (ContainsBytesQ(line, "-> FLOCK") && ContainsBytesQ(line, inode));
        }ind_end;
    } else if (!algo::FileQ("/proc/locks")) {
        algo::Fildes fd(open(Zeroterm(tempstr(file)), O_RDONLY | O_CLOEXEC));
        bool held = ValidQ(fd) && flock(fd.value, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK;
        if (ValidQ(fd)) {
            (void)close(fd.value);
        }
        ret = held && !algo::FileQ(out);
    }
    return ret;
}

// The WAIT stage of gcache.Pch: one compile builds a new header, which the driver
// holds while gch.hold exists, and a second compile of the same header starts
// meanwhile.  Check that the second compile waits on the header's lock
// (wait_blocked), and, once the hold ends, uses the header the first one built.
static void TryPchWait() {
    atf_comp::Stage("wait");
    WriteTemp("w.h", "void __gcache_pragma_pch_preprocess();\ninline int w(){return 4;}\n");
    WriteTemp("r.cpp", "#include <w.h>\nint r(){return 5;}\n");
    WriteTemp("s.cpp", "#include <w.h>\nint s(){return 6;}\n");
    WriteTemp("gch.hold", "");
    atf_comp::FProc &builder = StartPch("r");
    for (int i = 0; i < 200 && !algo::FileQ(atf_comp::TempPath("gch.building")); i++) {
        algo::SleepMsec(100);
    }
    // the driver names the header it builds, <sha1>.tmp.gch, beside the lock <sha1>.lock
    tempstr lock;
    lock << Pathcomp(Trimmed(ReadTemp("gch.building")), ".RL.RL") << ".lock";
    atf_comp::FProc &waiter = StartPch("s");
    bool blocked = false;
    for (int i = 0; i < 200 && !blocked; i++) {
        blocked = FlockWaitQ(lock, atf_comp::TempPath("s.o"));
        if (!blocked) {
            algo::SleepMsec(100);
        }
    }
    atf_comp::Check("wait_blocked", blocked ? "Y" : "N");
    RemoveTemp("gch.hold");
    report::gcache built;
    FinishGcache(builder, 0, built);
    report::gcache used;
    FinishGcache(waiter, 0, used);
    atf_comp::Check("wait_gch", used.pch_file == built.pch_file ? "same" : "other");
    atf_comp::CheckFile("wait_o", "s.o");
}

// -----------------------------------------------------------------------------

// Compile two units that include a header marked with __gcache_pragma_pch_preprocess
// first, and check that gcache precompiles the header once and every such unit
// reuses it:
// 1. BUILD: compile p.cpp on an empty cache.  Check that the object misses, that
//    gcache builds the header (pch_hit:N), pch_source names it, and the .gch is
//    present.
// 2. REUSE: compile q.cpp, a different unit with the same header first.  Check that
//    the object misses and the header hits.
// 3. HIT: compile p.cpp again, and check that gcache serves the object and consults
//    no header.
// 4. FORCE: compile p.cpp under -force.  Check that gcache rebuilds the header into
//    the same entry that BUILD wrote (force_entry).
// 5. WAIT: compile r.cpp, whose new header the driver holds, and s.cpp, which
//    includes the same header, meanwhile.  Check that s.cpp's compile waits on the
//    header's lock and then uses the header r.cpp's compile built (pch_hit:Y).
void atf_comp::comptest_gcache_Pch() {
    InstallCache();
    WriteTemp("h.h", "void __gcache_pragma_pch_preprocess();\ninline int g(){return 2;}\n");
    WriteTemp("p.cpp", "#include <h.h>\nint f(){return 1;}\n");
    WriteTemp("q.cpp", "#include <h.h>\nint k(){return 3;}\n");
    tempstr built = TryPch("build", "p", "");
    TryPch("reuse", "q", "");
    TryPch("hit", "p", "");
    tempstr forced = TryPch("force", "p", "-force");
    atf_comp::Check("force_entry", forced == built ? "same" : "other");
    TryPchWait();
}

// -----------------------------------------------------------------------------

// Run gcache under clang, through test/gcache/cc linked as clang++, and check that
// it files no object for a source that changed while it compiled:
// 1. Compile x.cpp twice, and check that the object names x.cpp and the second
//    compile hits.
// 2. Compile edit.cpp, which the driver edits during the compile, twice, and check
//    that both compiles miss.
void atf_comp::comptest_gcache_ClangSource() {
    InstallCache();
    vrfy_(symlink(Zeroterm(algo::DirFileJoin(algo::GetCurDir(), "test/gcache/cc")), Zeroterm(atf_comp::TempPath("clang++"))) == 0);
    WriteTemp("x.cpp", "int f(){return 1;}\n");
    report::gcache report;
    RunGcache("miss", "", CompileArgs("./clang++", "", "x.cpp", "x.o"), report);
    atf_comp::Check("object", Trimmed(ReadTemp("x.o")));
    RemoveTemp("x.o");
    RunGcache("hit", "", CompileArgs("./clang++", "", "x.cpp", "x.o"), report);
    atf_comp::Check("hit", report.hit ? "Y" : "N");
    WriteTemp("edit.cpp", "int g(){return 2;}\n");
    RunGcache("edited", "", CompileArgs("./clang++", "", "edit.cpp", "edit.o"), report);
    WriteTemp("edit.cpp", "int g(){return 2;}\n");
    RemoveTemp("edit.o");
    RunGcache("edited_again", "", CompileArgs("./clang++", "", "edit.cpp", "edit.o"), report);
    atf_comp::Check("edited_hit", report.hit ? "Y" : "N");
}
