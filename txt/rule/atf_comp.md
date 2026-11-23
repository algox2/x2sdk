## atf_comp: Rules
<a href="#atf_comp-rules"></a>

atf_comp runs the component tests: each comptest is a C++ function, compiled
into atf_comp, that starts processes, reads what they print and compares the log
with a golden file under `test/atf_comp/`.  Its rules are `dev.llrule` rows
(`llrule atf_comp`) and the comments of `cpp/atf_comp/proc.cpp` and
`cpp/atf_comp/atf_comp.cpp`.  The usage is in
[/txt/exe/atf_comp/README.md](/txt/exe/atf_comp/README.md).  What follows is the
design that the source does not state.

### Decisions
<a href="#decisions"></a>

**A fixed locale.**  Consider a golden that lists the files `ls` prints.
`alice@laptop-ws.conf` sorts before `alice@laptop.conf` bytewise, because `-` is
below `.`, and the CI runners, which set no locale, print that order.  A shell
with `LC_ALL=en_US.UTF-8` ignores the punctuation and prints the other, so the
golden matched on CI and failed on a developer's machine.  atf_comp sets
`LC_ALL=C` through `atfdb.testenv`, and every process a test starts inherits
it.

**A comptest's logic is C++.**  Consider the test that pinned gcache's
precompiled header: one `bash -c` string of twelve hundred characters, with a
shell function reading the tool's report through `grep -o | sed`, `test -s` for
every file and `find | wc -l | tr` for a count.  Every quote was escaped twice,
no line had room for a comment, `wc` printed differently on macOS, and
the function index saw one function with one call in it.  A shell pipeline inside a C++
string is a second language embedded in the first.  So each step of a driver is
one C++ line: a place a debugger stops, a line `src_ed` indexes, and a line
the golden shows as the test issued it.  `gcache.Pch` and `apm.SdkServerSource`
show the result.  The imperfection is the harness surface: each shell construct
needs a harness call to replace it (`CheckMatch` for `| grep | sort -u`,
`ProcWrite` for `echo | tool`, `SetEnv` for `env A=B`).

**A script runs from the tempdir and reaches the checkout through `$topdir`.**
A script that started a tool with `( cd $OLDPWD && exec $bindir/<tool> )`
failed with exit 126 on a Mac and passed on Linux.  The bash that ScriptStart
starts is a second shell, and macOS's `/bin/bash` 3.2 begins with `OLDPWD`
empty, so the `cd` landed in `$HOME`.  `$topdir` is the checkout's absolute
path, which atf_comp substitutes before the shell sees the line.

**The golden's order is the driver's read order.**  `ProcRead` drains one
process's pipe and reads no other meanwhile, so a line the driver never waits
for lands wherever the next read of that process falls.  Two lines of one
process that a race reorders, such as a child's exit collected on SIGCHLD
against an event the next command triggers, then land in either order.  The
driver therefore reads each lifecycle line at the step that causes it, and the
golden pins every line to its step.

**The harness holds a test's socket.**  OpenBSD netcat 1.226 waits out its
`timeout` while the server holds the connection open, whatever its stdin does
and with `-q 0`, `-N` or both.  A stanza built on it paid its whole bound however
early its conversation ended, four times over under coverage.  `TcpStart`
returns the harness's own connection, and `ProcWait` ends it when the test is
done.  An abortive close loses data: a socket closed with the server's greeting
unread is reset, the kernel drops every byte not yet sent, and a 2MB write
reached the server as 128KB.  So `ProcWait` half-closes, discards what the test
did not read, and then closes.

**A read waits for an event, and a window is the assertion.**  The reply to a
ping says the server read what came before it; a marker sent after a burst says
the burst was judged.  A stanza that proves an absence measures a window: it
sleeps two ack-waits past the last delivery allowed, then reads to the reply of
one more ping, which brings in anything the window let through.  Shortening such
a window makes the claim easier to satisfy while the golden still passes.  The
server's own clock sets the window where it can: a 300 ms ack-wait makes a
redelivery test a second long.  `Sleep` scales by four under coverage and
memcheck; a pace kept against the server's clock (a keepalive every 100 ms
against a 300 ms ack-wait) does not, since scaled it would be 400 ms and the
server would redeliver first.

