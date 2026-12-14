## atf_comp - Component test runner: spawn processes and diff the log against a reference
<a href="#atf_comp"></a>

`atf_comp` runs the component tests, which check a tool from the outside by
running it as a process.  A comptest is a C++ function that starts processes,
writes their input and reads what they print.  The runner records all of that
in a log and compares the log with a reference file committed under
`test/atf_comp/`, and the test passes when the two agree.

### Syntax
<a href="#syntax"></a>
```usage
atf_comp: Component test runner: spawn processes and diff the log against a reference
Usage: atf_comp [[-comptest:]<regx>] [options]
    OPTION      TYPE    DFLT       COMMENT
    -in         string  "data"     Input directory or filename, - for stdin
    [comptest]  regx    "%"        Select comptest (SQL regex)
    -cijob      regx    "%"        Run only the comptests that the matched cijobs run
    -impl       regx    "cpp"      Runs by impl (SQL regex): cpp runs C++ alone, % adds every impl
    -mode       enum    run        Test mode (run|capture|memcheck|valgrind|mdbg|edit|editsource|print|printinput|mdbgall|del)
    -capture                       Alias for -mode:capture
    -ee                            Alias for -mode:editsource
    -e                             Alias for -mode:edit
    -cfg        string  "release"  Configuration (determines bindir)
    -bindir     string  ""         Directory of the programs under test; empty takes build/<cfg>
    -maxerr     int     3          Exit after this many errors
    -keeptemp                      Keep the tempdir of a passing test
    -keepfail   int     20         Evidence dirs of failed runs kept in temp/atf_comp.fail
    -verbose    flag               Verbosity level (0..255); alias -v; cumulative
    -debug      flag               Debug level (0..255); alias -d; cumulative
    -trace      string  ""         Trace expression: log categories to enable, as category[:filter],...
    -help                          Print help and exit; alias -h
    -version                       Print version and exit
    -signature                     Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

#### Where the tests live
<a href="#where-the-tests-live"></a>

Each comptest is a row of `atfdb.comptest`, named `<ns>.<name>` after the
namespace it drives, and there are ~1000 of them.  The row gives the test's
timeout in seconds, the memcheck cijob that runs it under valgrind, the coverage
cijob that runs it under gcov, and `stablefld`, which turns on masking of unstable
attributes.  The test's function is `comptest_<ns>_<name>` in
`cpp/atf_comp/<ns>.cpp`, and its reference file is `test/atf_comp/<ns>.<name>`.
`acr comptest` lists the tests, and `atf_comp` carries the rows it was built
with, since the table is compiled in.

#### Running a test and reading its log
<a href="#running-a-test-and-reading-its-log"></a>

For each selected comptest, `atf_comp` empties the directory
`temp/atf_comp/<name>`, calls the test's function, and waits for every process
the function started.  It then compares the log with the reference and prints
the diff when they differ.  A test that throws prints its log instead.
Each test reports an `atf_comp.begin` and an `atf_comp.end` line, each failure
adds an `atf_comp.fail` line naming its reason, and a final `report.atf_comp`
line counts the run.  The exit code is nonzero when any test failed, and when
a `-maxerr` stop left a selected test unrun.

A test that passes, or skips itself, has its tempdir deleted when it ends,
since a sweep of every test leaves gigabytes there; `-keeptemp` keeps it.  A
failed test's tempdir stays until the test runs again.

A failed run copies its evidence to `temp/atf_comp.fail/<time>.<name>/`, which
no later run empties: `out.log` is the log the run compared with the
reference (each command, each line the test wrote and the lines its processes
printed on stdout and stderr, after the filters that keep it stable),
`diff.log` the whole mismatch diff, and `run/` every file of the tempdir whose
name ends in `.log`, at its path there, the memcheck reports included.  Output
a test sends to a file of another name stays in the tempdir alone.  The names
begin with the UTC time, so `ls` lists the oldest first.  The end of the run
deletes the oldest beyond the newest 20 (`-keepfail`) and keeps every directory
the run wrote, so each fail line names a directory that exists.  The CI jobs
that run comptests upload the directory with their artifact.

The fail lines print together at the end of the run, so the tail of a long CI
log names every failed test, and each names its evidence directory.  An
`output mismatch` repeats its diff under its fail line, at most forty lines of
it, and an `atf_comp.mismatch` line follows with the diff's length and the file
that holds all of it.

```
atf_comp.fail  comptest:acr.BadInsert  reason:"output mismatch"  evidence:temp/atf_comp.fail/20261118-063551.745674.acr.BadInsert
2c2
< acr <- dmmeta.ns  ns:ns1        nstype:exe      license:xx   comment:"EDITED will be inserted"
---
> acr <- dmmeta.ns  ns:ns1        nstype:exe      license:xx   comment:"This record will be inserted"
atf_comp.mismatch  comptest:acr.BadInsert  nline:4  nshown:4  file:temp/atf_comp.fail/20261118-063551.745674.acr.BadInsert/diff.log
```

A `<` line is the reference and a `>` line is what the run printed.

A test whose target this platform cannot build is skipped rather than run.
`abt` drops such a target because the platform lacks a library it requires
(`dev.targsyslib`, `dev.syslibuname`), so its binary never exists.  Before the run, `atf_comp` asks `abt` about the targets of the selected
tests, prints an `atf_comp.skip` line naming each test it takes off and the
library its target lacks, and counts them as `nskip` in the report.

A test of behavior that one platform alone has, such as the userproc jail on
Linux, checks the platform in its code before it starts anything.  On any other
platform it skips itself, and its `atf_comp.skip` line names the platform.  The
platform is the one the build under test was made for, which the `build/<cfg>`
link names.

A command line names the build under test and the test's own directory through
variables: `$bindir` is `build/<cfg>`, `$tempdir` is `temp/atf_comp/<name>`, and
`$comptest` and `$timeout` are the test's name and budget, and `$impl` is the
run's impl (`cpp` in the C++ run).  `$topdir` is the
absolute path of the checkout, for a command that changes into `$tempdir`.  Three name tools by
their path: `$kafkabin` holds the Kafka scripts, `$nginx` is the nginx that
ainst installed, and `$gtimeout` is GNU timeout, since a test may narrow PATH.
The last two differ between Linux and macOS.  `$hostpath` is the PATH atf_comp
started with.  A test that runs target llt or lltui, itself or through `atfdb.comptestdep`, gets `HOME` set to
`$topdir/$tempdir/home`, which the runner makes, so its llt cannot reach the user's credd
and, through it, the paid model API.  Every row of `atfdb.testenv` goes into the environment as well;
its PATH row puts the JDK that ainst pins ahead of `$hostpath`, so a Java test runs
that JDK wherever ainst installed it.  atf_x2 exports the same rows, except a
`vardir` one.

Here is `acr.BadInsert`, which starts `acr -insert` and writes two records
into it:

```cpp
void atf_comp::comptest_acr_BadInsert() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/acr -insert ns:ns%");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:exe      license:xx   comment:\"This record will be inserted\"");
    atf_comp::ProcWrite(proc, "dmmeta.ns  ns:ns1        nstype:lib      license:yy   comment:\"This record will not\"");
}
```

Its reference file `test/atf_comp/acr.BadInsert` is the log that run produces:

```text
# start acr cmd:"$bindir/acr -insert ns:ns%"
acr <- dmmeta.ns  ns:ns1        nstype:exe      license:xx   comment:"This record will be inserted"
acr <- dmmeta.ns  ns:ns1        nstype:lib      license:yy   comment:"This record will not"
# eof acr
acr -> acr.insert  dmmeta.ns  ns:ns1  nstype:exe  license:xx  comment:"This record will be inserted"
acr -> report.acr  n_select:1  n_insert:1  n_delete:0  n_ignore:1  n_update:0  n_file_mod:0  n_badline:0
# exit acr code:0
```

A line marked `<-` is input the test wrote, and a line marked `->` is output the
process printed.  Each process takes the name of the program it runs, and a
second process of the same program carries the name with `-2` appended.  The command
lines keep their variables unreplaced, so the reference reads the same on every
machine.

#### Writing a comptest
<a href="#writing-a-comptest"></a>

A test function drives its processes with these calls:

- `ProcStart(cmd)` starts `cmd` under bash, after `$`-substitution, and returns
  the process.
- `ScriptStart(name, script)` writes a script, one command per line, to
  `name.sh` in the tempdir and runs bash on it.  The log shows each line as
  `# name.sh: <line>`.
