## Build and Test
<a href="#build-and-test"></a>

How to build the project and run the test suites.  All commands are run from
the top of the repo, with `bin/` on `PATH`.

`abt` replaces make and cmake.  It reads the same ssim database everything else
reads, so it already knows which sources belong to which target and what each
target links; a build is therefore selected with one regex over target names
rather than described in a makefile.

| Tool            | Purpose |
| --------------- | ------- |
| `abt`           | Build the targets a regex matches; installs into `bin/`. |
| `ai`            | Bootstrap: build `abt` if missing, then `abt %`. |
| `abt_ts`        | The same for the TypeScript packages under `ts/`. |
| `atf_unit`      | Unit-test runner. |
| `atf_amc`       | Code-generator unit tests. |
| `atf_comp`      | Component tests: run a scripted process, diff its output against a stored reference. |
| `atf_ci`        | CI driver — runs a whole `cijob` made of unit, comp, memcheck and coverage steps. |
| `bin/normalize` | `atf_ci -cijob:normalize`, the pre-merge gate. |

### Build commands
<a href="#build-commands"></a>

```bash
ai                           # bootstrap + build everything
abt %                        # build every target
abt '(x|y|z)'                # build several targets
abt <target> -install        # build one target and install it into bin/
abt -cfg:debug -install %    # a different configuration
make clean                   # rm build/ and temp/, forcing a full rebuild via ai
```

Use `ai` rather than `abt` after pulling or rebasing onto work that changed the
build tools themselves.  A tool cannot bootstrap a feature it predates, and
[/txt/rule/openacr.md](/txt/rule/openacr.md) explains what that looks like when
it happens.

### TypeScript
<a href="#typescript"></a>

```bash
abt_ts -install             # pnpm install in each package
abt_ts -normalize           # implies -install, then typecheck
abt_ts -build               # implies -normalize, then the bundle build
abt_ts -clean               # drop node_modules and the pnpm caches
```

A fresh checkout has no `ts/*/node_modules`, and that is a missing build rather
than a broken environment, exactly as an unbuilt `bin/` symlink is.  `ts/gen`
holds the TypeScript `amc` emits.  Prettier settings are single quotes, 120
columns, two-space indent, no semicolons, es5 trailing commas.

### External build-time dependencies
<a href="#external-build-time-dependencies"></a>

- **mariadb** / **libmariadbd** — for `acr_my`, `ssim2mysql`, `mysql2ssim`.
- **libssl** / **libcrypto** — SHA1, TLS.
- **libcurl** — HTTP client.
- **liblz4** — compression.
- **cppcheck**, **valgrind** — static analysis and memory check, used by CI.

### Tests
<a href="#tests"></a>

```bash
# C++ unit tests
atf_unit
atf_amc                                  # amc code-generator unit tests

# Component tests
acr comptest:<ns>.%                      # list comptests for namespace
atf_comp <ns>.<name>                     # run one
atf_comp <ns>.<name> -capture            # re-record reference (test/atf_comp/<name>)
atf_comp -mode:printinput <ns>.<name>    # print test input lines
acr_ed -create -key:comptest:<ns>.<name> # create a comptest and its stub function

# CI jobs
atf_ci -cijob:'comp-0|comp-1|comp-2|comp-3'  # component and unit tests, all four shares
atf_ci -cijob:'memcheck%'                # valgrind memcheck, all three shards
atf_ci -cijob:cov%                       # coverage, both halves and the merge;
                                         # with -capture, updates data/dev/tgtcov.ssim
bin/normalize                            # main CI gate
```

A comptest command line runs from the root of the checkout, so every path in it
is written relative to that root: `$bindir/doc test/doc/sample.md -in:data`.
A command line that changes into `$tempdir` reaches the checkout through
`$topdir`, its absolute path, as in `cd $tempdir && $topdir/$bindir/apm
-in:$topdir/data`.  The golden records the variable, so it reads the same on
every machine.  A capture is still worth checking for a tool that prints an
absolute path: `grep /home/ test/atf_comp/<name>` should find nothing.

A component test is a stored conversation: the runner starts a process with a
scripted command line, captures everything it writes, and diffs that against
`test/atf_comp/<name>`.  So the reference file is the assertion, and
recapturing it is how a test stops testing.  The rules for reading a comptest
diff, and for what to do about a value that legitimately varies between runs,
are in [/txt/rule/openacr.md](/txt/rule/openacr.md).
