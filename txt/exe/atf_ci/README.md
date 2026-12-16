## atf_ci - Normalization tests (see citest table)
<a href="#atf_ci"></a>
`atf_ci` runs the checks that CI runs, one citest after another.  A citest is a
step compiled into `atf_ci`: it may regenerate files and require that nothing
changed, run a whole test suite such as `atf_comp`, or exercise a tool in a
sandbox.  Each citest belongs to a cijob, and a CI job is one `atf_ci` run over
one cijob.

### Syntax
<a href="#syntax"></a>
```usage
atf_ci: Normalization tests (see citest table)
Usage: atf_ci [[-citest:]<regx>] [options]
    OPTION        TYPE    DFLT         COMMENT
    -in           string  "data"       Input directory or filename, - for stdin
    [citest]      regx    "%"          Regx of tests to run
    -maxerr       int     0            Exit after this many errors
    -cijob        regx    "%"
    -capture                           Capture the output of the test
    -check_clean          Y            Check for modifications after each test
    -invdir       string  "run/x2inv"  inventory layer read after -in; skipped when it names nothing
    -reap                              (action) Kill what an earlier job left on this CI runner, and unlink its shm
    -dry_run                           (with -reap) List what would be reaped, and kill nothing
    -verbose      flag                 Verbosity level (0..255); alias -v; cumulative
    -debug        flag                 Debug level (0..255); alias -d; cumulative
    -trace        string  ""           Trace expression: log categories to enable, as category[:filter],...
    -help                              Print help and exit; alias -h
    -version                           Print version and exit
    -signature                         Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

#### Where the citests live
<a href="#where-the-citests-live"></a>

Each citest is a row of `atfdb.citest`, and there are ~85 of them.  The row
names the cijob the test belongs to, whether it runs in a sandbox, its timeout
in seconds, and whether a failure ends the run (`failfast`).  The cijobs are
the rows of `atfdb.cijob`: `normalize` is the fast pre-merge gate, `comp-0` to `comp-4` run
the unit and component tests, and the `memcheck` shards run the comptests under
valgrind.  `coverage-0` to `coverage-3` run the suites under gcov on
four hosts, and `covfinal` merges their line counts; they run on master after the merge,
since they rerun suites the merge request already ran.  On a CI env, the perf jobs run the
benchmark gate against the env's baselines, apart from the deploy jobs, which run the functional
env tests.  The CI envs share their servers with each other and with dev containers, so a perf
verdict reads their load: one build's median p99 moved 2.7x between two deploys.  The perf jobs
therefore run on master only, after the merge, and a regression shows one merge late.  The test's function is `citest_<name>`, in
the file under `cpp/atf_ci/` named after its cijob.  `acr_ed -create -key:citest:<name>`
adds a row to the `normalize` job and stubs out the function.

#### Scanning third-party dependencies
<a href="#scanning-third-party-dependencies"></a>

The `secscan` cijob matches the dependencies of the tree against public
advisory databases, so an advisory published against a release the tree
already uses fails the job with no change to the code.  It also scans the
tracked files for secrets.  Run it with `bin/normalize secscan`.  The
`secscan` job of a merge request's pipeline runs it too.  It holds
three citests:

| citest          | what it checks |
| --------------- | -------------- |
| `osv_lockfile`  | every tracked lockfile and pom, with `osv-scanner` |
| `nvd_vendorlib` | every `dev.vendorlib` row, against the NVD |
| `gitleaks`      | every tracked file, for secrets, with `gitleaks` |

A library vendored as source, such as SQLite under `extern/`, is a row of
`dev.vendorlib` that gives its release and its CPE name.  Update the row in
the same change that updates the library.

Each advisory is printed with its severity band, a row of `dev.vulnsev` picked
by its CVSS base score, and an advisory with no score falls in the `unscored`
band.  An advisory fails the scan when its band is marked `fail:Y`, and
`acr dev.vulnsev` shows which bands are.  A scan that cannot run fails
whatever the bands say.  Mark the critical and high bands `fail:Y` to fail on
a score of 7.0 and up:

```bash
printf '%s\n' 'dev.vulnsev  vulnsev:critical  fail:Y' 'dev.vulnsev  vulnsev:high  fail:Y' | acr -merge -write
```

Accept an advisory after review with a row of `dev.vulnaccept`.  Its key is
the advisory id, its comment is the rationale, and its `until` date is when
the advisory fails the scan again:

```bash
echo 'dev.vulnaccept  vulnaccept:GHSA-xxxx-xxxx-xxxx  until:"2027-04-15 00:00:00"  comment:"why it does not apply"' | acr -insert -check -write
```

Each run writes the answers it judged under `temp/secscan`.  Install the
scanner with `ainst osv_scanner -install`.

#### Scanning for secrets
<a href="#scanning-for-secrets"></a>

The `gitleaks` citest scans the tracked files for secrets: tokens,
private keys and passwords that the rules of `gitleaks` recognize.  It scans
the whole tree on disk and reports only the files that `dev.gitfile` lists.  A
file that git ignores, such as a worktree under `wt/`, is scanned and dropped.
Each finding prints an `atf_ci.gitleaks` line with the path, the line, the
rule and the rule's description, and the report lands in `temp/gitleaks`.

`.gitleaks.toml` at the root of the tree allows the content that the tree
holds on purpose, such as generated code and the fake credentials of the
component tests.  A developer's own `gitleaks git` run reads the same file.
Remove a real secret from the commit and revoke it, since the server
already holds any commit that was pushed.  Allow a false positive in
`.gitleaks.toml`.  Install the scanner with `ainst gitleaks -install`.

#### Running the citests
<a href="#running-the-citests"></a>

`atf_ci` runs, in table order, each citest whose name matches `-citest` and
whose cijob matches `-cijob`.  A lock file, `lock/atf_ci`, keeps two runs in one
checkout from overlapping.  Each citest prints an `atf_ci.begin` line and an
`atf_ci.citest` line with its runtime and verdict, and the run ends with a
`report.atf_ci` line.  The exit code is nonzero when any citest failed.

Before a citest runs, atf_ci builds and installs with abt the targets that the
`atfdb.citestdep` rows of that citest name: the tools the citest runs, so a
citest runs the tools of this tree.  A failed build fails the citest with an
`atf_ci.citestdep_build` line, and its step does not run.  The citest's timeout
does not count the build.

With `-check_clean`, which is on by default, the run refuses to start in a tree
with modified files.  After each citest it lists the files that test modified,
as `atf_ci.modified_files`, and fails the test.  This is how the `normalize`
job works: its citests regenerate files, formatting and generated code in
place, and a citest that changes anything tells you the committed tree was not
normalized.  Read the diff, commit the change if it is right, and run again.

A citest marked `sandbox:Y` runs in the `atf_ci` sandbox, `temp/sandbox/atf_ci`.  The
first such test in a run resets the sandbox, the later
ones clean it, and the clean check skips them.  A citest marked `gcov:Y` writes
its gcov data to `temp/cov/<citest>.d`.

A citest that runs past its timeout ends the whole run with an
`atf_ci.timeout` line naming it and exit code 124.  The citests after it never
ran, so the run says nothing about them.

#### Where a tracked file may live
<a href="#where-a-tracked-file-may-live"></a>

`dev.gitpath` lists the places a tracked file may live, one pattern per row:
`cpp/%.cpp`, `include/%.h`, `bin/%`, `extern/%`.  The `gitfile` citest
regenerates `dev.gitfile` from git and fails on a file that no pattern
matches, printing `atf_ci.stray_file`.  Put a new kind of file where an
existing pattern allows it, or insert a row for its new place:

```bash
echo 'dev.gitpath  gitpath:python/%.py  comment:"Python programs"' | acr -insert -write
```

A row marked `deny:Y` refuses the files its pattern matches, whatever else matches
them, and the citest names the deny in its comment.  `test/%.sh` is one, so a file
under `test/` whose name ends in `.sh` is refused.  A test is C++ built into a runner
such as `atf_comp` or `atf_amc`.  The pattern matches by name, so a script with no
`.sh` suffix, such as `test/wt-hook`, passes the citest.

A tracked `.cpp` or `.c` file under `cpp/` also needs a `dev.targsrc` row, the
target that compiles it; the citest prints `atf_ci.uncompiled_file` for one
without, since no target links its functions.

#### Ssim files outside data
<a href="#ssim-files-outside-data"></a>

A test fixture such as an `amc` test case holds the rows of several tables in one
file under `test/`.  Register it in `dev.tuplefile`, and the `tuplefile` citest
keeps it in step with the schema:

```bash
echo 'dev.tuplefile  gitfile:test/amc/bootstrap.ssim' | acr -insert -write
```

The citest rewrites each row in the field order of its ctype, and leaves out an
attribute that names no field, with an `atf_ci.tuplefile_dropattr` line naming it.
A row of a table or message that the schema no longer has drops out, with an
`atf_ci.tuplefile_drop` line.  A line of loose words, or a row whose tag is
misspelled, reads as a row of a table the schema lacks, so it drops the same way.
Blank and comment lines stay, a row keeps a comment that ends it, and the rows keep
their order.  A line with an unterminated quote does not read as a tuple: it stays
as written and fails the citest with `atf_ci.tuplefile_badline`.  Leave a
file unregistered when its rows are meant to stay as written: a deliberately
malformed line, or a table that only the fixture declares.

`bin/normalize` is `ai` followed by `atf_ci -maxerr:1000 -cijob:normalize`, and
it takes a cijob name as its argument.

#### Reaping a CI runner
<a href="#reaping-a-ci-runner"></a>

`atf_ci -reap` returns a CI runner to a known state before a job runs.  The
`pre_get_sources_script` hook of `.gitlab-ci.yml` runs it on every job, from the
checkout the previous job left, before git cleans that checkout.  A runner with
no built checkout yet has no atf_ci to run, and there the hook prints
`atf_ci.reap_nocheckout` instead.

A runner hands each job the machine the last job used: the checkout, the
ports, `/dev/shm` and the process table.  A cancel ends a job's process group
with the job, so a leftover is a process that left the group on its own.  An
`abt` that holds its lock, a test server that holds its port, or a shm
segment whose writer is gone then fails the next job with an error that names
the code under test.

The reap ends every process of the CI user that belongs to no live job.  Walking
up from a process, the first of three things decides:

- The reap's own ancestry: the current job started the process, and it stays.
- A process of another user, other than PID 1: a live supervisor such as root's
  `sshd` holds the process, and it stays.
- PID 1: the process was reparented to init, and it goes.

The gitlab-runner daemon on the ancestry is kept, and it does not count as
ancestry.  On macOS, launchd's agents under `/System`, `/usr/libexec` and
`/usr/sbin` are passed over.  A leftover gets `SIGTERM` and, ten seconds later,
`SIGKILL`, and one that outlives both fails the job.  The reap then unlinks every
`/dev/shm` entry the user owns, and on a Mac the user's entries on `/Volumes/shm`
when that disk records owners.  `/tmp` stays, because `/tmp/gcache` is shared by
every runner container on the host.  The rule holds only on a runner that runs
one job at a time (`limit = 1`, `concurrent = 1`), since a peer job's tree also
roots at PID 1.

```ssim
atf_ci.reap_leftover  pid:2087  job:82664  dry:N  cmd:"bin/atf_comp -cijob:comp-1"
atf_ci.reap_kill      pid:2087  sig:KILL  comment:"did not exit on SIGTERM"
atf_ci.reap_done      job:82668  n_term:4  n_kill:1  n_shm:12  n_survivor:0  dry:N
```

`job:` on a leftover names the job whose environment the process carries.
Outside a CI job the reap prints `atf_ci.reap_skip` and stops, and `-dry_run`
lists what it would reap anywhere.  `atf_ci.reap_badproc` says the process table
describes some other process, as a new pid namespace without its own procfs
reads, and the reap refuses.

### Examples
<a href="#examples"></a>

```bash
bin/normalize                        # build, then run the normalize job and report every failure
bin/normalize comp-1                  # the same for the comp-1 job
atf_ci -citest:'atf_comp_0|atf_comp_1|atf_comp_2|atf_comp_3' # run the comptests the way the comp jobs do
atf_ci amc                           # run one citest: regenerate code with amc and check the tree
atf_ci -cijob:normalize -maxerr:100  # run the normalize job without stopping at the first failure
acr atfdb.citest.cijob:comp-1 -field citest  # list the citests of the comp-1 job
acr citest:amc                       # show one citest's row
```

### Caveats
<a href="#caveats"></a>

- The `normalize` citests always write their results into the tree, with or
  without `-capture`.  Run them in a clean tree, and read what they changed.
- A dirty tree stops the run before it starts, with `atf_ci.dirty_tree`.
  Commit the work first, or pass `-check_clean:N` when you only want the
  test's verdict.
- The run stops at the first failure by default.  `bin/normalize` passes
  `-maxerr:1000` so a single run reports them all.
- A timeout ends the run and leaves every later citest unrun, so exit code 124
  is an incomplete verdict.
- `atf_ci -citest:'atf_comp_0|atf_comp_1|atf_comp_2|atf_comp_3'` is the component-test gate:
  the four shares together run every comptest.  An `atf_comp` run with a pattern tests
  only what the pattern names.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

The directory `atf_ci` loads its ssim tables from, such as `dev.gitfile`,
`dev.targsrc` and `dmmeta.ssimfile`, which some citests check against the tree.
The default is `data`.

#### -citest -- Regx of tests to run
<a href="#-citest"></a>

Selects citests by name, as an SQL regex, and combines with `-cijob`.  A
pattern that matches nothing fails with `atf_ci.nomatch` and prints the list of
citests.

#### -maxerr -- Exit after this many errors
<a href="#-maxerr"></a>

The number of failed citests the run tolerates before it stops.  The default of
zero stops at the first failure; a `failfast` citest stops the run whatever
this value is.

#### -cijob -- 
<a href="#-cijob"></a>

Selects citests by their cijob, as an SQL regex such as `normalize` or
`'memcheck%'`.  This is how a CI job names its share of the citests, and it
combines with `-citest`.

#### -capture -- Capture the output of the test
<a href="#-capture"></a>

Passes `-capture` to the suites a citest runs, so `atf_unit` and `atf_comp`
rewrite their reference files.  Under the `covfinal` job, `atf_cov` then
updates `dev.tgtcov` and skips its check.  The `normalize` citests capture with
or without this flag.

#### -check_clean -- Check for modifications after each test
<a href="#-check_clean"></a>

Refuses to start in a tree with modified files, and fails a citest that
modifies any.  Pass `-check_clean:N` to run a citest in a tree with work in
progress; its verdict then covers only its own step.

#### -invdir -- inventory layer read after -in; skipped when it names nothing
<a href="#-invdir"></a>

A second directory of ssim tables, loaded after `-in`, for the citests that
check the files generated from an inventory.  A path that does not exist is
skipped, so a tree without an inventory runs as usual.

#### -reap -- (action) Kill what an earlier job left on this CI runner, and unlink its shm
<a href="#-reap"></a>

#### -dry_run -- (with -reap) List what would be reaped, and kill nothing
<a href="#-dry_run"></a>