**A listing is pinned once the state stands.**  Masking (`atfdb.unstableattr`,
`MaskAttr`) covers a value that moves inside a row.  A row that appears on some
runs and not on others is a listing taken while its state was forming: a
server's readiness line does not promise every table is final.  The test waits
until two readings a second apart agree before it takes the listing.

**A server comptest runs a theme as parts.**  Starting a server cluster costs
about a second in release and four under coverage, so a test that checks one
listing spends almost all of its run on the start.  The checks of one theme
share one cluster, each a part after `atf_comp::Part(name)`.  The cost is
coupling: the cluster keeps what the earlier parts did, and a golden that
depends on it breaks when an earlier part changes.  So a part works on objects
it creates, a whole-cluster listing runs first, a wait pattern names its
subject, and the filter masks the counters earlier parts advance.  A check that
changes what the whole cluster is stays a test of its own.

**The tail of a CI log shows each failure.**  A CI job runs hundreds of tests,
and a mismatch prints its diff thousands of lines above the end of the log.  The
summary carries each mismatch diff under its `atf_comp.fail` line, bounded to
forty lines, and the whole diff stays in the run's evidence directory.  The diff
is uncolored, because escape codes make a log file and a fetched job log harder
to read.

**A failed run's evidence outlives the next run.**  A helper saw a server
comptest fail once, reran it to read why, and found nothing: the rerun emptied
the tempdir, and it deleted the mismatch file the first run had written.  A
failure seen once is the one that most needs its record.  So a failed run
copies its log, its whole diff and the `.log` files of its tempdir to
`temp/atf_comp.fail/<time>.<run>/`, which no run empties, and its fail line
names the directory.  The copy takes the logs and leaves the data: the
`.log` files of 1300 tempdirs come to under a megabyte, while their data comes
to gigabytes.  The imperfection is output a test redirects to a file of another
name, such as `> $tempdir/wait.out`, which the copy misses; a test whose output
should outlive a failure writes it to a file ending in `.log`.  The run keeps
the newest 20 directories and every one it wrote itself, so a flaky test that
fails all night pushes out older evidence.

**A passing run leaves no tempdir.**  A full sweep left 1300 tempdirs and 8 GB
in one worktree, none of which anyone reads after a pass.  The run deletes a
tempdir when its test passes, and `-keeptemp` keeps it for a reader who wants
it.  A failed test's tempdir stays until the test runs again.

**A partial run says what it left out.**  `-maxerr` ends a sweep after a few
failures, and a report that counts only the tests it ran reads as a verdict on
all of them: `-maxerr:0` stops after one passing test.  The run
prints an `atf_comp.unrun` line for each test it left out, counts them in
the report and exits nonzero.

**Every command ends within the test's timeout.**  A process the driver reads
is killed at the timeout by the read that waits on it.  A command run out of the
log, through `SysEval` or `SysCmd`, has no reader: a test that built and ran a
chat example that way would hold atf_comp until the CI job was killed if the
chat hung.  `BoundCmd` wraps such a command in `timeout` with what is left of
the test's budget, and `EvalUnlogged` uses it for every command.

**An impl reruns a comptest against the same golden.**  An impl is a row of
`atfdb.impl`, the programs of one language; impl `cpp` is the C++ programs, and
every other impl's programs stand in for C++ targets (`atfdb.impltarget`).  The
golden holds the C++ run, which `-capture` writes, and an `atfdb.implcomptest`
row says that an impl passes the comptest.  A run binds a variable per target to
`$bindir/<target>` or to the impl's program, and a target the impl lacks stays
unbound, so a command that names it fails where the C++ program would pass for
the impl.  The check, the build and the program a run names for a target are
lib_impl's, which atf_x2 links too, so both runners check, build and name the
same programs.  The clients of the other languages are impls.

### Direction
<a href="#direction"></a>

A `bash -c` string holding several commands joined by `;`, `&&` or `|`, a
harness call whose string wraps over several lines, and an unbounded `SysEval`
are the forms the rules retire.  Many drivers still hold them (doc, src_ed,
abt_md, acr, ams_bridge, proc, acr_dm, apm), and a change converts the
ones on the lines it touches.
