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
// Source: cpp/atf_comp/atf_comp.cpp
//
// The tests of the runner itself each start an atf_comp from their tempdir, where the
// nested run has temp/ and test/ of its own, and run atf_comp.Subject in it.
//
// A run empties temp/atf_comp/<test> before the test starts, so the next run of a test
// that failed once erases what it left.  A failed run therefore copies its evidence to
// temp/atf_comp.fail/<time>.<run>, which no run empties, and the end of the run deletes
// the oldest directories beyond -keepfail, never one the run wrote.  Every file there
// ends in .log, and the CI jobs that run comptests upload the directory with their
// artifact.
//

#include "include/algo.h"
#include "include/atf_comp.h"
#include "include/lib_impl.h"

// True when A sorts before B.  Any total order will do, since its only job is to
// bring two permutations of the same run to the same sequence.
static bool LineLtQ(strptr a, strptr b) {
    int n = i32_Min(a.n_elems, b.n_elems);
    int cmp = n > 0 ? memcmp(a.elems, b.elems, size_t(n)) : 0;
    return cmp < 0 || (cmp == 0 && a.n_elems < b.n_elems);
}

// Return the part of LINE, a line a process printed, that holds its tuple.  A line
// of a named logcat carries the logcat ahead of the tuple, as "warn: ", and a line
// printed with amscat carries the process id ahead of that, as "<proc>: ".  Skip
// up to two such prefixes, each a word of identifier characters, '-' and '.'
// followed by ": ", so a filter keyed on a tuple head finds the head whichever
// logcat and process printed the line.  A tuple's own head is followed by two spaces
// or ends the line, so a prefix is never mistaken for one.
strptr atf_comp::LinePrefixSkip(strptr line) {
    strptr rest = line;
    for (int i = 0; i < 2; i++) {
        int n = 0;
        while (n < rest.n_elems && (algo_lib::IdentCharQ(rest.elems[n]) || rest.elems[n] == '-' || rest.elems[n] == '.')) {
            n++;
        }
        if (n > 0 && algo::StartsWithQ(ch_RestFrom(rest, n), ": ")) {
            rest = ch_RestFrom(rest, n + 2);
        }
    }
    return rest;
}

// Return the part of LINE, a captured line, that holds its tuple.  A captured line
// names the process that emitted it ahead of the tuple, as "acr -> "; skip that, then
// the prefixes LinePrefixSkip skips.
strptr atf_comp::LineTuple(strptr line) {
    strptr rest = line;
    int arrow = algo::FindStr(rest, " -> ");
    if (arrow >= 0) {
        rest = ch_RestFrom(rest, arrow + 4);
    }
    return LinePrefixSkip(rest);
}

// Return the tuple head LINE carries (LineTuple), or empty when it carries none.
static strptr LineHead(strptr line) {
    strptr rest = atf_comp::LineTuple(line);
    int n = 0;
    while (n < rest.n_elems && rest.elems[n] != ' ') {
        n++;
    }
    return strptr(rest.elems, n);
}

// Append the lines of RUN to OUT in sorted order, and empty RUN.  A run is a
// handful of lines, such as the exits of one node's modules or the words of a
// model's answer, so the selection sort, quadratic in the run, stays cheap.
void atf_comp::FlushSorted(tempstr &run, algo::cstring &out) {
    int nleft = 0;
    ind_beg(algo::Line_curs, line, run) {
        (void)line;
        nleft++;
    }ind_end;
    tempstr prev;
    bool have_prev = false;
    while (nleft > 0) {
        tempstr best;
        bool found = false;
        ind_beg(algo::Line_curs, line, run) {
            bool eligible = !have_prev || LineLtQ(prev, line);
            if (eligible && (!found || LineLtQ(line, best))) {
                best = line;
                found = true;
            }
        }ind_end;
        if (found) {
            ind_beg(algo::Line_curs, line, run) {
                if (algo::StrEqual(line, best, true)) {
                    out << line << "\n";
                    nleft--;
                }
            }ind_end;
            prev = best;
            have_prev = true;
        } else {
            nleft = 0;
        }
    }
    ch_RemoveAll(run);
}

// Return TEXT with each run of adjacent lines sorted whose head atfdb.sortline
// names, and every other line left where it is.
// Some lines report events in an order nothing promises, such as the drain, whose
// members die together and are reaped in any order.  A golden would encode one
// permutation and fail a later correct run.
// The sort applies to the reference as well as the capture, so the file on disk
// keeps its captured order.  Only adjacent lines form a run, so a line of another
// kind between two of them ends the run and keeps its position.
// The sort sits at the comparison rather than beside atfdb.unstableattr and
// atfdb.unstableline, which normalize at logging, because normalizing at capture
// would sort both sides by construction and rewrite a hundred and thirty-nine
// goldens.
// The order inside a run is given up.  An order that a program promises needs a
// test that asserts the property itself.
static tempstr SortUnorderedRun(strptr text) {
    tempstr ret;
    tempstr run;
    tempstr runhead;
    ind_beg(algo::Line_curs, line, text) {
        strptr head = LineHead(line);
        bool sorted = ch_N(head) > 0 && atf_comp::ind_sortline_Find(head);
        if (!sorted || !algo::StrEqual(head, runhead, true)) {
            atf_comp::FlushSorted(run, ret);
            ch_RemoveAll(runhead);
            if (sorted) {
                runhead << head;
            }
        }
        if (sorted) {
            run << line << "\n";
        } else {
            ret << line << "\n";
        }
    }ind_end;
    atf_comp::FlushSorted(run, ret);
    return ret;
}

// Diff FILTERED, the output of comptest COMPTEST_NAME, against the reference file
// REFPATH, print the diff, and return true when the two differ.  DIFF receives the
// complete diff, so the caller can repeat it under the test's fail line.  This is
// the only `diff` that atf_comp runs.
static bool ShowRefDiff(strptr refpath, strptr filtered, strptr comptest_name, algo::cstring &diff) {
    tempstr tmppath;
    tmppath << "temp/atf_comp." << comptest_name << ".diff";
    algo::StringToFile(SortUnorderedRun(filtered), tmppath);
    tempstr refsorted;
    refsorted << "temp/atf_comp." << comptest_name << ".ref";
    algo::StringToFile(SortUnorderedRun(algo::FileToString(refpath, algo::FileFlags())), refsorted);
    tempstr diffcmd;
    diffcmd << "diff " << strptr_ToBash(refsorted) << " " << strptr_ToBash(tmppath);
    int status = 0;
    tempstr out = atf_comp::SysEval(diffcmd, FailokQ(true), 1024*1024, false, &status);
    bool changed = ch_N(out) > 0;
    bool complete = (status == 0) || (changed && WIFEXITED(status) && WEXITSTATUS(status) == 1);
    if (!complete) {
        prlog("atf_comp.diff_error"
              <<Keyval("comptest", comptest_name)
              <<Keyval("cmd", diffcmd)
              <<Keyval("status", algo::DescribeWaitStatus(status)));
        changed = true;
    } else {
        DeleteFile(tmppath);
        DeleteFile(refsorted);
        if (changed) {
            prlog(Trimmed(out));
            diff = out;
        }
    }
    return changed;
}

