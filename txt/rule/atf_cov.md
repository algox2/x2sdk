## atf_cov: Rules
<a href="#atf_cov-rules"></a>

`atf_cov` measures line coverage from the profile data a GCC-instrumented binary
writes, and guards each target's coverage against the floor recorded in
`dev.tgtcov`.  Its rules are `dev.llrule` rows (`llrule atf_cov`) and the
comments of `cpp/atf_cov/atf_cov.cpp`.  The usage is in
[/txt/exe/atf_cov/README.md](/txt/exe/atf_cov/README.md).

### A run that lost data is judged whole
<a href="#a-run-that-lost-data-is-judged-whole"></a>

A coverage figure comes from two files the run has to find: the program graph
beside each object and the profile data the binary wrote when it exited.  When
some of them go missing, the arithmetic still works, and the result is an
accurate figure for a smaller program.  The tests whose data went missing also
exercise the rest of the tree, so every target the run did reach reads low too.
Judged target by target, such a run prints dozens of floor breaches, and each one
names a target of the branch under test.  So `-check` fails once with
`atf_cov.coverage_lost` and compares no target, and `-capture` refuses on the
same test.  The cost is a rerun of the job, and a target with a floor of zero may
produce no data.

### Code only a kill test reaches scores zero
<a href="#code-only-a-kill-test-reaches-scores-zero"></a>

An instrumented binary keeps its counters in memory and writes them as it exits,
and `SIGKILL` gives it no exit.  Recovery code for a process that dies without
warning is driven only by a test that kills the process, and that test adds
nothing to the measurement.  A floor far below its neighbors is then a fact about
how the code is reached.  A test that lets the process exit cleanly raises the
floor, but it exercises the ordinary shutdown path, which is a different test.

### The stamp and the verdict stream
<a href="#the-stamp-and-the-verdict-stream"></a>

Without the stamp (`atf_cov.stamp`), covfinal could read a stale `temp/cov`.
Verdicts go to stderr (`atf_cov.stderr`) because a CI job keeps its log and may
lose the logfile.
