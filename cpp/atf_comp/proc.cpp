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
// Source: cpp/atf_comp/proc.cpp
//

#include "include/algo.h"
#include "include/atf_comp.h"
#include <sys/wait.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

// Set test variable and add to Replscope
void atf_comp::SetVar(strptr name, strptr value) {
    Set(_db.R, tempstr() << "$" << name, value);
}

// Return S with every $-variable of the running test replaced by its value:
// $tempdir is the test's directory, $bindir the build under test, and `$$`
// stands for one dollar sign.  The result carries no trailing newline, because a
// substituted value is a command, a message or an environment variable, and a
// newline breaks every path a test builds under such a directory.
tempstr atf_comp::Subst(strptr s) {
    tempstr out;
    Ins(&atf_comp::_db.R, out, s, false);
    return out;
}

// Return S quoted for bash, with each dollar sign doubled, so a command that goes
// through Subst passes S to the shell as it is.  strptr_ToBash writes S bare when
// every character is quote-safe, '...' when only spaces are not, and $'...' otherwise;
// doubling turns the $ of $'...' into $$, which Subst passes on as $.
tempstr atf_comp::ShQuote(strptr s) {
    return Literal(algo::strptr_ToBash(s));
}

// Return S quoted for bash with its $-variables left for Subst to fill in: the
// dollar sign that opens strptr_ToBash's $'...' quoting is doubled, so it reaches
// bash, and every other dollar sign stays as written.  Write a shell dollar sign
// inside S as $$.  A bare or '...' quoted S comes back as strptr_ToBash writes it.
tempstr atf_comp::ShQuoteVar(strptr s) {
    tempstr quoted(algo::strptr_ToBash(s));
    tempstr ret;
    if (algo::StartsWithQ(quoted, "$'")) {
        ret << "$";
    }
    ret << quoted;
    return ret;
}

// Return S with each dollar sign doubled, so that Subst passes it on as written: a NATS
// subject such as `$JS.API...`, or a value already quoted for the shell.
tempstr atf_comp::Literal(strptr s) {
    tempstr ret(s);
    algo::Replace(ret, "$", "$$");
    return ret;
}

// Return the path of FILE inside the running test's tempdir; an absolute FILE
// is returned as it is.
tempstr atf_comp::TempPath(strptr file) {
    return StartsWithQ(file, "/") ? tempstr(file) : Subst(tempstr() << "$tempdir/" << file);
}

// Export the environment every test of this tree is run under, as the
// atfdb.testenv table states it.  Each row names a variable and a value, which
// goes through $-substitution, so a comptest that starts a cluster points it at the
// test's own directory.  SLOW says the run is instrumented, which is when a row
// marked slowonly applies, so startup graces stay out of the goldens.
void atf_comp::SetTestenv(bool slow) {
    ind_beg(atf_comp::_db_testenv_curs,testenv,atf_comp::_db) {
        if (slow || !testenv.slowonly) {
            setenv(Zeroterm(tempstr()<<testenv.testenv), Zeroterm(Subst(testenv.value)), 1);
        }
    }ind_end;
}

// Append LINE to the test log, which the run compares with the comptest's golden
// file.  With -v, also print it.  A test logs a verdict it computed, such as a
// count or a Y/N, this way, because a process's raw output carries values that
// differ from run to run.
void atf_comp::Log(strptr line) {
    atf_comp::_db.log << line << "\n";
    verblog(line);
}

// The FEnv row for NAME, allocated on first use with the harness's own value
// of the variable recorded, so ClearEnv can put it back; CREATED says whether
// this call allocated it.
static atf_comp::FEnv &FindOrAllocEnv(strptr name, bool &created) {
    atf_comp::FEnv *env = atf_comp::ind_env_Find(name);
    created = !env;
    if (!env) {
        env = &atf_comp::env_Alloc();
        env->env = name;
        const char *orig = getenv(Zeroterm(tempstr(name)));
        env->had_orig = orig != NULL;
        env->orig = env->had_orig ? strptr(orig) : strptr();
        vrfy(atf_comp::env_XrefMaybe(*env), algo_lib::DetachBadTags());
    }
    return *env;
}

// Set the environment variable NAME to VALUE for every process the test starts
// from here on, and log it as `# setenv NAME:VALUE`.  VALUE is logged as the
// test wrote it, so the golden shows `$HOMEDIR` and the process sees the
// $-substituted path.  The first SetEnv of a name always logs, and a repeat with
// the same value logs nothing while the environment holds its substitution.  A
// SetVar that moves the substitution makes the repeat log again.  ClearEnv
// restores the harness's own value.
void atf_comp::SetEnv(strptr name, strptr value) {
    bool created = false;
    atf_comp::FEnv &env = FindOrAllocEnv(name, created);
    tempstr subst = Subst(value);
    const char *cur = getenv(Zeroterm(tempstr(name)));
    bool same = env.set && env.value == value && cur && strptr(cur) == strptr(subst);
    if (!same) {
        env.value = value;
        env.set = true;
        setenv(Zeroterm(tempstr(name)), Zeroterm(subst), 1);
        atf_comp::Log(tempstr() << "# setenv " << name << ":" << strptr_ToSsim(value));
    }
}

// Remove the environment variable NAME from the environment of every process
// the test starts from here on, and log it as `# unsetenv NAME`.  ClearEnv
// restores the harness's own value.
void atf_comp::UnsetEnv(strptr name) {
    bool created = false;
    atf_comp::FEnv &env = FindOrAllocEnv(name, created);
    // a row the test already unset is left alone; a fresh row or a set one is unset
    if (created || env.set) {
        env.value = "";
        env.set = false;
        unsetenv(Zeroterm(tempstr(name)));
        atf_comp::Log(tempstr() << "# unsetenv " << name);
    }
}

// Forget every SetEnv and UnsetEnv of the test and put the harness's own
// environment back, logging `# clearenv` when there was anything to forget.
// The harness calls it after every test's step, whether the step returned or
// threw, so the wait, the comparison and the capture run in its own environment.
void atf_comp::ClearEnv() {
    if (env_N() > 0) {
        ind_beg(atf_comp::_db_env_curs, env, atf_comp::_db) {
            if (env.had_orig) {
                setenv(Zeroterm(tempstr(env.env)), Zeroterm(tempstr(env.orig)), 1);
            } else {
                unsetenv(Zeroterm(tempstr(env.env)));
            }
        }ind_end;
        env_RemoveAll();
        atf_comp::Log("# clearenv");
    }
}

// Record the start of the test stage NAME in the log, as `# stage NAME`, so a
// reader of the golden can tell one run of the tool from the next.
void atf_comp::Stage(strptr name) {
    atf_comp::Log(tempstr() << "# stage " << name);
}

// Record a fact the test established in C++ in the log, as `# check NAME:VALUE`,
// beside the lines the processes printed, so the golden pins it.
void atf_comp::Check(strptr name, strptr value) {
    atf_comp::Log(tempstr() << "# check " << name << ":" << value);
}

// Return how many lines of TEXT, each trimmed, the SQL regex REGX matches whole,
// which is the count `grep -c` prints.  REGX takes the form CheckMatch reads, so
// `%pat%` counts the lines that hold PAT and `pat%` the lines that start with it.
// `\%` in REGX matches a percent sign.
int atf_comp::CountMatch(strptr text, strptr regx) {
    algo_lib::Regx re;
    algo_lib::Regx_ReadSql(re, regx, true);
    int ret = 0;
    ind_beg(algo::Line_curs, line, text) {
        ret += algo_lib::Regx_Match(re, algo::Trimmed(line));
    }ind_end;
    return ret;
}

// Return the position of the first element of ARY, which holds strings in ascending
// byte order, that is not less than VALUE: where VALUE goes to keep the order, and
// where an equal element already sits.  A test sorts what it records, so the golden
// holds one order on every host.
i64 atf_comp::SortedPos(algo::StringAry &ary, strptr value) {
    i64 at = 0;
    while (at < ary_N(ary) && algo::strptr_Lt(ary_qFind(ary, at), value)) {
        at++;
    }
    return at;
}

// Insert VALUE into ARY, which holds strings in ascending byte order, where SortedPos
// puts it, after any equal elements' first.  The order stays ascending.
void atf_comp::InsertSorted(algo::StringAry &ary, strptr value) {
    i64 at = atf_comp::SortedPos(ary, value);
    ary_AllocAt(ary, at) = value;
}