- `ProcWrite(proc, line)` writes one line to the process's stdin.  An optional
  third argument is the line terminator, for a protocol that wants `"\r\n"`.
- `ProcWriteEof(proc)` closes the process's stdin.
- `ProcRead(proc, until)` reads the process's output until the text `until`
  appears, or to end of file when `until` is empty, and returns what it read.
- `ProcWait(proc, code)` closes stdin, reads the rest of the output, and fails
  the test unless the process exited with `code`, which defaults to zero.  A
  process killed with `ProcKill(proc, signal)` reports -1.
- `SetVar(name, value)` defines `$name` for later command lines.
- `SetEnv(name, value)` and `UnsetEnv(name)` change the environment of every
  process started after them, and `ClearEnv()` restores the runner's own.  The
  runner also restores it after every test.
- `Stage(name)` logs `# stage name`, so a reader can tell one run of the tool
  from the next.
- `TcpStart(addr, keep)` connects to `host:port` and returns the connection
  as a process: `ProcWrite` sends a line, `ProcRead` reads the server's lines
  without their carriage returns, and `ProcWait` closes it at once.  `keep`, a
  `|`-separated list of line prefixes, drops every other line.
- `ProcQuiet(proc, on)` keeps a process's writes and reads out of the log, for
  a probe repeated until the cluster answers it.
