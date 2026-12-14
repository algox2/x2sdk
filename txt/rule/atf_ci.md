## atf_ci: Rules
<a href="#atf_ci-rules"></a>

atf_ci runs the citests of a cijob, and with `-reap` it clears a CI runner of
what an earlier job left running.  Its rules are `dev.llrule` rows (`llrule
atf_ci`) and the comments of its source: `cpp/atf_ci/reap.cpp` holds the reap,
and `cpp/atf_ci/main.cpp` the citest budget.  The usage is in
[/txt/exe/atf_ci/README.md](/txt/exe/atf_ci/README.md).

### The hook runs the reap with no probe
<a href="#the-hook-runs-the-reap-with-no-probe"></a>

A GitLab runner executes every job script and hook under `set -eo pipefail`,
and every amc-built tool exits 1 after `-help`.  A guard that pipes `atf_ci
-help` into `grep` therefore fails on every runner, and a skip behind it skips
the reap on every job while the job log shows nothing.  So the
`pre_get_sources` hook of `.gitlab-ci.yml` runs `bin/atf_ci -reap` whenever the
checkout holds a built atf_ci, and prints `atf_ci.reap_nocheckout` when it does
not.  The reap's exit status is the hook's, so a survivor, or a binary that
predates `-reap`, fails the job.  The comptest `atf_ci.ReapHook` runs the hook's
own lines under those shell options.

### The log shows each line when it is written
<a href="#the-log-shows-each-line-when-it-is-written"></a>

A citest and the tools it runs write to the same output as atf_ci, and
`bin/normalize` pipes it through `bin/hilite`, which flushes every line.  So the
time a CI runner stamps on a line is the time it was written, and a kill reads
as the budget's distance from the citest's `atf_ci.begin`.  A buffering filter
in that pipe would hold the last few KB until atf_ci exits, and a killed citest
would show its begin and its kill in the same microsecond.

### The reap and the kill
<a href="#the-reap-and-the-kill"></a>

The reap calls every CI-user process rooted at PID 1 a leftover, a peer job's included, so a
runner runs one job at a time (`atf_ci.runner`).  `atf_ci.timeout` names only the citest, so the
tool's own part lines locate a kill (`atf_ci.partline`).