// Record each distinct line of TEXT that REGX matches whole, trimmed and in
// sorted order, as `# check NAME:<line>`, and return how many lines it recorded.
// REGX is an SQL regex in the form acr reads: `%` matches any run, `_` any
// character, and `(a|b)` either branch.  This is the C++ form of
// `| grep | sort -u`; a test that expects no line checks the count.
int atf_comp::CheckMatch(strptr name, strptr text, strptr regx) {
    algo_lib::Regx re;
    algo_lib::Regx_ReadSql(re, regx, true);
    algo::StringAry match;
    ind_beg(algo::Line_curs, rawline, text) {
        algo::strptr line = algo::Trimmed(rawline);
        if (algo_lib::Regx_Match(re, line)) {
            i64 at = atf_comp::SortedPos(match, line);
            bool dup = at < ary_N(match) && algo::strptr_Eq(ary_qFind(match, at), line);
            if (!dup) {
                ary_AllocAt(match, at) = line;
            }
        }
    }ind_end;
    ind_beg(algo::StringAry_ary_curs, line, match) {
        atf_comp::Check(name, line);
    }ind_end;
    return i32(ary_N(match));
}

// Record each line of TEXT that the SQL regex REGX matches whole, in the order TEXT
// holds them and with their repeats, as `# check NAME:<line>`, and return how many
// lines it recorded.  REGX takes the form CheckMatch reads and is matched against
// the trimmed line, while the line is recorded as it stands apart from its trailing
// space, so the golden keeps its indentation.  This is the C++ form of `| grep` on
// output whose order and repeats the test pins, such as the stanzas of a generated
// config; CheckMatch is the form of `| grep | sort -u`.
int atf_comp::CheckLines(strptr name, strptr text, strptr regx) {
    algo_lib::Regx re;
    algo_lib::Regx_ReadSql(re, regx, true);
    int ret = 0;
    ind_beg(algo::Line_curs, line, text) {
        if (algo_lib::Regx_Match(re, algo::Trimmed(line))) {
            atf_comp::Check(name, algo::TrimmedRight(line));
            ret++;
        }
    }ind_end;
    return ret;
}

// Record the state of FILE, a path under the tempdir, as `# check NAME:<state>`:
// `present` for a regular file holding bytes, `empty` for one holding none,
// `directory` for a directory, and `absent`.
void atf_comp::CheckFile(strptr name, strptr file) {
    tempstr path = TempPath(file);
    strptr state = "absent";
    if (DirectoryQ(path)) {
        state = "directory";
    } else if (FileQ(path)) {
        state = GetFileSize(path) > 0 ? "present" : "empty";
    }
    Check(name, state);
}

// Return the lines of TEXT that the SQL regex REGX does not match whole, each as
// it stands and ended by a newline.  REGX takes the form CheckMatch reads, and
// each line is trimmed before the match.  This is the C++ form of `grep -v`: the
// test drops the lines it does not assert, then states the rest with CheckMatch
// or writes them with WriteSsimText.
tempstr atf_comp::DropMatch(strptr text, strptr regx) {
    algo_lib::Regx re;
    algo_lib::Regx_ReadSql(re, regx, true);
    tempstr ret;
    ind_beg(algo::Line_curs, line, text) {
        if (!algo_lib::Regx_Match(re, algo::Trimmed(line))) {
            ret << line << "\n";
        }
    }ind_end;
    return ret;
}

// Return the contents of the files in FILES, a space-separated list of paths,
// $-substituted and one after the other.  This is the C++ form of `cat FILES`
// that feeds a pipe: the test reads its fixture files and hands the text to
// DropMatch or WriteSsimText.
tempstr atf_comp::ReadFiles(strptr files) {
    tempstr ret;
    ind_beg(algo::Word_curs, file, files) {
        ret << algo::FileToString(atf_comp::Subst(file));
    }ind_end;
    return ret;
}

// Return TEXT with the value of every attribute NAME replaced by MASK, one line
// at a time.  An attribute is a word `NAME:value` that starts a line or follows
// a space, and its value runs to the next space.  Every other byte stays as it
// is.  This is the C++ form of `sed 's/NAME:[^ ]*/NAME:MASK/'`, for a value that
// differs from run to run in a line that atfdb.unstableattr does not cover.
tempstr atf_comp::MaskAttr(strptr text, strptr name, strptr mask) {
    tempstr key(tempstr() << name << ":");
    tempstr ret;
    ind_beg(algo::Line_curs, line, text) {
        ind_beg(algo::Sep_curs, word, line, ' ') {
            if (ind_curs(word).index > 0) {
                ret << ' ';
            }
            if (algo::StartsWithQ(word, key)) {
                ret << key << mask;
            } else {
                ret << word;
            }
        }ind_end;
        ret << "\n";
    }ind_end;
    return ret;
}

// Copy the directory FROM, its subdirectories included, to the directory TO,
// which holds FROM's files and nothing else when the call returns.
static void CopyDirRecurse(strptr from, strptr to) {
    algo::CreateDirRecurse(to);
    ind_beg(algo::Dir_curs, entry, algo::DirFileJoin(from,"*")) {
        tempstr target(algo::DirFileJoin(to,entry.filename));
        if (entry.is_dir) {
            CopyDirRecurse(entry.pathname, target);
        } else {
            algo::CopyFileX(entry.pathname, target, entry.mode & 0777);
        }
    }ind_end;
}

// Make the directory TO, $-substituted, a fresh copy of the directory FROM, and
// log the step as `# copy FROM TO`.  A test that edits a copy of data/ starts each
// stage from a fresh one, so no stage sees the rows an earlier one added.
void atf_comp::CopyDir(strptr from, strptr to) {
    atf_comp::Log(tempstr() << "# copy " << from << " " << to);
    tempstr dst(atf_comp::Subst(to));
    algo::RemDirRecurse(dst, true);
    CopyDirRecurse(atf_comp::Subst(from), dst);
}

// Write the ssim row ROW into the database under the directory DIR with acr, as
// one step of the test that ends when acr has written it.  ACTION is the acr
// option that says how: -insert adds the row, -update sets the attrs it names on
// the row with its key.
void atf_comp::WriteSsimRow(strptr dir, strptr action, strptr row) {
    atf_comp::FProc &acr = atf_comp::ProcStart(tempstr() << "$bindir/acr " << action << " -write -print:N -report:N -in:" << dir);
    atf_comp::ProcWrite(acr, row);
    atf_comp::ProcWriteEof(acr);
    atf_comp::ProcWait(acr);
}

// Multiplier on a comptest's wall-clock budget for the build under test.
//
// A comptest that starts a cluster and drives a client through it takes tens of
// seconds on the release build, and atfdb.comptest.timeout is the budget that
// work is given.  gcov instrumentation and valgrind each run the same work
// several times slower, so on those builds the budget expires while the test is
// still doing what it was asked to do, and the run is reported as a timeout of
// whichever process the harness happened to be reading.  The number states the
// time the test needs, so the harness scales it by what this build costs rather
// than every comptest carrying a figure tuned for the slowest one.
static double TimeoutScale() {
    bool instrumented = atf_comp::_db.cmdline.cfg == dev_Cfg_cfg_coverage
        || atf_comp::_db.cmdline.mode == command_atf_comp_mode_memcheck;
    return instrumented ? 4.0 : 1.0;
}

// Check if test timeout has been exceeded
static bool TimedOutQ() {
    atf_comp::FComptest *ct = atf_comp::_db.c_cur_comptest;
    double elapsed = algo::ElapsedSecs(atf_comp::_db.t0, algo::CurrSchedTime());
    return ct && elapsed >= ct->timeout * TimeoutScale();
}

// Write BYTES to the stdin of PROC as they stand, waiting for room while the
// reader is slow, until the test's budget runs out.  A tool that rejects its
// command line exits before it reads fd 0, so the write can reach a pipe whose
// read end is already gone.  What the tool did with the input reaches the golden
// through the tool's own output and exit code, so a broken pipe ends the write
// without failing the test.  On a socket, a reset or a broken pipe sets
// proc.reset, which the close logs as a `# reset` line.  Any other write error
// aborts the test.  SIGPIPE is ignored only for the duration of the write, since
// the disposition is process-global and survives exec into every child atf_comp
// spawns later.
static void WriteStdin(atf_comp::FProc &proc, strptr bytes) {
    auto prior = signal(SIGPIPE, SIG_IGN);
    i64 off = 0;
    int err = 0;
    while (off < bytes.n_elems && err == 0 && !TimedOutQ()) {
        ssize_t nwrite = write(proc.stdin_fd.value, bytes.elems + off, bytes.n_elems - off);
        int werr = nwrite < 0 ? errno : 0;
        if (nwrite > 0) {
            off += nwrite;
        } else if (werr == EAGAIN || werr == EWOULDBLOCK || werr == EINTR) {
            struct pollfd pfd;
            pfd.fd = proc.stdin_fd.value;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            (void)poll(&pfd, 1, 1000);
        } else {
            err = werr;
        }
    }
    signal(SIGPIPE, prior);
    bool gone = err == EPIPE || (proc.tcp && err == ECONNRESET);
    proc.reset = proc.reset || (proc.tcp && gone);
    errno = err;
    errno_vrfy_(off == bytes.n_elems || gone || TimedOutQ());
}