- `ProcDrop(proc, drop)` drops each line of the process that holds one of the
  `|`-separated texts of `drop`, for a line whose presence another process's
  timing decides, and logs `# drop proc drop`.  The driver names the reason in
  a comment.
- `WaitReadyLog(proc, log, n)` waits until the tempdir file `log` holds `n`
  lines of `READY_FOR_TEST`, for a supervisor `proc` whose output goes to a
  file.  It fails the test as `atf_comp.not_ready` when `proc` exits first or
  the test's time runs out.

After each test, the runner stops every process that still holds a pidfile
lock under the tempdir, and logs `# stop <proc>` for each one.
- `Sleep(secs)` waits, scaled by the build, and logs `# sleep secs`.
- `Part(name)` waits for every process the previous part started and logs
  `# part name`, so several checks can share one cluster.  A test with parts
  runs and captures as a whole; there is no selector for one part.
- `Check(name, value)` logs `# check name:value`, and `CheckFile(name, file)`
  logs whether a file under the tempdir is present, empty, a directory or absent.

A process that the test never waits for is still drained when the function
returns, and the runner logs its exit code without checking it.

Each process a test starts leads a process group, and every process it forks
stays in that group unless it starts a session of its own.  A watcher, a
process the runner forks at its first start into a session of its own, kills
each group with SIGKILL once the test's timeout, scaled by the build, has
passed since the group started, and kills every group left the moment the
runner ends, a SIGKILL of the runner included.  A server a test leaves
behind therefore never outlives its run.  A daemon that starts its own
session, such as a cluster node, is out of the watcher's reach; the pidfile
stop above ends it.

#### Keeping the log stable
<a href="#keeping-the-log-stable"></a>

A timestamp, a port or a generated id changes from run to run, and four tables
keep such values out of the comparison.

- `atfdb.unstableattr` masks an attribute of an ssim tuple to `***`, for a
  comptest with `stablefld:Y`.  An entry names one tuple head, as in
  `gcache.error.err`, or every head, as in `%.builddate`.
- `atfdb.unstableline` drops every line whose tuple head it names, and every
  line whose `alarm` attribute carries an alarm code it names.  Use it for
  a line that appears on some hosts and not on others.
- `atfdb.sortline` sorts each run of adjacent lines with the head it names,
  on both sides of the comparison, for events that arrive in no promised order.