// Repeat the first lines of DIFF, the mismatch diff of COMPTEST_NAME, in the fail
// summary under the test's fail line.  A reader who opens only the tail of a CI log,
// as `gli -job -log -limit` shows it, sees the fail line and no diff, so the summary
// carries up to forty diff lines.  The last line of the entry names PATH, the file in
// the run's evidence directory that holds the whole diff.
static void AddMismatchDiff(strptr comptest_name, strptr diff, strptr path) {
    int nline = 0;
    ind_beg(algo::Line_curs, line, diff) {
        nline++;
        if (nline <= 40) {
            atf_comp::_db.fail_summary << line << "\n";
        }
    }ind_end;
    atf_comp::_db.fail_summary << "atf_comp.mismatch"
                               << Keyval("comptest", comptest_name)
                               << Keyval("nline", nline)
                               << Keyval("nshown", i32_Min(nline, 40))
                               << Keyval("file", path) << "\n";
}

// -----------------------------------------------------------------------------

// Return true when FILENAME, a file of a run's tempdir, is a log the evidence keeps: a
// file ending in .log, which holds a process's own log, or a valgrind report, which
// ProcStart names <proc>.memcheck.<pid>.log.
static bool EvidenceFileQ(strptr filename) {
    return algo::EndsWithQ(filename, ".log");
}

// Write TEXT to the evidence file TO, creating its directory, or copy the file FROM
// there when FROM is not empty.  Return true when the file landed; a failure prints
// atf_comp.evidence_error naming the file, since the run goes on to its next test.
static bool WriteEvidenceFile(strptr text, strptr from, strptr to) {
    bool ok = true;
    try {
        algo::CreateDirRecurse(algo::GetDirName(to));
        if (ch_N(from) > 0) {
            algo::CopyFileX(from, to, 0644);
        } else {
            algo::StringToFile(text, to, algo_FileFlags__throw, false);
        }
    } catch (algo_lib::ErrorX &x) {
        prlog("atf_comp.evidence_error"
              <<Keyval("file", to)
              <<Keyval("comment", x.str));
        ok = false;
    }
    return ok;
}

// Copy each log file under TEMPDIR (EvidenceFileQ) to the same relative path under DEST,
// and return how many it failed to copy.  The walk keeps the directories it has yet to
// read on a stack, and it skips a symlink, which may lead out of the tempdir.
static int CopyRunLogs(strptr tempdir, strptr dest) {
    int nfail = 0;
    algo::StringAry todo;
    ary_Alloc(todo) = tempdir;
    while (ary_N(todo) > 0) {
        tempstr dir(ary_qLast(todo));
        ary_RemoveLast(todo);
        ind_beg(algo::Dir_curs, entry, algo::DirFileJoin(dir, "*")) {
            if (entry.is_dir) {
                ary_Alloc(todo) = entry.pathname;
            } else if (S_ISREG(entry.mode) && EvidenceFileQ(entry.filename)) {
                tempstr to = algo::DirFileJoin(dest, ch_RestFrom(entry.pathname, ch_N(tempdir) + 1));
                nfail += !WriteEvidenceFile("", entry.pathname, to);
            }
        }ind_end;
    }
    return nfail;
}

// Delete the oldest evidence directories until KEEP remain.  A directory counts only
// when it holds out.log, which KeepEvidence writes first and removes the directory
// without, so the pass deletes only what a run wrote; it reads the whole listing
// before it deletes.  The names begin with the UTC time, so their order is the order
// the runs failed in.
static void PruneEvidence(int keep) {
    algo::StringAry own;
    ind_beg(algo::Dir_curs, entry, "temp/atf_comp.fail/*") {
        if (entry.is_dir && algo::FileQ(algo::DirFileJoin(entry.pathname, "out.log"))) {
            atf_comp::InsertSorted(own, entry.pathname);
        }
    }ind_end;
    i64 ndel = ary_N(own) - keep;
    for (i64 i = 0; i < ndel; i++) {
        algo::RemDirRecurse(ary_qFind(own, i), true);
    }
}

// Keep the evidence of the failed run RUNNAME where the next run leaves it, and return
// its directory, temp/atf_comp.fail/<time>.<run>: out.log holds the log the run compared
// with the golden (each command, what the test wrote and the lines its processes printed
// on stdout and stderr, after the filters that keep it stable), diff.log the whole
// mismatch DIFF when there is one, and run/ each log file of TEMPDIR.  A file that fails
// to land prints atf_comp.evidence_error; without out.log the directory goes, and the
// return is empty.
static tempstr KeepEvidence(strptr runname, strptr tempdir, strptr diff) {
    tempstr dir("temp/atf_comp.fail/");
    algo::TimeStruct_Print(algo::GetGMTimeStruct(algo::CurrUnTime()), dir, "%Y%m%d-%H%M%S.%.6X");
    dir << "." << runname;
    if (WriteEvidenceFile(atf_comp::_db.log, "", algo::DirFileJoin(dir, "out.log"))) {
        if (ch_N(diff) > 0) {
            (void)WriteEvidenceFile(diff, "", algo::DirFileJoin(dir, "diff.log"));
        }
        (void)CopyRunLogs(tempdir, algo::DirFileJoin(dir, "run"));
    } else {
        algo::RemDirRecurse(dir, true);
        ch_RemoveAll(dir);
    }
    return dir;
}

// -----------------------------------------------------------------------------

// Plan one run of COMPTEST with the programs of IMPL.
static void AddRun(atf_comp::FComptest &comptest, lib_impl::FImpl *impl) {
    atf_comp::FRun &run = atf_comp::run_Alloc();
    run.p_comptest = &comptest;
    run.p_impl = impl;
}

// Plan the runs of the selected comptests, in order, and return how many selected
// runs were left out because their impl's check failed.  A comptest runs with the
// C++ programs (impl cpp), whose run the golden holds, and once more with each impl
// that atfdb.implcomptest says passes it, against the same golden.  -impl:cpp, the
// default, runs the C++ programs alone and -impl:% adds every impl.  CAPTURE plans
// the C++ runs alone, since they are what it writes.
static int PlanRuns(bool capture) {
    int ret = 0;
    lib_impl::FImpl &cpp = lib_impl::ind_impl_FindX(lib_impl::atfdb_impl_cpp);
    bool cppsel = capture || algo_lib::Regx_Match(atf_comp::_db.cmdline.impl, lib_impl::atfdb_impl_cpp);
    if (!capture) {
        lib_impl::CheckImpl(atf_comp::_db.cmdline.impl, "atf_comp");
    }
    ind_beg(atf_comp::_db_zd_select_curs, comptest, atf_comp::_db) {
        if (cppsel) {
            AddRun(comptest, &cpp);
        }
        ind_beg(atf_comp::comptest_c_implcomptest_curs, implcomptest, comptest) {
            bool selected = !capture && algo_lib::Regx_Match(atf_comp::_db.cmdline.impl, implcomptest.p_impl->impl);
            if (selected && implcomptest.p_impl->skip) {
                ret++;
            } else if (selected) {
                AddRun(comptest, implcomptest.p_impl);
            }
        }ind_end;
    }ind_end;
    return ret;
}