// Write the ssim rows TEXT, one per line, into the database under the directory
// DIR with acr -replace, as one step of the test that ends when acr has written
// them.  A test loads its fixture this way, from files checked in beside it.  The
// rows go to acr as written, with no $-substitution, and the log holds their count
// rather than the rows, since the golden would only repeat the fixture files.
void atf_comp::WriteSsimText(strptr dir, strptr text) {
    atf_comp::FProc &acr = atf_comp::ProcStart(tempstr() << "$bindir/acr -replace -write -print:N -report:N -in:" << dir);
    i32 nrow = 0;
    ind_beg(algo::Line_curs, line, text) {
        if (ch_N(algo::Trimmed(line)) > 0) {
            nrow++;
        }
    }ind_end;
    atf_comp::Log(tempstr() << acr.proc << " <- " << nrow << " rows");
    WriteStdin(acr, text);
    atf_comp::ProcWriteEof(acr);
    atf_comp::ProcWait(acr);
}

// Return true when the attribute ATTRNAME of a tuple headed HEAD is unstable,
// looking up head.attr and %.attr.  An element of a varlen field prints as
// `gw.0`, so the index is dropped and the field is looked up too: one `%.gw` row
// masks `gw`, `gw.0` and `gw.7`.  The field is also looked up by its last word as
// `%.%_<word>`, so one `%.%_cycles` row masks every cycle-count twin of a trace
// counter.
static bool UnstableAttrQ(strptr head, strptr attrname) {
    strptr base = Pathcomp(attrname, ".LL");
    strptr word = Pathcomp(base, "_RR");
    bool ret = false;
    if (atf_comp::ind_unstableattr_Find(tempstr() << head << "." << attrname)) {
        ret = true;
    } else if (atf_comp::ind_unstableattr_Find(tempstr() << "%." << attrname)) {
        ret = true;
    } else if (base != attrname && atf_comp::ind_unstableattr_Find(tempstr() << "%." << base)) {
        ret = true;
    } else if (word != base && atf_comp::ind_unstableattr_Find(tempstr() << "%.%_" << word)) {
        ret = true;
    }
    return ret;
}

// Return LINE with the values of its unstable attributes (UnstableAttrQ)
// replaced by ***, when the current comptest sets stablefld.  LINE is the child's
// raw line, so only its logcat and process prefixes (LinePrefixSkip) come ahead of
// the tuple, and they stay in front of the masked tuple.
static tempstr StabilizeLine(strptr line) {
    atf_comp::FComptest *ct = atf_comp::_db.c_cur_comptest;
    strptr body = atf_comp::LinePrefixSkip(line);
    if (ct && ct->stablefld) {
        algo::Tuple tuple;
        if (Tuple_ReadStrptrMaybe(tuple, body)) {
            bool changed = false;
            ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
                if (UnstableAttrQ(tuple.head.value, attr.name)) {
                    attr.value = "***";
                    changed = true;
                }
            }ind_end;
            if (changed) {
                tempstr out(ch_FirstN(line, line.n_elems - body.n_elems));
                Tuple_Print(tuple, out);
                return out;
            }
        }
    }
    return tempstr(line);
}

// Whether LINE is one the atfdb.unstableline table names, so the capture leaves
// it out.  The row names the head of the line's tuple (LinePrefixSkip).
// A line that is present on one host and absent on another, such as a core-shortage
// alarm that only a host with few cores prints, cannot be masked by value, so a row
// names its tuple head and the capture drops the line whole.  A row may also name an
// alarm code, and a line whose alarm attribute names it is dropped as well.
static bool UnstableLineQ(strptr line) {
    bool ret = false;
    algo::Tuple tuple;
    if (Tuple_ReadStrptrMaybe(tuple, atf_comp::LinePrefixSkip(line))) {
        strptr code = Pathcomp(attr_GetString(tuple, "alarm"), "@LL");
        ret = atf_comp::ind_unstableline_Find(tuple.head.value) != NULL
            || (ch_N(code) > 0 && atf_comp::ind_unstableline_Find(code) != NULL);
    }
    return ret;
}

// Emit output lines to log as "proc -> line"
// Skip gcov profiling noise from coverage-built binaries, and every line the
// atfdb.unstableline table names.
static void LogOutput(atf_comp::FProc &proc, strptr text) {
    ind_beg(algo::Line_curs, line, text) {
        if (!proc.quiet
            && ch_N(line) > 0
            && !StartsWithQ(line, "profiling:")
            && algo::FindStr(line, ".gcda:") == -1
            && !UnstableLineQ(line)) {
            atf_comp::Log(tempstr() << proc.proc << " -> " << StabilizeLine(line));
        }
    }ind_end;
}

// Record LINE, a line the test selected from FILE, in the log as `FILE -> LINE`,
// with the fields atfdb.unstableattr names masked, so a golden pins a fragment
// of a file without pinning the whole file.
void atf_comp::Excerpt(strptr file, strptr line) {
    atf_comp::Log(tempstr() << file << " -> " << StabilizeLine(line));
}

// Record, in the order FILE holds them, each line of FILE that the SQL regex REGX
// matches whole, each as an Excerpt.  REGX takes the form CheckMatch reads.  This
// is the C++ form of `grep` on a file whose line order the test pins.
void atf_comp::ExcerptMatch(strptr file, strptr regx) {
    algo_lib::Regx re;
    algo_lib::Regx_ReadSql(re, regx, true);
    ind_beg(algo::FileLine_curs, line, atf_comp::Subst(file)) if (algo_lib::Regx_Match(re, line)) {
        atf_comp::Excerpt(file, line);
    }ind_end;
}

// Return the leading `cd <dir> && ` of CMD, up to and including the space
// after the `&&`, or an empty string when CMD does not start that way.
static strptr CdPrefix(strptr cmd) {
    strptr prefix;
    int amp = algo::FindStr(cmd, "&&");
    if (StartsWithQ(cmd, "cd ") && amp != -1) {
        int end = amp + 2;
        while (end < ch_N(cmd) && cmd.elems[end] == ' ') {
            end++;
        }
        prefix = ch_FirstN(cmd, end);
    }
    return prefix;
}

// TRUE when WORD is a shell assignment, `NAME=value` with an identifier before
// the `=`: letters, digits and underscores, not starting with a digit.
static bool AssignmentWordQ(strptr word) {
    int eq = algo::FindChar(word, '=');
    bool ok = eq > 0 && !(word.elems[0] >= '0' && word.elems[0] <= '9');
    for (int i = 0; ok && i < eq; i++) {
        char c = word.elems[i];
        ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    }
    return ok;
}

// Return the leading part of CMD that comes before the program: a `cd <dir> && `
// (CdPrefix), then each `NAME=value ` assignment that sets the program's
// environment, with the spaces after it.  A wrapper such as valgrind goes after
// it, since valgrind asked to exec `cd` or an assignment exits 127.
static strptr WrapPrefix(strptr cmd) {
    int end = ch_N(CdPrefix(cmd));
    strptr word = Pathcomp(ch_RestFrom(cmd, end), " LL");
    while (AssignmentWordQ(word)) {
        end += ch_N(word);
        while (end < ch_N(cmd) && cmd.elems[end] == ' ') {
            end++;
        }
        word = Pathcomp(ch_RestFrom(cmd, end), " LL");
    }
    return ch_FirstN(cmd, end);
}

// Return the base name of the program CMD starts: the first word of CMD past
// its WrapPrefix, with its directory removed.
static strptr ProgramOf(strptr cmd) {
    strptr rest = Trimmed(ch_RestFrom(cmd, ch_N(WrapPrefix(cmd))));
    return Pathcomp(Pathcomp(rest, " LL"), "/RR");
}

// Return a process name unique within the test for the command CMD: the base
// name of the program it starts, with -N appended when that name is in use.
static tempstr DeriveProcName(strptr cmd) {
    tempstr base(ProgramOf(cmd));
    // find unique name
    tempstr name = tempstr()<< base;
    int suffix = 2;
    while (atf_comp::ind_proc_Find(name)) {
        name = tempstr() << base << "-" << suffix;
        suffix++;
    }
    return name;
}