- `atfdb.tfilt` gives one comptest a shell filter that reads the whole log on
  stdin and writes the filtered log on stdout.  `atf_cmdline.Sig` uses
  `sed -E -f test/filt.sed`.  The filter runs in capture mode as well.

#### Memory checking
<a href="#memory-checking"></a>

`-mode:memcheck` runs the comptests whose `memcheck` column names a cijob,
optionally narrowed by `-cijob`, and skips those tagged `none`.  It runs the
first process, and every process running the tool the test is named after,
under valgrind memcheck with a leak check.  A memory error or a definite leak
adds a `# memcheck errors:` line to the log, so the test fails against its
reference.  This mode multiplies timeouts by 30.

### Examples
<a href="#examples"></a>

```bash
atf_comp 'acr.%'                     # run every acr comptest
atf_comp acr.BadInsert               # run one comptest
atf_comp acr.BadInsert -v            # print the log as the test runs
atf_comp acr.BadInsert -capture      # rewrite the reference from this run
atf_comp -mode:print acr.BadInsert   # print the reference file, without running
atf_comp -mode:printinput 'acr.%'    # print only the input lines the tests write
atf_comp acr.BadInsert -e            # edit the atfdb.comptest row
atf_comp acr.BadInsert -ee           # open the test function in the editor
atf_comp acr.BadInsert -mode:mdbg    # run one test under the debugger
atf_comp -mode:memcheck -cfg:memcheck -cijob:memcheck-2 'acr.%'  # memcheck one shard
acr comptest:amc.%                   # list the amc comptests
```

A passing run prints a progress line and a pair of lines per test, a separator
after each test, and a summary.  atf_x2 prints the same progress line and
separator:

```
test 1/1 (100%), elapsed:00:00:00
atf_comp.begin  comptest:acr.BadInsert
atf_comp.end  comptest:acr.BadInsert  success:Y  nlines:7  duration:0.0243471
--------------------------------------------------------------------------------

report.atf_comp  nrun:1  npass:1  nerr:0  nskip:0  nunrun:0
```

### Caveats
<a href="#caveats"></a>

- A captured reference cannot validate a change in behavior.  `-capture`
  records whatever the binary does now, so a run afterwards compares the change
  with itself and passes.  Read the diff that `-capture` prints, and ask of
  every changed line whether you meant it.
- `-mode:print` does not run the test.  Its output matches the reference by
  construction, so it is no evidence that a test passes.
- The command a test runs is in `cpp/atf_comp/<ns>.cpp`.  The reference opens
  with a `# start` line that looks like the script, but editing it changes only
  what the test expects.
- A new `atfdb.comptest` row runs only after `amc` and a rebuild of
  `atf_comp`.  A comptest with no reference file fails with
  `atf_comp.noref` until you capture one.
- A regex names the tests you thought of.  After a change that alters what many
  tests print, such as a new field in a ctype whose rows many references hold, run
  `atf_ci -citest:'atf_comp_0|atf_comp_1|atf_comp_2|atf_comp_3'`, which is what the
  `comp-0`, `comp-1`, `comp-2` and `comp-3` jobs run.
- Masking reaches ssim tuples only.  No table can mask a column of a
  human-readable table, so add `-ssim` to the command where the tool has it.
- The run stops after three failures by default, prints an `atf_comp.unrun`
  line for each test it left out, and exits nonzero.  Raise `-maxerr` to run
  them all.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

The directory `atf_comp` reads its filter tables from: `atfdb.tfilt`,
`atfdb.unstableattr`, `atfdb.unstableline`, `atfdb.sortline` and
`atfdb.testenv`.  The comptests themselves are compiled into the binary and do
not come from here.

#### -comptest -- Select comptest (SQL regex)
<a href="#-comptest"></a>

Selects the comptests to run by name, as an SQL regex such as `'acr.%'`.  The
default `%` selects all of them, and a pattern that matches nothing fails with
`atf_comp.nomatch`.

#### -cijob -- Run only the comptests that the matched cijobs run
<a href="#-cijob"></a>