// Return the name of RUN for its fail line and its mismatch file: the comptest's
// name, and the impl's after a dot unless the run is the C++ run.
static tempstr GetRunName(atf_comp::FRun &run) {
    tempstr ret;
    ret << run.p_comptest->comptest;
    if (run.p_impl->impl != lib_impl::atfdb_impl_cpp) {
        ret << "." << run.p_impl->impl;
    }
    return ret;
}

// Print the runs that a -maxerr stop left out, every planned run after the first NRUN,
// one atf_comp.unrun line each, and return how many there are.  A partial run names
// what it did not check, so its report never reads as a verdict on every selected test.
static int ReportUnrun(int nrun) {
    int idx = 0;
    int nunrun = 0;
    ind_beg(atf_comp::_db_run_curs, run, atf_comp::_db) {
        if (idx >= nrun) {
            prlog("atf_comp.unrun"<<Keyval("comptest", GetRunName(run)));
            nunrun++;
        }
        idx++;
    }ind_end;
    return nunrun;
}

// Give the commands of RUN a variable for each target that an impl stands in for,
// named after the target, which runs the target's program in RUN
// (lib_impl::GetTargetCommand): $bindir/<target> in the C++ run, and the impl's
// program under an impl.  A target that the run's impl lacks stays unbound, so a
// command that names it fails.  $impl names RUN's impl, for a program that picks an
// impl's programs itself.
static void SetImplVar(atf_comp::FRun &run) {
    atf_comp::SetVar("impl", run.p_impl->impl);
    ind_beg(lib_impl::_db_impltarget_curs, impltarget, lib_impl::_db) {
        tempstr cmd = lib_impl::GetTargetCommand(*run.p_impl, target_Get(impltarget), "$bindir");
        if (ch_N(cmd) > 0) {
            atf_comp::SetVar(target_Get(impltarget), cmd);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the first of the space-separated PATHS that exists on this host, or the
// first of them when none does, so a failing test names where it looked.
static tempstr FirstPath(strptr paths) {
    tempstr ret;
    ind_beg(algo::Word_curs, path, paths) {
        if (ret == "" && (algo::FileQ(path) || algo::DirectoryQ(path))) {
            ret = path;
        }
    }ind_end;
    if (ret == "") {
        ret = algo::Pathcomp(paths, " LL");
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Compare or capture the test log against the reference file, and return the reason
// the comparison failed; an empty reason is a pass.  Apply the tfilt filter once on
// the complete log if specified.  A mismatch leaves its diff in DIFF.
static tempstr CheckOutput(atf_comp::FComptest &comptest, algo::cstring &diff) {
    tempstr filtered;
    if (comptest.c_tfilt && ch_N(comptest.c_tfilt->filter) > 0) {
        tempstr tmpfile;
        tmpfile << "temp/atf_comp." << comptest.comptest << ".unfilt";
        algo::StringToFile(atf_comp::_db.log, tmpfile);
        tempstr cmd;
        cmd << "( " << comptest.c_tfilt->filter << " ) < " << strptr_ToBash(tmpfile);
        filtered = atf_comp::SysEval(cmd, FailokQ(true));
        algo::DeleteFile(tmpfile);
    } else {
        filtered = atf_comp::_db.log;
    }
    filtered = tempstr() << Trimmed(filtered) << "\n";
    // reference file path
    tempstr refpath;
    refpath << "test/atf_comp/" << comptest.comptest;
    tempstr fail_reason;
    u8 mode = atf_comp::_db.cmdline.mode;
    if (mode == command_atf_comp_mode_capture) {
        bool is_new = !FileQ(refpath);
        bool changed = false;
        if (!is_new) {
            // diff the existing reference against the new content before overwriting, so the
            // user sees what is captured
            changed = ShowRefDiff(refpath, filtered, comptest.comptest, diff);
        }
        algo::StringToFile(filtered, refpath);
        if (is_new) {
            atf_comp::SysCmd(tempstr() << "git add " << strptr_ToBash(refpath), FailokQ(true), DryrunQ(false));
            atf_comp::_db.n_capture++;
        }
        prlog("atf_comp.capture"
              <<Keyval("file", refpath)
              <<Keyval("status", is_new ? "new" : changed ? "changed" : "unchanged"));
    } else if (!FileQ(refpath)) {
        // A comptest whose reference file was never committed would pass, since `diff` names the
        // missing file on stderr and stdout stays empty.  Fail it as its own kind.
        prlog("atf_comp.noref"
              <<Keyval("comptest", comptest.comptest)
              <<Keyval("file", refpath)
              <<Keyval("comment", "capture the reference with -capture"));
        fail_reason << "reference file absent";
    } else if (ShowRefDiff(refpath, filtered, comptest.comptest, diff)) {
        fail_reason << "output mismatch";
    }
    return fail_reason;
}

// Add TARGET to the abt selection REGX, a list of patterns (algo_lib::RegxAltAppend),
// when it is a build target (dev.target), unless SEEN, the newline-separated list of
// the targets already added, holds it.  A comptest's namespace need not be a target,
// and abt answers a selection that matches no target with abt.nomatch.
static void AddTargetRegx(algo::StringAry &regx, algo::cstring &seen, strptr target) {
    tempstr key;
    key << target << "\n";
    if (atf_comp::ind_target_Find(target) && algo::FindStr(seen, tempstr() << "\n" << key) < 0) {
        seen << key;
        vrfy(algo_lib::RegxAltAppend(regx, target, algo_lib_RegxStyle_sql), algo_lib::_db.errtext);
    }
}

// True when COMPTEST runs TARGET: the target of its own namespace, or one that an
// atfdb.comptestdep row names for it.
static bool NeedTargetQ(atf_comp::FComptest &comptest, strptr target) {
    bool ret = target_Get(comptest) == target;
    ind_beg(atf_comp::comptest_c_comptestdep_curs, comptestdep, comptest) {
        ret = ret || target_Get(comptestdep) == target;
    }ind_end;
    return ret;
}

// Take every selected comptest that runs a target this platform cannot build off
// the selection, print an atf_comp.skip line for each, and return how many were
// taken.
// A target that needs a library the platform lacks is not built there, so its tests
// would fail for a reason unrelated to them.  abt holds the rule that drops such a
// target (dev.targsyslib, dev.syslibuname), so the run asks abt about the targets
// of the selected tests.  A test runs the target of its own namespace plus those
// that atfdb.comptestdep names, such as a Python module that its script imports.  A
// namespace that is not a build target is never asked about.
static int SkipUnavailable() {
    algo::StringAry regx;
    tempstr seen("\n");
    ind_beg(atf_comp::_db_zd_select_curs, comptest, atf_comp::_db) {
        AddTargetRegx(regx, seen, target_Get(comptest));
        ind_beg(atf_comp::comptest_c_comptestdep_curs, comptestdep, comptest) {
            AddTargetRegx(regx, seen, target_Get(comptestdep));
        }ind_end;
    }ind_end;
    tempstr out;
    ind_beg(algo::StringAry_ary_curs, pattern, regx) {
        out << atf_comp::SysEval(tempstr() << "abt " << algo::strptr_ToBash(pattern) << " -list -report:N", FailokQ(true), 1024*1024);
    }ind_end;
    int ret = 0;
    ind_beg(algo::Line_curs, line, out) {
        algo::Tuple tuple;
        if (StartsWithQ(line, "abt.unavailable") && algo::Tuple_ReadStrptrMaybe(tuple, line)) {
            strptr target = attr_GetString(tuple, "target");
            ind_beg(atf_comp::_db_comptest_curs, comptest, atf_comp::_db) {
                if (atf_comp::zd_select_InLlistQ(comptest) && NeedTargetQ(comptest, target)) {
                    atf_comp::zd_select_Remove(comptest);
                    prlog("atf_comp.skip"
                          <<Keyval("comptest", comptest.comptest)
                          <<Keyval("target", target)
                          <<Keyval("syslib", attr_GetString(tuple, "syslib"))
                          <<Keyval("comment", "abt does not build this target on this platform"));
                    ret++;
                }
            }ind_end;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Reclaim the segments an earlier cluster left in the segment directory, and say so
// only when there were any.
// A comptest that times out has its cluster killed, and a killed process unlinks
// nothing, so the next test that wants a large topology starts with less room and
// fails for the earlier test's reason.  The sweep unlinks only segments whose writer
// or creator is gone, so a cluster running elsewhere on the host keeps its own.
static void SweepShm() {
    tempstr out;
    out << Trimmed(atf_comp::SysEval("amsspy -clean", FailokQ(true)));
    if (ch_N(out) > 0 && !EndsWithQ(out, "removed:0")) {
        prlog(out);
    }
}

// Remove the links /tmp/atfpg.<uid>.<pid>.<name> that PgStart made for this run's
// PostgreSQL servers, whose tests have ended.  The uid and pid make them this run's.
static void UnlinkPg() {
    ind_beg(algo::Dir_curs, entry, tempstr() << "/tmp/atfpg." << getuid() << "." << getpid() << ".*") { // ignore:tmp_name removes this run's own links
        algo::DeleteFile(entry.pathname);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Print the log a failed comptest accumulated, under the name of that comptest.
static void ShowLog(atf_comp::FComptest &comptest) {
    prlog("atf_comp.log"<<Keyval("comptest", comptest.comptest));
    prlog(Trimmed(atf_comp::_db.log));
}

// Return C++ function name for comptest, e.g. "atf_comp::comptest_acr_BadInsert"
static tempstr ComptestFuncname(strptr comptest_name) {
    tempstr funcname;
    funcname << "atf_comp::comptest_" << comptest_name;
    Replace(funcname, ".", "_");
    Replace(funcname, "-", "_");
    return funcname;
}

// Return the alternation of the names of the selected comptests, which -e hands to
// acr, or of their function names (FUNCNAME), which -ee hands to src.  The
// selection reads the user's pattern in SQL style and applies -cijob, so the
// alternation, unlike the pattern, names exactly the tests the run chose.  An empty
// selection, or one whose alternation forms no valid pattern, is refused with the
// remedy.  The alternation of every comptest is about 22 KB, well within one argument
// of a child's command line (128 KB).
static tempstr SelectAlternation(bool funcname) {
    tempstr alt;
    ind_beg(atf_comp::_db_zd_select_curs, comptest, atf_comp::_db) {
        tempstr name(comptest.comptest);
        if (funcname) {
            Translate(name, ".-", "__");
        }
        alt << (ch_N(alt) ? "|" : "") << name;
    }ind_end;
    algo_lib::Regx regx;
    if (funcname) {
        algo_lib::Regx_ReadSql(regx, tempstr() << "atf_comp.comptest_(" << alt << ")", true);
    } else {
        algo_lib::Regx_ReadAcr(regx, tempstr() << "(" << alt << ")", true);
    }
    vrfy(atf_comp::zd_select_N() > 0 && algo_lib::valid_Get(regx.flags), tempstr() << "atf_comp.edit_select"
         << Keyval("comment", "-e and -ee open the selected comptests, and the selection names none or forms no valid pattern; change the pattern or -cijob"));
    return alt;
}

// Kill the process groups this run created, then exit, so an interrupted run leaves
// nothing behind.  A terminal signals its foreground group alone, and a tool the
// shell forked has no PR_SET_PDEATHSIG of its own.
static void ProcTeardownSignal(int sig) {
    atf_comp::ProcSignalAll(SIGKILL);
    _exit(128 + sig);
}

// Run every selected comptest and report how many passed.
void atf_comp::Main() {
    algo::SetupTeardownSignal(ProcTeardownSignal);
    algo::CreateDirRecurse("temp");
    // atfdb.testenv extends PATH through $hostpath, so it is read once, before any test changes it
    const char *path = getenv(algo_lib::dev_envvar_PATH);
    _db.hostpath = path ? path : "";
    // the clusters and segments a test makes are files in the segment directory
    vrfy(algo_lib::ShmDirMount(), tempstr() << "atf_comp.no_shmdir"
         << Keyval("dir", algo_lib::ShmDir())
         << Keyval("comment", "the segment directory is missing and could not be mounted"));
    if (_db.cmdline.capture) {
        _db.cmdline.mode = command_atf_comp_mode_capture;
    }
    if (_db.cmdline.ee) {
        _db.cmdline.mode = command_atf_comp_mode_editsource;
    }
    if (_db.cmdline.e) {
        _db.cmdline.mode = command_atf_comp_mode_edit;
    }
    u8 mode = _db.cmdline.mode;
    // -cfg:coverage (set by atf_ci's coverage citests) selects each test by the
    // coverage job comptest.coverage names; atf_ci owns the covdir and the gcov/merge.
    bool coverage = _db.cmdline.cfg == dev_Cfg_cfg_coverage;
    if (mode == command_atf_comp_mode_mdbg || mode == command_atf_comp_mode_mdbgall) {
        _db.cmdline.cfg = dev_Cfg_cfg_debug;
    }
    // Select matching comptests.  A name pattern that matches no comptest is refused; a shard
    // holding none of the named tests runs nothing.
    int nname = 0;
    ind_beg(_db_comptest_curs, comptest, _db) {
        bool match = Regx_Match(_db.cmdline.comptest, comptest.comptest);
        nname += match;
        // -cijob picks the tests one CI job runs: comptest.memcheck names the valgrind job,
        // comptest.coverage the coverage job, comptest.cijob every other (default % selects all).
        algo::strptr cijob = comptest.cijob;
        if (mode == command_atf_comp_mode_memcheck) {
            cijob = comptest.memcheck;
        } else if (coverage) {
            cijob = comptest.coverage;
        }
        // A test tagged none runs in no CI job and under no pattern; -cijob:none,
        // written out, runs it by hand.
        bool byhand = cijob == atfdb_cijob_none && algo::strptr(_db.cmdline.cijob.expr) == atfdb_cijob_none;
        match = match && (byhand || (cijob != atfdb_cijob_none && Regx_Match(_db.cmdline.cijob, cijob)));
        if (match) {
            zd_select_Insert(comptest);
        }
    }ind_end;
    vrfy(nname > 0, tempstr() << "atf_comp.nomatch"
         << Keyval("comptest", _db.cmdline.comptest)
         << Keyval("comment", "no matching comptests"));
    if (mode == command_atf_comp_mode_edit) {
        // open the records of the selected comptests in the dataset this run read
        command::acr_proc acr;
        acr.cmd.query = tempstr() << "comptest:(" << SelectAlternation(false) << ")";
        acr.cmd.in = _db.cmdline.in;
        acr.cmd.t = true;
        acr.cmd.e = true;
        acr_ExecX(acr);
    } else if (mode == command_atf_comp_mode_editsource) {
        // open the source functions of the selected comptests
        command::src_ed_proc src;
        command::where_Alloc(src.cmd) << "name:atf_comp.comptest_(" << SelectAlternation(true) << ")";
        src.cmd.e = true;
        src.proc.fstderr = ">&1";
        src_ed_ExecX(src);
    } else if (mode == command_atf_comp_mode_print || mode == command_atf_comp_mode_printinput) {
        ind_beg(_db_zd_select_curs, comptest, _db) {
            tempstr refpath;
            refpath << "test/atf_comp/" << comptest.comptest;
            tempstr content = algo::FileToString(refpath, algo::FileFlags());
            if (mode == command_atf_comp_mode_printinput) {
                ind_beg(algo::Line_curs, line, content) {
                    int pos = algo::FindStr(line, " <- ");
                    if (pos >= 0) {
                        prlog(algo::RestFrom(line, pos + 4));
                    }
                }ind_end;
            } else {
                prlog(Trimmed(content));
            }
        }ind_end;
    } else if (mode == command_atf_comp_mode_del) {
        command::acr_proc acr;
        acr.cmd.query = tempstr() << "comptest:" << _db.cmdline.comptest;
        acr.cmd.del = true;
        acr.cmd.write = true;
        acr.cmd.x = true;
        acr.cmd.g = true;
        acr_ExecX(acr);
    } else if (mode == command_atf_comp_mode_mdbg || mode == command_atf_comp_mode_mdbgall) {
        vrfy(zd_select_N() == 1, tempstr() << "expected exactly one comptest, got " << zd_select_N());
        atf_comp::FComptest &comptest = *zd_select_First();
        command::mdbg_proc mdbg;
        mdbg.cmd.target = "atf_comp";
        mdbg.cmd.cfg = _db.cmdline.cfg;
        mdbg.cmd.nonstop = mode == command_atf_comp_mode_mdbgall;
        b_Alloc(mdbg.cmd) = ComptestFuncname(comptest.comptest);
        args_Alloc(mdbg.cmd) = comptest.comptest;
        args_Alloc(mdbg.cmd) << "-cfg:"<<_db.cmdline.cfg;// ask debug atf_comp to spawn debugg child
        args_Alloc(mdbg.cmd) = "-v";// run child atf_comp in verbose mode
        prlog("atf_comp.mdbg"<<Keyval("cmd", mdbg_ToCmdline(mdbg)));
        mdbg_Exec(mdbg);
    } else {
        int nrun = 0;
        int npass = 0;
        int nerr = 0;
        int nskip = SkipUnavailable();
        // A checkout's programs are under build/<cfg>; a tree unpacked from an SDK tarball has the
        // server's programs in bin/ alone, so its image names that directory with -bindir.
        tempstr bindir;
        if (ch_N(_db.cmdline.bindir)) {
            bindir << _db.cmdline.bindir;
        } else {
            bindir << "build/" << _db.cmdline.cfg;
        }
        // Say so when a memcheck run lacks pool annotations, which live in the memcheck cfg alone:
        // another cfg reports no leak in an amc pool.  The memcheck cijob passes -cfg:memcheck.
        if (mode == command_atf_comp_mode_memcheck && _db.cmdline.cfg != dev_Cfg_cfg_memcheck) {
            prlog("atf_comp.memcheck_cfg"
                  <<Keyval("cfg",_db.cmdline.cfg)
                  <<Keyval("comment","pool annotations live in cfg:memcheck; pass -cfg:memcheck to see leaks inside a pool"));
        }
        // scale timeouts for slow modes
        double timeout_scale = 1;
        if (mode == command_atf_comp_mode_memcheck) {
            timeout_scale = 30;
        } else if (mode == command_atf_comp_mode_valgrind) {
            timeout_scale = 50;
        } else if (_db.cmdline.cfg == dev_Cfg_cfg_debug || _db.cmdline.cfg == dev_Cfg_cfg_coverage) {
            timeout_scale = 4;
        }
        // a comptest that runs once per impl scales its budget once
        ind_beg(_db_zd_select_curs, comptest, _db) {
            comptest.timeout = comptest.timeout * timeout_scale;
        }ind_end;
        nskip += PlanRuns(mode == command_atf_comp_mode_capture);
        algo::UnTime start = algo::CurrUnTime();
        ind_beg(_db_run_curs, run, _db) {
            atf_comp::FComptest &comptest = *run.p_comptest;
            tempstr runname = GetRunName(run);
            nrun++;
            algo::PrlogTestProgress(nrun, run_N(), start);
            _db.c_run = &run;
            proc_RemoveAll();
            _db.part_nproc = -1;
            algo::Refurbish(_db.R);
            // a key that is a prefix of another ($c of $comptest) would substitute the longer one
            // short, so a test that defines one fails (algo_lib::Replscope, strict 2)
            _db.R.strict = 2;
            ch_RemoveAll(_db.log);
            ch_RemoveAll(_db.skip_reason);
            SweepShm();
            UnlinkPg();
            tempstr tempdir;
            tempdir << "temp/atf_comp/" << comptest.comptest;
            algo::RemDirRecurse(tempdir, true);
            algo::CreateDirRecurse(tempdir);
            SetVar("tempdir", tempdir);
            SetVar("hostpath", _db.hostpath);
            SetTestenv(timeout_scale > 1);
            SetVar("bindir", bindir);
            // A command that changes into $tempdir reaches the checkout through $topdir, its
            // absolute path, because macOS's /bin/bash 3.2 ignores the inherited OLDPWD.
            SetVar("topdir", algo::GetCurDir());
            // ainst installs nginx under its prefix, which is /usr on Linux and /usr/local on
            // macOS, where /usr is read-only
            SetVar("kafkabin", "/opt/kafka/current/bin");
            SetVar("nginx", FirstPath("/usr/sbin/nginx /usr/local/sbin/nginx"));
            SetVar("gtimeout", algo::GnuTimeoutPath());
            SetVar("comptest", comptest.comptest);
            SetVar("timeout", tempstr() << comptest.timeout);
            SetImplVar(run);
            // A test that runs llt or lltui would otherwise reach the user's credd, and through it
            // the paid model API, by the user's HOME; a test that needs another HOME switches from this one.
            if (NeedTargetQ(comptest, "llt") || NeedTargetQ(comptest, "lltui")) {
                algo::CreateDirRecurse(tempstr() << tempdir << "/home");
                SetEnv(algo_lib::dev_envvar_HOME, "$topdir/$tempdir/home");
            }
            Set(_db.R, "$$", "$", false);
            // The test's budget (atf_comp::GetTimeLeft) holds from here through StopInstance;
            // the harness's own commands before and after run outside it.
            _db.c_cur_comptest = &comptest;
            _db.t0 = algo::CurrSchedTime();
            algo::SchedTime t0 = _db.t0;
            prlog("atf_comp.begin"<<Keyval("comptest", runname));
            tempstr fail_reason = lib_impl::BuildImpl(*run.p_impl);
            bool ok = ch_N(fail_reason) == 0;
            algo::cstring diff;
            try {
                if (ok) {
                    comptest.step();
                }
            } catch (algo_lib::ErrorX &x) {
                prlog("atf_comp.error"
                      <<Keyval("comptest", runname)
                      <<Keyval("comment", x.str));
                fail_reason = x.str;
                ok = false;
            }
            // The harness's own work from here on (the wait, the comparison, the capture and
            // update-gitfile) runs in the harness's environment, whatever the test set.
            ClearEnv();
            ProcWaitAll();
            StopInstance(tempdir);
            _db.c_cur_comptest = NULL;
            // a test that skipped itself has no log to compare
            bool skip = ok && ch_N(_db.skip_reason) > 0;
            if (skip) {
                prlog("atf_comp.skip"
                      <<Keyval("comptest", runname)
                      <<Keyval("comment", _db.skip_reason));
                nskip++;
            } else if (ok) {
                fail_reason = CheckOutput(comptest, diff);
                ok = ch_N(fail_reason) == 0;
            } else {
                ShowLog(comptest);
            }
            double dur = algo::ElapsedSecs(t0, algo::CurrSchedTime());
            int nlines = 0;
            ind_beg(algo::Line_curs, line, _db.log) {
                nlines++;
                (void)line;
            }ind_end;
            // A passing run's tempdir goes, since a sweep leaves gigabytes; a failed run's
            // stays until the test runs again, and its evidence outlives that run.
            if (ok && !_db.cmdline.keeptemp) {
                algo::RemDirRecurse(tempdir, true);
            }
            if (ok) {
                npass += !skip;
            } else {
                nerr++;
                tempstr evidence = KeepEvidence(runname, tempdir, diff);
                _db.fail_summary << "atf_comp.fail"
                                 << Keyval("comptest", runname)
                                 << Keyval("reason", fail_reason)
                                 << Keyval("evidence", evidence) << "\n";
                if (ch_N(diff) > 0) {
                    AddMismatchDiff(runname, diff, ch_N(evidence) > 0 ? tempstr(algo::DirFileJoin(evidence, "diff.log")) : tempstr());
                }
            }
            prlog("atf_comp.end"
                  <<Keyval("comptest", runname)
                  <<Keyval("success", Bool(ok))
                  <<Keyval("nlines", nlines)
                  <<Keyval("duration", dur));
            algo::PrlogTestSeparator();
            if (nerr >= _db.cmdline.maxerr) {
                break;
            }
        }ind_end;
        UnlinkPg();
        // every failure of this run wrote one directory, and the newest ones are its own
        PruneEvidence(i32_Max(_db.cmdline.keepfail, nerr));
        int nunrun = ReportUnrun(nrun);
        if (nunrun > 0) {
            prlog("atf_comp.maxerr"
                  <<Keyval("nerr", nerr)
                  <<Keyval("maxerr", _db.cmdline.maxerr)
                  <<Keyval("nunrun", nunrun)
                  <<Keyval("comment", "the run stopped early and checked none of the atf_comp.unrun tests; raise -maxerr to run them"));
        }
        if (ch_N(_db.fail_summary) > 0) {
            prlog(Trimmed(_db.fail_summary));
        }
        prlog("report.atf_comp"
              <<Keyval("nrun", nrun)
              <<Keyval("npass", npass)
              <<Keyval("nerr", nerr)
              <<Keyval("nskip", nskip)
              <<Keyval("nunrun", nunrun));
        algo_lib::_db.exit_code = nerr > 0 || nunrun > 0;
        if (_db.n_capture > 0) {
            atf_comp::SysCmd("update-gitfile", FailokQ(true), DryrunQ(false));
        }
    }
}

// Open comptests in the editor by a SQL-style pattern and by -cijob, and check that -e
// opens exactly the selected tests.  Each run works in a copy of the dataset under the
// test's directory, with its own acr temp file, and the editor is a script that
// prints the comptest records it was given, or, for the whole selection, whether the
// names it was given are the names of the comptests of the dataset that a cijob runs.
// 1. Run atf_comp amc_BadCascdelXref -e; check that the editor gets
//    amc.BadCascdelXref, which the pattern selects with `_` matching the dot.
// 2. Run atf_comp acr.EditFile% -cijob:none -e; check that atf_comp refuses the
//    empty selection and the editor never runs.
// 3. Run atf_comp % -e; check that the editor gets exactly the comptests that a cijob
//    runs, all named in one pattern.
void atf_comp::comptest_atf_comp_EditSelect() {
    atf_comp::CopyDir("data", "$tempdir/data");
    algo::StringToFile("grep -o 'atfdb.comptest  comptest:[a-z][^ ]*' \"$1\"\n", atf_comp::TempPath("ed"));
    algo::StringToFile("grep -o 'atfdb.comptest  comptest:[a-z][^ ]*' \"$1\" | sort > opened\n"
                       "bin/acr atfdb.comptest -in:data -report:N | grep -v '  cijob:none  ' | grep -o 'atfdb.comptest  comptest:[a-z][^ ]*' | sort > cijob\n"
                       "if cmp -s opened cijob; then echo 'opened every comptest a cijob runs'; else echo 'opened another set:'; diff opened cijob | head -5; fi\n", atf_comp::TempPath("edall"));
    algo::strptr cases("ed amc_BadCascdelXref\ned acr.EditFile% -cijob:none\nedall %");
    int idx = 0;
    ind_beg(algo::Line_curs, line, cases) {
        atf_comp::ProcWait(atf_comp::ProcStart(tempstr() << "bash -c 'set -o pipefail; cd $tempdir && mkdir -p temp && ln -sfn $topdir/bin bin"
                                               << " && EDITOR=\"sh " << algo::Pathcomp(line, " LL") << "\" $topdir/$bindir/atf_comp " << algo::Pathcomp(line, " LR") << " -e 2>&1 | grep -v ^report.'"), idx == 1 ? 1 : 0);
        idx++;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Write a log under the tempdir, sub/proc.log, and a data file beside it, data.bin, and
// record one check.  The atf_comp tests run this test in a nested atf_comp, and its
// cijob none keeps it out of every other run.
void atf_comp::comptest_atf_comp_Subject() {
    algo::CreateDirRecurse(atf_comp::TempPath("sub"));
    algo::StringToFile("subject log line\n", atf_comp::TempPath("sub/proc.log"));
    algo::StringToFile("subject data\n", atf_comp::TempPath("data.bin"));
    atf_comp::Check("subject", "ran");
}

// Record one check.  It is the run after atf_comp.Subject in the atf_comp tests, a
// test that a -maxerr stop leaves out.
void atf_comp::comptest_atf_comp_SubjectNext() {
    atf_comp::Check("subject", "next");
}

// Link NAME under the tempdir to NAME in the checkout, so the nested atf_comp reaches
// the checkout's programs, builds and data.
static void LinkTop(strptr name) {
    tempstr from = algo::DirFileJoin(algo::GetCurDir(), name);
    tempstr to = atf_comp::TempPath(name);
    vrfy(symlink(Zeroterm(from), Zeroterm(to)) == 0, tempstr() << "atf_comp.symlink"
         << Keyval("from", from)
         << Keyval("to", to)
         << Keyval("comment", strerror(errno)));
}

// Prepare the tempdir for a nested atf_comp: link bin, build and data, and give the two
// subjects their goldens, the checkout's own, or GOLDEN for atf_comp.Subject when it
// is not empty, which makes that test fail with an output mismatch.
static void SetupNestedRun(strptr golden) {
    LinkTop("bin");
    LinkTop("build");
    LinkTop("data");
    algo::CreateDirRecurse(atf_comp::TempPath("test/atf_comp"));
    tempstr subject(golden);
    if (ch_N(subject) == 0) {
        subject = atf_comp::ReadFiles("test/atf_comp/atf_comp.Subject");
    }
    algo::StringToFile(subject, atf_comp::TempPath("test/atf_comp/atf_comp.Subject"));
    algo::StringToFile(atf_comp::ReadFiles("test/atf_comp/atf_comp.SubjectNext"), atf_comp::TempPath("test/atf_comp/atf_comp.SubjectNext"));
}

// Run the nested atf_comp with ARGS, check that it exits with EXPECTED_EXIT, and
// record its fail, mismatch, maxerr, unrun and report lines under NAME, with the
// evidence path, which holds the time, masked.  Return what it printed.
// atf_comp.onecmd: the nested run needs the tempdir as its cwd, and a leading cd is the
// one prefix ProcStart takes (CdPrefix), as ScriptStart does.
static tempstr RunNested(strptr name, strptr args, int expected_exit) {
    tempstr out = atf_comp::ProcEval(tempstr() << "cd $tempdir && $topdir/$bindir/atf_comp " << args, expected_exit);
    tempstr masked = atf_comp::MaskAttr(atf_comp::MaskAttr(out, "evidence", "***"), "file", "***");
    (void)atf_comp::CheckLines(name, masked, "(atf_comp.fail|atf_comp.mismatch|atf_comp.maxerr|atf_comp.unrun|report.atf_comp)%");
    return out;
}

// Fill DIRS with the evidence directories of the nested atf_comp, as its fail line
// names them (temp/atf_comp.fail/<time>.<run>), oldest first.
static void GetEvidenceDirs(algo::StringAry &dirs) {
    ary_RemoveAll(dirs);
    ind_beg(algo::Dir_curs, entry, atf_comp::TempPath("temp/atf_comp.fail/*")) {
        if (entry.is_dir) {
            atf_comp::InsertSorted(dirs, tempstr() << "temp/atf_comp.fail/" << entry.filename);
        }
    }ind_end;
}

// Return the evidence attribute of the atf_comp.fail line in OUT, or "" without one.
static tempstr GetFailEvidence(strptr out) {
    tempstr ret;
    ind_beg(algo::Line_curs, line, out) {
        algo::Tuple tuple;
        if (algo::StartsWithQ(line, "atf_comp.fail") && algo::Tuple_ReadStrptrMaybe(tuple, line)) {
            ret = attr_GetString(tuple, "evidence");
        }
    }ind_end;
    return ret;
}

// Fail a run of atf_comp.Subject in a nested atf_comp, and check that its evidence
// outlives the next run and that -keepfail bounds it.
// 1. Run atf_comp.Subject against a wrong golden; check that the fail line names an
//    evidence directory and the mismatch line its diff.log.
// 2. Check that the evidence directory holds out.log with the subject's check, diff.log
//    and run/sub/proc.log, the tempdir's log, and leaves out data.bin.
// 3. Run it again; check that the first directory still holds its out.log beside the
//    second.
// 4. Run it with -keepfail:1; check that one directory stays, the newest.
// 5. Fail both subjects in one run with -keepfail:1; check that both directories stay,
//    since a run never deletes the evidence its own fail lines name.
void atf_comp::comptest_atf_comp_FailEvidence() {
    SetupNestedRun("wrong golden\n");
    tempstr out = RunNested("run1", "atf_comp.Subject -cijob:none", 1);
    algo::StringAry dirs;
    GetEvidenceDirs(dirs);
    atf_comp::Check("ndir", tempstr() << ary_N(dirs));
    tempstr first;
    if (ary_N(dirs) > 0) {
        first = ary_qLast(dirs);
    }
    atf_comp::Check("fail_names_dir", tempstr() << Bool(ch_N(first) > 0 && GetFailEvidence(out) == first));
    atf_comp::CheckFile("out", tempstr() << first << "/out.log");
    (void)atf_comp::CheckMatch("out_log", atf_comp::ReadFiles(atf_comp::TempPath(tempstr() << first << "/out.log")), "# check subject%");
    atf_comp::CheckFile("diff", tempstr() << first << "/diff.log");
    atf_comp::CheckFile("run_log", tempstr() << first << "/run/sub/proc.log");
    atf_comp::CheckFile("run_data", tempstr() << first << "/run/data.bin");
    (void)RunNested("run2", "atf_comp.Subject -cijob:none", 1);
    GetEvidenceDirs(dirs);
    atf_comp::Check("ndir", tempstr() << ary_N(dirs));
    atf_comp::CheckFile("first_out", tempstr() << first << "/out.log");
    tempstr second;
    if (ary_N(dirs) > 0) {
        second = ary_qLast(dirs);
    }
    out = RunNested("run3", "atf_comp.Subject -cijob:none -keepfail:1", 1);
    GetEvidenceDirs(dirs);
    atf_comp::Check("ndir", tempstr() << ary_N(dirs));
    atf_comp::Check("kept_newest", tempstr() << Bool(ary_N(dirs) == 1 && GetFailEvidence(out) == ary_qFind(dirs, 0) && algo::strptr_Lt(second, ary_qFind(dirs, 0))));
    algo::StringToFile("wrong golden\n", atf_comp::TempPath("test/atf_comp/atf_comp.SubjectNext"));
    (void)RunNested("run4", "atf_comp.Subject% -cijob:none -keepfail:1", 1);
    GetEvidenceDirs(dirs);
    atf_comp::Check("ndir", tempstr() << ary_N(dirs));
}

// Start a shell that forks a sleep into its own process group, write the sleep's pid
// to sleep.pid, and wait on it; the subject of atf_comp.KillReap, which kills the
// atf_comp running it.
void atf_comp::comptest_atf_comp_HangOrphan() {
    atf_comp::FProc &script = atf_comp::ScriptStart("hang", "sleep 1000 &\necho $$! >sleep.pid\nwait\n");
    atf_comp::ProcWait(script);
}

// Kill a nested atf_comp with SIGKILL in the middle of a test, and check that the
// processes the test started end with it, though no harness is left to stop them.
// 1. Run atf_comp.HangOrphan in a nested atf_comp; wait for its sleep.pid.
// 2. Check that the sleep runs.
// 3. Kill the nested atf_comp with SIGKILL.
// 4. Check that the sleep ends within 10 seconds, long before the test's 30-second
//    budget, so atf_comp's death, not the deadline, ended it.
void atf_comp::comptest_atf_comp_KillReap() {
    SetupNestedRun("");
    atf_comp::FProc &nested = atf_comp::ProcStart("cd $tempdir && $topdir/$bindir/atf_comp atf_comp.HangOrphan -cijob:none");
    atf_comp::ProcQuiet(nested, true);
    tempstr pidfile = atf_comp::TempPath("temp/atf_comp/atf_comp.HangOrphan/sleep.pid");
    i32 pid = 0;
    ind_beg(algo::retry_curs, retry, atf_comp::GetTimeLeft(), true) {
        retry.accept = i32_ReadStrptrMaybe(pid, algo::Trimmed(algo::FileToString(pidfile))) && pid > 0;
        retry.comment << "the nested test has written sleep.pid";
    }ind_end;
    atf_comp::Check("sleep_runs", tempstr() << Bool(pid > 0 && !atf_comp::PidGoneQ(pid)));
    atf_comp::ProcKill(nested, SIGKILL);
    atf_comp::ProcWait(nested, -1);
    bool gone = false;
    ind_beg(algo::retry_curs, retry, 10.0, true) {
        gone = atf_comp::PidGoneQ(pid);
        retry.accept = gone;
        retry.comment << "the sleep of the killed run has ended";
    }ind_end;
    atf_comp::Check("sleep_gone", tempstr() << Bool(gone));
}

// Leave a sleep in a session of its own holding the output of a shell that outlives
// the test's budget, and write the sleep's pid to hold.pid; the subject of
// atf_comp.EndAtBudget.
void atf_comp::comptest_atf_comp_HoldPipe() {
    atf_comp::FProc &script = atf_comp::ScriptStart("hold", "setsid sleep 40 &\necho $$! >hold.pid\nsleep 40\n");
    atf_comp::ProcWait(script);
}

// Run atf_comp.HoldPipe, whose output a sleep in its own session holds for 40 seconds,
// and check that the run ends at the subject's 2-second budget.
// 1. Run atf_comp.HoldPipe in a nested atf_comp; check that it fails.
// 2. Check that the run took under 25 seconds, so the holder did not keep it open.
// 3. Kill the holder.
void atf_comp::comptest_atf_comp_EndAtBudget() {
    SetupNestedRun("");
    algo::SchedTime start = algo::CurrSchedTime();
    (void)RunNested("run", "atf_comp.HoldPipe -cijob:none", 1);
    atf_comp::Check("ended_at_budget", tempstr() << Bool(algo::ElapsedSecs(start, algo::CurrSchedTime()) < 25));
    i32 pid = 0;
    if (i32_ReadStrptrMaybe(pid, algo::Trimmed(algo::FileToString(atf_comp::TempPath("temp/atf_comp/atf_comp.HoldPipe/hold.pid")))) && pid > 0) {
        (void)kill(pid, SIGKILL);
    }
}

// Pass atf_comp.Subject in a nested atf_comp with and without -keeptemp, and check what
// stays of its tempdir.
// 1. Run atf_comp.Subject; check that it passes and its tempdir is gone.
// 2. Run it with -keeptemp; check that the tempdir stays with sub/proc.log.
// 3. Check that neither run made an evidence directory.
void atf_comp::comptest_atf_comp_PassDelete() {
    SetupNestedRun("");
    (void)RunNested("run1", "atf_comp.Subject -cijob:none", 0);
    atf_comp::CheckFile("tempdir", "temp/atf_comp/atf_comp.Subject");
    (void)RunNested("run2", "atf_comp.Subject -cijob:none -keeptemp", 0);
    atf_comp::CheckFile("tempdir", "temp/atf_comp/atf_comp.Subject");
    atf_comp::CheckFile("proc_log", "temp/atf_comp/atf_comp.Subject/sub/proc.log");
    atf_comp::CheckFile("evidence", "temp/atf_comp.fail");
}

// Stop a nested atf_comp at -maxerr, and check that it names the runs it left out and
// fails.
// 1. Run atf_comp.Subject%, both subjects, with atf_comp.Subject failing and -maxerr:1;
//    check that atf_comp.SubjectNext is reported unrun and counted in the report.
// 2. Run both, passing, with -maxerr:0, which stops after the first run; check that the
//    run exits 1 and reports atf_comp.SubjectNext unrun.
// 3. Run both, passing, with the default -maxerr; check that nothing is unrun and the
//    run exits 0.
void atf_comp::comptest_atf_comp_MaxerrUnrun() {
    SetupNestedRun("wrong golden\n");
    (void)RunNested("fail", "atf_comp.Subject% -cijob:none -maxerr:1", 1);
    algo::StringToFile(atf_comp::ReadFiles("test/atf_comp/atf_comp.Subject"), atf_comp::TempPath("test/atf_comp/atf_comp.Subject"));
    (void)RunNested("maxerr0", "atf_comp.Subject% -cijob:none -maxerr:0", 1);
    (void)RunNested("all", "atf_comp.Subject% -cijob:none", 0);
}

// Read a long line through ProcEval, and check the bound on the line length.
// 1. Print a line of 100000 zeros; check that ProcEval returns it whole.
// 2. Print a line of 5000000 zeros, over the 4 MiB bound; check that ProcEval fails
//    with atf_comp.line_too_long.
void atf_comp::comptest_atf_comp_LineLimit() {
    tempstr out = atf_comp::ProcEval("printf '%0100000d\\n' 0");
    atf_comp::Check("line_100k", tempstr() << ch_N(out));
    tempstr err;
    try {
        (void)atf_comp::ProcEval("printf '%05000000d\\n' 0");
    } catch (algo_lib::ErrorX &x) {
        err = x.str;
    }
    atf_comp::Check("line_5m", err);
}