// Whether a program name is a shell, a program that runs the command it is handed
// as a child.  The whole name is matched, never a suffix, because a comptest can
// name a script such as kafka-console-consumer.sh.
static bool ShellQ(strptr name) {
    return name == "sh" || name == "bash" || name == "dash" || name == "ksh" || name == "zsh";
}

// Return the pids of the children of process PID, space-separated, as `ps`
// lists them; empty when PID has none, is gone, or is no pid at all (0 or less).
// A test names a process it did not start through its parent, never by a pattern
// over every process on the machine.  A pid of 0 answers nothing because kill(0)
// signals the caller's own process group.
tempstr atf_comp::PsChildren(i32 pid) {
    tempstr ret;
    tempstr out = pid > 0 ? atf_comp::SysEval("ps -A -o pid= -o ppid=", algo::FailokQ(true)) : tempstr();
    ind_beg(algo::Line_curs, line, out) {
        i32 child = 0;
        i32 parent = 0;
        int n = 0;
        ind_beg(algo::Word_curs, word, line) {
            if (n == 0) {
                i32_ReadStrptrMaybe(child, word);
            } else if (n == 1) {
                i32_ReadStrptrMaybe(parent, word);
            }
            n++;
        }ind_end;
        if (parent == pid && child > 0) {
            ret << (ch_N(ret) > 0 ? " " : "") << child;
        }
    }ind_end;
    return ret;
}

// Return the pid of the process PROC runs, the program its command line names:
// PROC's own pid when bash exec'd the program, or else the child of PROC's shell
// that runs program NAME.
i32 atf_comp::ProcProgramPid(atf_comp::FProc &proc, strptr name) {
    i32 pid = proc.subproc.pid;
    return algo_lib::GetProcName(pid) == name ? pid : atf_comp::PsFind(pid, name);
}

// Return the state letter of process PID as ps prints it -- R running, S
// sleeping, T stopped, Z exited and unreaped -- or an empty string when PID is
// gone.
tempstr atf_comp::PsState(i32 pid) {
    tempstr out = atf_comp::SysEval(tempstr() << "ps -o stat= -p " << pid, algo::FailokQ(true));
    return tempstr(ch_FirstN(Trimmed(out), 1));
}

// True when process PID has ended: gone, or exited and not yet reaped.
bool atf_comp::PidGoneQ(i32 pid) {
    tempstr state(atf_comp::PsState(pid));
    return ch_N(state) == 0 || state == "Z";
}

// Return the pid of the first descendant of process PID, nearest first, that
// runs program NAME (algo_lib::GetProcName), or 0 when none does.
i32 atf_comp::PsFind(i32 pid, strptr name) {
    i32 ret = 0;
    tempstr queue(PsChildren(pid));
    while (ret == 0 && ch_N(queue) > 0) {
        tempstr next;
        ind_beg(algo::Word_curs, word, queue) {
            i32 child = 0;
            i32_ReadStrptrMaybe(child, word);
            if (ret == 0 && child > 0 && algo_lib::GetProcName(child) == name) {
                ret = child;
            }
            tempstr grand(PsChildren(child));
            if (ch_N(grand) > 0) {
                next << (ch_N(next) > 0 ? " " : "") << grand;
            }
        }ind_end;
        queue = next;
    }
    return ret;
}

// Spawn the shell command CMD, $-substituted, and return its process.  KEEP,
// when not empty, is a `|`-separated list of line prefixes: ProcRead skips a line
// that starts with none of them, so the golden omits values that differ from run
// to run, such as a rate.  The start line records KEEP.
atf_comp::FProc &atf_comp::ProcStart(strptr cmd, strptr keep DFLTVAL("")) {
    tempstr name = DeriveProcName(cmd);
    tempstr start;
    start << "# start " << name << " cmd:" << strptr_ToSsim(Trimmed(cmd));
    if (ch_N(keep) > 0) {
        start << Keyval("keep", keep);
    }
    atf_comp::Log(start);
    tempstr cmd_eff = Subst(cmd);
    cmd_eff = tempstr() << algo::TrimmedRight(cmd_eff);
    atf_comp::FProc &proc = proc_Alloc();
    // Wrap the command based on mode.  Coverage needs no wrapping: the command already
    // names build/coverage/<tool>, and GCC_PROFILE_DIR routes the gcda.
    u8 mode = atf_comp::_db.cmdline.mode;
    atf_comp::FComptest *ct = atf_comp::_db.c_cur_comptest;
    // The first process is the program under test and the rest are auxiliary, except in a
    // command-line tool test, where every process of the comptest's own target is under test.
    bool tool_proc = ct && ProgramOf(cmd_eff) == Pathcomp(ct->comptest, ".RL");
    if (mode == command_atf_comp_mode_memcheck && (proc_N() == 1 || tool_proc)) {
        // Follow children, so valgrind instruments the tool behind a shell script.  A pipeline
        // is out of reach; a test needing stdin writes it with ProcWrite.  Only for a shell
        // command, because a cluster test's supervisor spawns nodes that would never finish.
        bool shell_cmd = ShellQ(ProgramOf(cmd_eff));
        // Each traced process writes its own log (%p = pid), because they truncate a shared one.
        // The path is absolute, because a traced process may have cd'd into the tempdir.
        tempstr logbase;
        logbase << "temp/atf_comp/" << (ct ? strptr(ct->comptest) : strptr("unknown")) << "/" << name << ".memcheck";
        proc.memcheck_log = logbase;
        // Valgrind reads '%' as a format escape and bash splits on spaces, so double every '%'
        // in the path portion, leave the trailing %p live, then bash-quote the result.
        tempstr logfile = algo::DirFileJoin(algo::GetCurDir(), logbase);
        algo::Replace(logfile, "%", "%%");
        // Stop tracing at the C++ toolchain, whose binaries are not this repo's.  Name the
        // stages too, for a build that invokes one directly.  Patterns are quoted against globbing.
        strptr trace_child = shell_cmd ? " --trace-children=yes --trace-children-skip='*/cc,*/c++,*/cc1,*/cc1plus,*/gcc,*/gcc-*,*/g++,*/g++-*,*/clang,*/clang++,*/as,*/ld,*/collect2'" : "";
        // Ask for the leak search, which the pools' marks exist for.  Only a definite loss is an
        // error; a global-reachable or interior-pointer block is a held table.  The suppression path is absolute.
        tempstr suppfile = algo::DirFileJoin(algo::GetCurDir(), "conf/memcheck.supp");
        // The wrap goes in front of the program, after a leading `cd <dir> &&` and the
        // assignments that set its environment (WrapPrefix).
        tempstr prefix(WrapPrefix(cmd_eff));
        cmd_eff = tempstr() << prefix << "valgrind --tool=memcheck" << trace_child
                            << " --leak-check=full --errors-for-leak-kinds=definite"
                            << " --suppressions=" << algo::strptr_ToBash(suppfile)
                            << " --log-file=" << algo::strptr_ToBash(logfile) << ".%p.log "
                            << ch_RestFrom(cmd_eff, ch_N(prefix));
    } else if (mode == command_atf_comp_mode_valgrind && proc_N() == 1) {
        tempstr prefix(WrapPrefix(cmd_eff));
        cmd_eff = tempstr() << prefix << "valgrind " << ch_RestFrom(cmd_eff, ch_N(prefix));
    }
    proc.proc = name;
    proc.status = -1;
    // Run the (shell) command through bash.  FProc's cloexec (default) keeps the pipe
    // fds out of other procs' children, where an inherited copy would block EOF.
    ary_Alloc(proc.subproc.args) = "bash";
    ary_Alloc(proc.subproc.args) = "-c";
    ary_Alloc(proc.subproc.args) = cmd_eff;
    proc.subproc.fstdin  = "|"; // write end exposed as to_stdin
    proc.subproc.fstdout = "|"; // read end exposed as from_stdout
    proc.subproc.fstderr = ">&1"; // fold stderr into the stdout pipe
    proc.subproc.pgroup = true;
    algo_lib::ProcStart(proc.subproc);
    // The watcher kills the whole group at the comptest's budget, at the same TimeoutScale
    // as the harness, or at once when atf_comp dies first; a group no watcher takes dies now,
    // which fails its comptest (algo_lib::WatchGroupMaybe).
    double budget = atf_comp::_db.c_cur_comptest ? atf_comp::_db.c_cur_comptest->timeout * TimeoutScale() : 0;
    if (proc.subproc.pid > 0) {
        (void)algo_lib::WatchGroupMaybe(proc.subproc.pid, budget);
    }
    // Take ownership of the parent-side pipe ends.  The harness and the fbuf reader
    // close them, so detach from subproc to avoid a double close.
    proc.stdin_fd = proc.subproc.to_stdin;
    algo::Fildes read_fd = proc.subproc.from_stdout;
    proc.subproc.to_stdin = algo::Fildes();
    proc.subproc.from_stdout = algo::Fildes();
    algo::SetBlockingMode(read_fd, false);
    in_BeginRead(proc, read_fd);
    proc.keep = keep;
    proc_XrefMaybe(proc);
    return proc;
}