Narrows the run to the comptests one CI job runs, as a regex over cijob names
such as `comp-0` or `memcheck-0`.  A memcheck run matches it against each test's
`memcheck` column, and every other mode against its `cijob` column.  CI splits
the comptests into jobs this way.  A test tagged `none` runs under no pattern,
the default `%` included, and `-cijob:none`, written out, runs it by hand.  The
tests that ask a live model, `llrule.Cpp` and `llrule.Writing`, are tagged `none`.

#### -impl -- Runs by impl (SQL regex): cpp runs C++ alone, % adds every impl
<a href="#-impl"></a>

#### -mode -- Test mode
<a href="#-mode"></a>

Picks what `atf_comp` does with the selected tests.  `run` runs them and
compares each log with its reference, and `capture` writes the log over the
reference instead.  `memcheck` runs them under valgrind memcheck, and
`valgrind` runs each test's first process under plain valgrind with timeouts
scaled by 50.  `print` prints the reference files, and `printinput` prints only
the lines the tests wrote to their processes.  `edit` and `editsource` open the
test's row or its function in the editor.  `mdbg` runs one test in the debugger,
stopped at its function, and `mdbgall` runs it without stopping.  `del` deletes
the selected `atfdb.comptest` rows and the rows that depend on them.

#### -capture -- Alias for -mode:capture
<a href="#-capture"></a>

Runs the tests and writes each log to its reference file, printing the diff
against the old reference first.  `atf_comp` adds a new reference file to git, and
`update-gitfile` runs at the end.  Use it after a change to what a test says,
and read the diff before you commit it.

#### -ee -- Alias for -mode:editsource
<a href="#-ee"></a>

Opens the functions of the selected comptests in the editor, through `src_ed
-e`.

#### -e -- Alias for -mode:edit
<a href="#-e"></a>

Opens the selected `atfdb.comptest` rows in the editor, through `acr -t -e`, so
the related rows such as a test's `atfdb.tfilt` come along.

#### -cfg -- Configuration (determines bindir)
<a href="#-cfg"></a>

Picks the build under test, so `$bindir` becomes `build/<cfg>`.  Timeouts are
scaled by four under `debug` and `coverage`.  Under `coverage`, `-cijob` matches
each test's `coverage` field in place of its `cijob`, so `-cijob:coverage-2`
picks the tests of one coverage job, and a test marked `coverage:none` never
runs.  Pass `-cfg:memcheck` with
`-mode:memcheck` so valgrind can see leaks inside amc pools; the debugger modes
switch to `debug` on their own.

#### -bindir -- Directory of the programs under test; empty takes build/<cfg>
<a href="#-bindir"></a>

#### -maxerr -- Exit after this many errors
<a href="#-maxerr"></a>

Stops the run once this many tests have failed.  A stop that leaves selected
tests unrun prints an `atf_comp.unrun` line naming each, then `atf_comp.maxerr`
with their count, counts them as `nunrun` in the report and exits nonzero, so
a partial run never reads as a pass.  The default of three suits a quick check;
a run meant to list every failure wants a large value.

```
atf_comp.unrun  comptest:atf_comp.SubjectNext
atf_comp.maxerr  nerr:1  maxerr:1  nunrun:1  comment:"the run stopped early and checked none of the atf_comp.unrun tests; raise -maxerr to run them"
report.atf_comp  nrun:1  npass:0  nerr:1  nskip:0  nunrun:1
```

#### -keeptemp -- Keep the tempdir of a passing test
<a href="#-keeptemp"></a>

Keeps `temp/atf_comp/<name>` of a test that passes or skips itself, which the
run deletes otherwise.  Use it to read what a passing test left, such as a
cluster's storage.

```bash
atf_comp acr.BadInsert -keeptemp     # run, and keep temp/atf_comp/acr.BadInsert
```

#### -keepfail -- Evidence dirs of failed runs kept in temp/atf_comp.fail
<a href="#-keepfail"></a>

The number of evidence directories `temp/atf_comp.fail` keeps.  At its end, the
run deletes the oldest beyond this count, and it keeps every directory it wrote
itself, however many failed.