// Write SCRIPT, one shell line per line, to NAME.sh in the test's tempdir and
// start bash on it from the tempdir; return the process.  Each line is logged as
// `# NAME.sh: <line>` before the start, with its $-variables unreplaced, so the
// golden reads the same on every machine.
atf_comp::FProc &atf_comp::ScriptStart(strptr name, strptr script) {
    ind_beg(algo::Line_curs, line, script) {
        atf_comp::Log(tempstr() << "# " << name << ".sh: " << line);
    }ind_end;
    StringToFile(Subst(script), TempPath(tempstr() << name << ".sh"));
    return ProcStart(tempstr() << "cd $tempdir && bash " << name << ".sh");
}

// Run SCRIPT as ScriptStart does, check that it exits with EXPECTED_EXIT, and return
// everything it printed on stdout and stderr.  The log holds the script's lines, the
// start, the quiet switch and the exit, and none of the output, which is the
// ProcEval form of a script.  The test states the lines that concern it with
// CheckLines or CheckMatch.
tempstr atf_comp::ScriptEval(strptr name, strptr script, int expected_exit DFLTVAL(0)) {
    atf_comp::FProc &proc = atf_comp::ScriptStart(name, script);
    atf_comp::ProcQuiet(proc, true);
    atf_comp::ProcWriteEof(proc);
    tempstr ret(atf_comp::ProcRead(proc, ""));
    atf_comp::ProcWait(proc, expected_exit, ret);
    return ret;
}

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
atf_comp::FProc &atf_comp::TcpStart(strptr addr, strptr keep DFLTVAL("")) {
    tempstr name = DeriveProcName("tcp");
    atf_comp::Log(tempstr() << "# connect " << name << " addr:" << strptr_ToSsim(addr));
    tempstr addr_eff = Subst(addr);
    atf_comp::FProc &proc = proc_Alloc();
    proc.proc = name;
    proc.status = -1;
    proc.tcp = true;
    proc.keep = keep;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(u16(algo::ParseI64(Pathcomp(addr_eff, ":RR"), 0)));
    vrfy(inet_pton(AF_INET, Zeroterm(tempstr() << Pathcomp(addr_eff, ":RL")), &sa.sin_addr) == 1
         , tempstr() << "atf_comp.tcp_addr" << Keyval("addr", addr_eff));
    // SOCK_CLOEXEC is Linux's; fcntl marks the descriptor on every platform, and
    // the harness forks nothing between the two calls.
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    errno_vrfy_(fd >= 0);
    errno_vrfy_(fcntl(fd, F_SETFD, FD_CLOEXEC) == 0);
    int rc = connect(fd, (struct sockaddr*)&sa, sizeof(sa));
    vrfy(rc == 0, tempstr() << "atf_comp.tcp_connect" << Keyval("addr", addr_eff) << Keyval("err", strerror(errno)));
    proc.stdin_fd = algo::Fildes(fcntl(fd, F_DUPFD_CLOEXEC, 0));
    algo::Fildes read_fd(fd);
    algo::SetBlockingMode(read_fd, false);
    in_BeginRead(proc, read_fd);
    proc_XrefMaybe(proc);
    return proc;
}

// Keep PROC's writes and reads out of the log while QUIET holds, and log the
// switch as `# quiet PROC on` or `# quiet PROC off`.  For a probe that the test
// repeats until the cluster answers, so the golden holds what the probe decided
// and not how often it asked.  The connect and the close of a connection are
// logged whatever QUIET says, so a probe runs all its rounds on one connection.
void atf_comp::ProcQuiet(atf_comp::FProc &proc, bool quiet) {
    atf_comp::Log(tempstr() << "# quiet " << proc.proc << (quiet ? " on" : " off"));
    proc.quiet = quiet;
}

// Wait SECS seconds, scaled by the build as a comptest's budget is, and log
// `# sleep SECS`.  For a window whose length is the assertion: a test that
// requires something not to happen waits out the time in which it would have.
// The scale is four under coverage and memcheck, because a slower build needs a
// longer window to show the same absence.  A pace the test keeps against a
// server's clock calls algo::SleepMsec, since that clock runs the same in every build.
void atf_comp::Sleep(double secs) {
    atf_comp::Log(tempstr() << "# sleep " << secs);
    algo::SleepMsec(i64(secs * TimeoutScale() * 1000));
}

// Write MSG to the stdin of PROC as one line, $-substituted, trimmed and ended by
// TERMINATOR, and log it first as `<proc> <- <msg>` with MSG as the test wrote it, one
// log line per line of MSG.  A MSG of several lines goes out in one write.  A CRLF
// protocol passes "\r\n" as TERMINATOR.
// A tool that rejects its command line exits before it reads fd 0, so the write can
// meet a broken pipe.  The line is logged either way, and the broken pipe is the
// tool's verdict, so it is no harness failure.  Any other write error aborts the test.
// SIGPIPE is ignored only for the write, because the disposition survives exec into
// every later child and would change how the tools under test react.
void atf_comp::ProcWrite(atf_comp::FProc &proc, strptr msg, strptr terminator DFLTVAL("\n")) {
    if (!proc.quiet && ch_N(msg) == 0) {
        atf_comp::Log(tempstr() << proc.proc << " <- ");
    }
    ind_beg(algo::Line_curs, line, msg) {
        if (!proc.quiet) {
            atf_comp::Log(tempstr() << proc.proc << " <- " << algo::TrimmedRight(line));
        }
    }ind_end;
    tempstr line;
    line << Trimmed(Subst(msg)) << terminator;
    WriteStdin(proc, line);
}

// Send SIG to process PID, which WHAT names for the failure.  A pid of 0 or below ends
// the test before any signal: kill(0) reaches the test's own process group and kill(-1)
// every process of the user, and a pid read from a listing reads 0 or -1 when it names
// no running process.  A failed delivery ends the test too.
void atf_comp::SignalPid(i64 pid, int sig, algo::strptr what) {
    vrfy(pid > 0, tempstr() << "atf_comp.badpid" << Keyval("what", what) << Keyval("pid", pid)
         << Keyval("comment", "no running process to signal"));
    errno_vrfy(kill(pid_t(pid), sig) == 0, tempstr() << "kill " << what);
}

// Send SIGNAL to the process group PROC leads, and report whether a live process
// received it.  It is the one place that decides which pid reaches a comptest's
// processes, and a signal handler may call it because kill is its only call.
bool atf_comp::ProcSignal(atf_comp::FProc &proc, int signal) {
    // a reaped proc holds pid 0, and kill(0) signals the caller's own group
    bool sent = proc.subproc.pid > 0;
    if (sent) {
        int target = proc.subproc.pgroup ? -proc.subproc.pid : proc.subproc.pid;
        kill(target, signal);
    }
    return sent;
}

// Send SIGNAL to every process group this run created.
void atf_comp::ProcSignalAll(int signal) {
    ind_beg(atf_comp::_db_proc_curs, proc, atf_comp::_db) {
        atf_comp::ProcSignal(proc, signal);
    }ind_end;
}

// The name of SIGNAL, such as SIGUSR1, or its number when it has no standard name.
// A test's expected output records a kill by this name, since the numbers differ
// between platforms.
static tempstr SignalName(int signal) {
    tempstr ret;
    switch (signal) {
    case SIGHUP : ret << "SIGHUP" ; break;
    case SIGINT : ret << "SIGINT" ; break;
    case SIGQUIT: ret << "SIGQUIT"; break;
    case SIGABRT: ret << "SIGABRT"; break;
    case SIGKILL: ret << "SIGKILL"; break;
    case SIGUSR1: ret << "SIGUSR1"; break;
    case SIGSEGV: ret << "SIGSEGV"; break;
    case SIGUSR2: ret << "SIGUSR2"; break;
    case SIGPIPE: ret << "SIGPIPE"; break;
    case SIGALRM: ret << "SIGALRM"; break;
    case SIGTERM: ret << "SIGTERM"; break;
    case SIGCHLD: ret << "SIGCHLD"; break;
    case SIGCONT: ret << "SIGCONT"; break;
    case SIGSTOP: ret << "SIGSTOP"; break;
    case SIGTSTP: ret << "SIGTSTP"; break;
    default     : ret << signal   ; break;
    }
    return ret;
}

// Send SIGNAL to the process group PROC leads, which holds the command's shell and
// every tool it forked.  Record the kill so ProcWait reports the status as -1.
void atf_comp::ProcKill(atf_comp::FProc &proc, int signal) {
    atf_comp::Log(tempstr() << "# kill " << proc.proc << " signal:" << SignalName(signal));
    bool sent = atf_comp::ProcSignal(proc, signal);
    if (sent) {
        proc.killed = true;
    }
}

// Close process stdin (signal EOF)
void atf_comp::ProcWriteEof(atf_comp::FProc &proc) {
    if (ValidQ(proc.stdin_fd)) {
        atf_comp::Log(tempstr() << "# eof " << proc.proc);
        if (proc.tcp) {
            shutdown(proc.stdin_fd.value, SHUT_WR);
        }
        close(proc.stdin_fd.value);
        proc.stdin_fd = algo::Fildes();
    }
}

// True when PROC keeps LINE: PROC keeps every line, or LINE starts with one of
// the prefixes in PROC's keep list, and LINE holds none of the texts in PROC's
// drop list (ProcDrop).
static bool KeepLineQ(atf_comp::FProc &proc, strptr line) {
    bool ret = ch_N(proc.keep) == 0;
    ind_beg(algo::Sep_curs, prefix, proc.keep, '|') {
        ret = ret || algo::StartsWithQ(line, prefix);
    }ind_end;
    ind_beg(algo::Sep_curs, text, proc.drop, '|') {
        ret = ret && (ch_N(text) == 0 || algo::FindStr(line, text) == -1);
    }ind_end;
    return ret;
}

// Leave every line of PROC's output that holds one of DROP's texts, separated by
// |, out of the log and out of what each read returns.  A test drops a line whose
// presence another process's timing decides and whose subject the test leaves to
// a test of its own; the driver names the reason beside the call.
void atf_comp::ProcDrop(atf_comp::FProc &proc, strptr drop) {
    atf_comp::Log(tempstr() << "# drop " << proc.proc << " " << drop);
    proc.drop = drop;
}

// Grow the read buffer of PROC, which a part of one line fills, to twice its size up to
// 4 MiB, and clear the end of file the full buffer set, so the read goes on.  A line
// longer than the bound kills PROC and fails the test with atf_comp.line_too_long.
static void GrowLineBuf(atf_comp::FProc &proc) {
    i32 max_line = 4 << 20;
    if (in_Max(proc) >= max_line) {
        atf_comp::ProcKill(proc, SIGKILL);
        vrfy(false, tempstr() << "atf_comp.line_too_long"
             << Keyval("proc", proc.proc)
             << Keyval("max_line", max_line)
             << Keyval("comment", "read output with longer lines through atf_comp::SysEval, which goes through a file"));
    } else {
        proc.in_eof = false;
        proc.in_err = algo::Errcode();
        in_Realloc(proc, i32_Min(in_Max(proc) * 2, max_line));
    }
}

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
tempstr atf_comp::ProcRead(atf_comp::FProc &proc, strptr until, bool kill_on_timeout DFLTVAL(false)) {
    tempstr result;
    bool matched = false;
    bool term_sent = false;
    bool kill_sent = false;
    algo::SchedTime term_time;
    while (!matched && !proc.in_eof) {
        algo::aryptr<char> msg = in_GetMsg(proc);
        // a line that fills the buffer sets eof with E2BIG; it is no end of output
        bool fullq = !msg.elems && proc.in_err == algo::FromErrno(E2BIG);
        // a last line with no newline before end of file reads as a line too
        bool tailq = !msg.elems && proc.in_eof && in_N(proc) > 0;
        if (fullq) {
            GrowLineBuf(proc);
        } else if (msg.elems || tailq) {
            strptr line = tailq ? strptr((char*)(proc.in_elems + proc.in_start), in_N(proc)) : strptr(msg.elems, msg.n_elems);
            if (proc.tcp && ch_N(line) > 0 && line.elems[line.n_elems - 1] == '\r') {
                line.n_elems--;
            }
            if (KeepLineQ(proc, line)) {
                result << line << "\n";
                LogOutput(proc, line);
                matched = ch_N(until) > 0 && algo::FindStr(result, until) != -1;
            }
            if (tailq) {
                in_RemoveAll(proc);
            } else {
                in_SkipMsg(proc);
            }
        } else if (!proc.in_eof) {
            // No complete line yet — poll for more data or timeout
            struct pollfd pfd;
            pfd.fd = proc.in_iohook.fildes.value;
            pfd.events = POLLIN;
            int rc = poll(&pfd, 1, 1000);
            int err = errno;
            if (rc < 0 && err == EINTR) {
                // A signal interrupted the wait, which is no end of output.  Retry the wait, so that
                // only end of file ends the read, since a loaded machine delivers signals mid-poll.
            } else if (rc < 0 || (pfd.revents & POLLNVAL)) {
                // A peer that closes with our bytes unread resets the connection, and the poll can
                // report POLLERR alone.  The next read returns end of file, so only a failed poll is an error.
                vrfy(false, tempstr() << "atf_comp.pollerror"
                     << Keyval("proc", proc.proc)
                     << Keyval("until", until)
                     << Keyval("revents", pfd.revents)
                     << Keyval("comment", rc < 0 ? strerror(err) : "pipe reported an error"));
            } else if (TimedOutQ()) {
                // Check the deadline on every pass that yields no line.  On macOS a pipe that a child
                // holds open polls readable at once, so a check on a quiet second never runs.
                if (!kill_on_timeout) {
                    vrfy(false, tempstr() << "atf_comp.timeout"
                         << Keyval("proc", proc.proc)
                         << Keyval("until", until));
                } else if (!term_sent) {
                    ProcKill(proc, SIGTERM);
                    term_time = algo::CurrSchedTime();
                    term_sent = true;
                } else if (!kill_sent && algo::ElapsedSecs(term_time, algo::CurrSchedTime()) > 5.0) {
                    ProcKill(proc, SIGKILL);
                    kill_sent = true;
                } else if (kill_sent && algo::ElapsedSecs(term_time, algo::CurrSchedTime()) > 7.0) {
                    // A descendant in a session of its own escapes the group kill and can hold
                    // the pipe open for as long as it lives, so the read ends here.
                    proc.in_eof = true;
                }
            }
        }
    }
    // a buffer that grew for a long line returns to its reserve once drained
    in_Trim(proc);
    vrfy(matched || ch_N(until) == 0 || kill_on_timeout, tempstr() << "atf_comp.eof_before"
         << Keyval("proc", proc.proc)
         << Keyval("until", until));
    return result;
}

// Take the variables the test's cluster wrote about itself into the replacement
// scope.  A cluster picks its own ports and addresses, writes them to
// data/atfdb/var.ssim under its instance directory, and each becomes a
// $-substitution.  The atfdb.testenv row marked vardir names that directory.  Call
// it once the cluster is ready, when the file is complete.
void atf_comp::LoadClusterVar() {
    ind_beg(atf_comp::_db_testenv_curs,testenv,atf_comp::_db) if (testenv.vardir) {
        char *initdir = getenv(Zeroterm(tempstr()<<testenv.testenv));
        if (initdir != NULL) {
            ind_beg(algo::FileLine_curs, line, algo::DirFileJoin(initdir, "data/atfdb/var.ssim")) {
                atfdb::Var var;
                if (atfdb::Var_ReadStrptrMaybe(var, line)) {
                    SetVar(var.var, var.value);
                }
            }ind_end;
        }
    }ind_end;
}

// Wait for the cluster under PROC to print READY_FOR_TEST, then take the
// variables that cluster wrote about itself into the replacement scope
// (LoadClusterVar).  Return everything read up to READY_FOR_TEST, so a test
// that waits for a line its cluster may print before readiness finds it there.
tempstr atf_comp::WaitReadyForTest(atf_comp::FProc &proc) {
    tempstr out = ProcRead(proc, "READY_FOR_TEST");
    vrfy(algo::FindStr(out, "READY_FOR_TEST") != -1, tempstr() << "atf_comp.not_ready"
         << Keyval("proc", proc.proc)
         << Keyval("comment", "the cluster ended its output before announcing readiness"));
    LoadClusterVar();
    return out;
}

// Return the seconds left of the current test's timeout, scaled by the build, or
// zero outside a test.
double atf_comp::GetTimeLeft() {
    atf_comp::FComptest *ct = atf_comp::_db.c_cur_comptest;
    return ct ? ct->timeout * TimeoutScale() - algo::ElapsedSecs(atf_comp::_db.t0, algo::CurrSchedTime()) : 0;
}

// Wait until the file LOGNAME in the test's tempdir holds NREADY lines of
// READY_FOR_TEST, then log `LOGNAME: ready`.  PROC started the cluster with its
// output redirected to LOGNAME, and the shell that runs the redirection creates the
// file, so a missing file is a cluster that is not ready yet.  Fail the test with
// atf_comp.not_ready when PROC exits first, or when the test's time runs out
// (GetTimeLeft).
void atf_comp::WaitReadyLog(atf_comp::FProc &proc, strptr logname, int nready) {
    tempstr path(TempPath(logname));
    bool ready = false;
    bool gone = false;
    ind_beg(algo::retry_curs, retry, GetTimeLeft(), true) {
        ready = algo::FileQ(path)
            && CountMatch(algo::FileToString(path, algo::FileFlags()), "%READY_FOR_TEST%") >= nready;
        gone = !ready && atf_comp::PidGoneQ(proc.subproc.pid);
        retry.accept = ready || gone;
        retry.comment << nready << " READY_FOR_TEST in " << logname;
    }ind_end;
    vrfy(ready, tempstr() << "atf_comp.not_ready"
         << Keyval("proc", proc.proc)
         << Keyval("log", logname)
         << Keyval("nready", nready)
         << Keyval("comment", gone
                   ? "the cluster exited before it wrote enough READY_FOR_TEST lines to its log"
                   : "the cluster wrote too few READY_FOR_TEST lines to its log within the test's time"));
    atf_comp::Log(tempstr() << logname << ": ready");
}

// Wait for process to exit, drain remaining stdout into log.  The helper enforces
// no expected exit code.
static void ProcWaitImpl(atf_comp::FProc &proc) {
    if (proc.tcp && proc.status == -1) {
        // A socket closed with bytes still unread in its receive buffer is
        // aborted: the kernel sends a reset and discards what it has not yet
        // transmitted.  A test that writes a burst the server is slow to take,
        // and closes with the server's greeting unread, loses the burst's tail
        // that way.  So the socket half-closes, which queues the end of the
        // stream behind every byte written, then discards what the server sent
        // and the test never read, and only then closes.
        //
        // A server that ends the connection the same way leaves the test an end
        // of file after its last reply.  One that closes with the test's bytes
        // unread sends a reset, and the log says so with a `# reset` line, so a
        // golden records which of the two the server did.
        bool reset = proc.reset || proc.in_err == algo::FromErrno(ECONNRESET);
        if (ValidQ(proc.in_iohook.fildes)) {
            shutdown(proc.in_iohook.fildes.value, SHUT_WR);
            char buf[4096];
            ssize_t n = 0;
            do {
                n = read(proc.in_iohook.fildes.value, buf, sizeof(buf));
            } while (n > 0);
            reset = reset || (n < 0 && errno == ECONNRESET);
        }
        if (reset) {
            atf_comp::Log(tempstr() << "# reset " << proc.proc);
        }
        if (ValidQ(proc.stdin_fd)) {
            close(proc.stdin_fd.value);
            proc.stdin_fd = algo::Fildes();
        }
        if (ValidQ(proc.in_iohook.fildes)) {
            close(proc.in_iohook.fildes.value);
            proc.in_iohook.fildes = algo::Fildes();
        }
        proc.status = 0;
        atf_comp::Log(tempstr() << "# close " << proc.proc);
    } else if (proc.subproc.pid != 0) {
        ProcWriteEof(proc);
        ProcRead(proc, "", true /*kill_on_timeout*/);
        if (ValidQ(proc.in_iohook.fildes)) {
            close(proc.in_iohook.fildes.value);
            proc.in_iohook.fildes = algo::Fildes();
        }
        algo_lib::ProcWait(proc.subproc);
        proc.status = algo_lib::ProcExitCode(proc.subproc);
        if (proc.killed) {
            proc.status = -1;
        }
        atf_comp::Log(tempstr() << "# exit " << proc.proc << " code:" << proc.status);
        // Check the valgrind memcheck logs, one per traced pid.  An error goes into the test
        // log, so the carrying comptest fails.  A log with no ERROR SUMMARY, from a signal-killed
        // process, is named on the harness's stdout, because a killed descendant is routine; a
        // passing test's tempdir goes when it ends, so the line names the flag that keeps it.
        if (ch_N(proc.memcheck_log) > 0) {
            ind_beg(algo::Dir_curs, entry, tempstr() << proc.memcheck_log << ".*.log") {
                i32 nerror = 0;
                bool summary_found = false;
                ind_beg(algo::FileLine_curs, line, entry.pathname) {
                    algo::StringIter it(line);
                    GetWordCharf(it);
                    it.Ws();
                    if (SkipStrptr(it, "ERROR SUMMARY:") && TryParseI32(it, nerror)) {
                        summary_found = true;
                        break;
                    }
                }ind_end;
                if (!summary_found) {
                    prlog("# memcheck log has no ERROR SUMMARY (see " << entry.pathname << "; -keeptemp keeps it after a pass)");
                } else if (nerror > 0) {
                    atf_comp::Log(tempstr() << "# memcheck errors: " << nerror << " (see " << entry.pathname << ")");
                    atf_comp::SysCmd(tempstr() << "cat " << entry.pathname);
                }
            }ind_end;
        }
    }
}

// Wait for process to exit; verify it exited with EXPECTED_EXIT (default 0).
// -1 means the process was killed (via ProcKill).  Procs that are never
// passed to ProcWait are not checked — ProcWaitAll drains them silently.
// OUT, the output a quiet process printed, ends the failure's message, since the log
// holds none of it and it names why the process failed.
void atf_comp::ProcWait(atf_comp::FProc &proc, int expected_exit DFLTVAL(0), strptr out DFLTVAL("")) {
    ProcWaitImpl(proc);
    vrfy(proc.status == expected_exit, tempstr()
         <<"atf_comp: "<<proc.proc<<" exited with code "<<proc.status
         <<", expected "<<expected_exit
         <<(ch_N(out) > 0 ? tempstr() << "; its output ends: " << ch_LastN(out, 2000) : tempstr()));
}

// Get process exit code
int atf_comp::ProcStatus(atf_comp::FProc &proc) {
    return proc.status;
}

// Run the command CMD as a process of the test, check that it exits with
// EXPECTED_EXIT, and return everything it printed on stdout and stderr.  The log
// holds the start, the quiet switch and the exit but none of the output, since what
// a tool reports about this tree moves with the tree.  The test states the lines
// that concern it with CheckMatch, or a verdict with Check.
tempstr atf_comp::ProcEval(strptr cmd, int expected_exit DFLTVAL(0)) {
    atf_comp::FProc &proc = atf_comp::ProcStart(cmd);
    atf_comp::ProcQuiet(proc, true);
    atf_comp::ProcWriteEof(proc);
    tempstr ret(atf_comp::ProcRead(proc, ""));
    atf_comp::ProcWait(proc, expected_exit, ret);
    return ret;
}

// Wait for all procs in reverse order; do not enforce exit codes here.
// Tests assert exit codes with explicit ProcWait; this is the cleanup sweep.
void atf_comp::ProcWaitAll() {
    for (int i = proc_N() - 1; i >= 0; i--) {
        ProcWaitImpl(proc_qFind(i));
    }
}

// Return how many pidfiles in TEMPDIR a live process holds locked (algo_lib::LockHeldQ).
static int PidfileHeldN(algo::strptr tempdir) {
    int ret = 0;
    ind_beg(algo::Dir_curs, entry, tempstr() << tempdir << "/*.pid") {
        ret += algo_lib::LockHeldQ(entry.pathname) ? 1 : 0;
    }ind_end;
    return ret;
}

// Send SIG to the process that holds each pidfile in TEMPDIR, named only when the lock table and
// the file agree on it (algo_lib::GetLockHolderPid), so a pid that outlived its lock's taker, or
// was reused, gets nothing.
static void SignalPidfileHolder(algo::strptr tempdir, int sig) {
    ind_beg(algo::Dir_curs, entry, tempstr() << tempdir << "/*.pid") {
        i32 pid = algo_lib::GetLockHolderPid(entry.pathname);
        if (pid > 0) {
            (void)kill(pid, sig);
        }
    }ind_end;
}

// Stop every daemon whose pidfile in TEMPDIR is still locked after the comptest, whatever path the
// test ended on.  A process that is still stopping gets 5 scaled seconds to end on its own.  Then
// each holder of a pidfile there gets SIGTERM and up to 10 scaled seconds, and the rest SIGKILL
// and 5 more.  A node that a cluster started with -daemon leads its own session, so the process
// groups ProcStart made never reach it.  Each pidfile still held after the grace is logged, so a
// test that passes and leaves a process behind fails.
void atf_comp::StopInstance(algo::strptr tempdir) {
    if (PidfileHeldN(tempdir) > 0) {
        ind_beg(algo::retry_curs, retry, 5.0 * TimeoutScale(), true) {
            retry.accept = PidfileHeldN(tempdir) == 0;
            retry.comment << "processes of the instance still stopping";
        }ind_end;
    }
    ind_beg(algo::Dir_curs, entry, tempstr() << tempdir << "/*.pid") {
        if (algo_lib::LockHeldQ(entry.pathname)) {
            atf_comp::Log(tempstr() << "# stop " << algo::Pathcomp(entry.filename, ".RL"));
        }
    }ind_end;
    if (PidfileHeldN(tempdir) > 0) {
        SignalPidfileHolder(tempdir, SIGTERM);
        ind_beg(algo::retry_curs, retry, 10.0 * TimeoutScale(), true) {
            retry.accept = PidfileHeldN(tempdir) == 0;
            retry.comment << "processes of the instance after SIGTERM";
        }ind_end;
    }
    if (PidfileHeldN(tempdir) > 0) {
        SignalPidfileHolder(tempdir, SIGKILL);
        ind_beg(algo::retry_curs, retry, 5.0 * TimeoutScale(), true) {
            retry.accept = PidfileHeldN(tempdir) == 0;
            retry.comment << "processes of the instance after SIGKILL";
        }ind_end;
    }
}

// Begin part NAME of a comptest that runs several checks on one cluster: wait for
// every process the previous part started, then log `# part NAME`.  A part that left
// a client connected would carry it into the next part, which could then receive
// what that part publishes.  The first call waits for nothing, because the processes
// already running are the cluster the parts share.  atf_comp selects no single
// part, so a comptest with parts runs and captures as a whole.
void atf_comp::Part(strptr name) {
    for (int i = proc_N() - 1; atf_comp::_db.part_nproc >= 0 && i >= atf_comp::_db.part_nproc; i--) {
        ProcWaitImpl(proc_qFind(i));
    }
    atf_comp::Log(tempstr() << "# part " << name);
    atf_comp::_db.part_nproc = proc_N();
}

// Compose the deny-write scaffold: a bash line that prepares the test's tempdir with
// a read-only directory ro/ and runs TOOL against it, so the tool's attempt to
// rewrite a file under ro/ fails with EACCES.  SEED creates the fixture files under
// ro/ before the directory is locked.
// The EXIT trap restores the mode on normal exit, and the TERM trap on the harness's
// timeout kill, because a directory left at 0555 breaks the next run's tempdir
// cleanup.  The SIGKILL that follows 5s later still leaves it locked.
// WARNING: chmod-based denial needs an unprivileged runner.  Under CAP_DAC_OVERRIDE
// the write succeeds and every deny-write golden mismatches.
tempstr atf_comp::DenyWriteCmd(strptr seed, strptr tool) {
    tempstr script;
    script << "cd $tempdir && mkdir ro && " << seed
           << " && trap \"chmod 755 ro\" EXIT && trap \"exit 1\" TERM && chmod 555 ro && " << tool;
    return tempstr() << "bash -c '" << script << "'"; // ignore:hand_quote -- quotes wrap the bash -c script, target syntax
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------

// Return the platform the build under test was made for, as uname -s names it: the uname
// that begins the key of the builddir that build/<cfg> links to.  A test of behavior that
// one platform alone has (the jail of Landlock and seccomp, taskset) compares it with that
// platform's dev.uname symbol first and calls SkipTest on any other.
algo::strptr atf_comp::BuildUname() {
    tempstr builddir(algo::ReadLink(tempstr() << "build/" << atf_comp::_db.cmdline.cfg));
    return algo::strptr(dev::Builddir_uname_Get(builddir));
}

// Skip the test in progress for REASON.  The harness prints REASON as atf_comp.skip,
// counts the run as skipped, and compares no log.  Call it before the test starts
// anything, when it needs a program that neither this tree nor the bindir holds.
void atf_comp::SkipTest(algo::strptr reason) {
    atf_comp::_db.skip_reason = reason;
}

// Return the shell command that runs CMD under what is left of the test's
// timeout, `timeout -k 5 <secs> bash -c CMD`, or `bash -c CMD` outside a test.
static tempstr BoundCmd(algo::strptr cmd) {
    double left = atf_comp::GetTimeLeft();
    tempstr ret;
    if (atf_comp::_db.c_cur_comptest) {
        // rounded up, so the bound fires past the deadline and SysCmd reads it as a timeout
        ret << algo::GnuTimeoutPath() << " -k 5 " << i64(left > 0 ? left : 0) + 1 << " ";
    }
    ret << "bash -c " << strptr_ToBash(cmd);
    return ret;
}

// Run CMD under bash and return its wait status, as algo::SysCmd does (FAIL_OK, DRY_RUN,
// ECHO), held to what is left of the test's timeout.  A command run out of the log has no
// process the harness reads, so every such command comes here, and one that the bound
// ends fails the test as atf_comp.timeout, naming CMD.
int atf_comp::SysCmd(strptr cmd, algo::FailokQ fail_ok DFLTVAL(algo::FailokQ(true)), algo::DryrunQ dry_run DFLTVAL(algo::DryrunQ(false)), algo::EchoQ echo DFLTVAL(algo::EchoQ(false))) {
    if (echo && !dry_run) {
        prlog(cmd);
    }
    int rc = algo::SysCmd(BoundCmd(cmd), algo::FailokQ(true), dry_run, algo::EchoQ(false));
    bool late = WIFEXITED(rc) && (WEXITSTATUS(rc) == 124 || WEXITSTATUS(rc) == 137) && TimedOutQ();
    vrfy(!late, tempstr() << "atf_comp.timeout" << Keyval("cmd", cmd));
    vrfy(rc == 0 || fail_ok, tempstr() << "algo_lib.exec" << Keyval("cmd", cmd) << Keyval("comment", algo::DescribeWaitStatus(rc)));
    return rc;
}

// Run CMD through atf_comp::SysCmd and return its stdout, as algo::SysEval does (FAIL_OK,
// MAX_OUTPUT, ECHO, OUT_STATUS).  Stdout goes to a file, so a descendant that keeps it
// open cannot hold the call past the bound; in a test the file lives in the test's tempdir,
// so a call the bound ends leaves it with the test's evidence.
tempstr atf_comp::SysEval(strptr cmd, algo::FailokQ fail_ok, int max_output DFLTVAL(1 << 24), bool echo DFLTVAL(false), int *out_status DFLTVAL(NULL)) {
    tempstr outfile = atf_comp::_db.c_cur_comptest ? atf_comp::TempPath("syseval.log") : tempstr() << "temp/atf_comp." << getpid() << ".syseval";
    tempstr ret;
    int rc = 0;
    if (cmd != "") {
        rc = atf_comp::SysCmd(tempstr() << "( " << cmd << "\n) >" << strptr_ToBash(outfile), algo::FailokQ(true), algo::DryrunQ(false), algo::EchoQ(echo));
        ret = algo::FileToString(outfile);
        (void)unlink(Zeroterm(outfile));
    }
    bool toobig = ch_N(ret) > max_output;
    vrfy(!toobig || fail_ok, tempstr() << "algo_lib.max_output_exceeded" << Keyval("max_n", max_output) << Keyval("cmd", cmd));
    vrfy(rc == 0 || fail_ok, tempstr() << "algo_lib.cmd_status_error" << Keyval("comment", algo::DescribeWaitStatus(rc)) << Keyval("cmd", cmd));
    if (out_status) {
        *out_status = rc;
    }
    if (toobig) {
        ret = "";
    }
    return ret;
}

// Run CMD, with the test's variables substituted, out of the test log, and
// return what it printed on stdout and stderr.  A command that fails fails the
// test, naming CMD and its output (atf_comp::SysCmd bounds it).
tempstr atf_comp::EvalUnlogged(algo::strptr cmd) {
    tempstr cmd_eff = atf_comp::Subst(cmd);
    int rc = 0;
    tempstr ret(atf_comp::SysEval(tempstr() << "( " << cmd_eff << "\n) 2>&1", algo::FailokQ(true), 1 << 24, false, &rc));
    vrfy(rc == 0, tempstr() << "atf_comp.unlogged_fail" << Keyval("cmd", cmd_eff) << Keyval("out", ret));
    return ret;
}
