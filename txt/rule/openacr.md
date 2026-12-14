## openacr: Rules
<a href="#openacr-rules"></a>

openacr generates C++, builds and documents from ssimfiles: `acr` edits the rows,
`amc` writes the code, `abt` builds it, `abt_md` writes the documents and `apm`
packages them.  Its rules are `dev.llrule` rows (`llrule openacr`) and the comments
of its source.  This file keeps the design of the primary language and the
toolchain recipes; search a recipe on the symptom the tool printed:

```bash
grep -n "can't find build/gitinfo.h" txt/rule/openacr.md
grep -n "acr_dm.mergefail\|unrecognized attr" txt/rule/openacr.md
```

### C++ is the primary language
<a href="#c-is-the-primary-language"></a>

A conformance test needs one run that is right by definition.  That run is the
code the system is built from and runs on, which is C++: the schema is in
ssimfiles, `amc` generates C++ from it, and production runs C++ tools.  Every
other language's codec is a projection `amc` writes from the same rows.

So a behavior is built in C++ first, every golden, oracle and reference is a C++
run, and an impl that disagrees with the C++ code is a defect, whichever of the
two is wrong.  A layer that only the impls have takes its reference from the C++
program that does the same job.  When the C++ code is wrong, fix it first; while
it stays as it is, bring the impl to it.

### Reading and editing the database
<a href="#reading-and-editing-the-database"></a>

#### A query joining ssimfile names with `|` selects nothing and exits 0
<a href="#a-query-joining-ssimfile-names-with-selects-nothing-and-exits-0"></a>

One table checks, and the two of them together check nothing:

```bash
acr -check 'dev.target'                  # report.acr_check  records:171  n_err:0
acr -check 'dev.target|dev.targdep'      # report.acr_check  records:0    n_err:0
acr -check '(dev.target|dev.targdep)'    # report.acr_check  records:0    n_err:0
```

A query names one ssimfile, so an alternation must sit inside the namespace or
inside the file name.  An alternation that spans the dot names no table, and
acr reports an empty selection with exit code 0.

| could be                       | discriminant |
| ------------------------------ | ------------ |
| the alternation spans the dot  | run one of the branches alone -- a count where the joined form gave 0 is this case |
| the tables really hold nothing | `acr '<ns>.%' -in:<root>` counts the namespace, and 0 there means the root is empty |

Write the alternation inside a component:

```bash
acr -check 'dev.(target|targdep)'        # report.acr_check  records:692  n_err:0
acr -check '(dev|dmmeta).%'              # two namespaces whole
```

A script that pastes table names into one selection passes on every tree.  Run
one query per namespace and fail the run if any query fails.

#### acr.bad_dflt Default names a key that does not exist
<a href="#acr-bad_dflt-default-names-a-key-that-does-not-exist"></a>

`acr -check` reports a `dmmeta.field` row, not a data row:

```bash
data/dmmeta/field.ssim:<line>: acr.bad_dflt  field:command.atf_comp.cfg  dflt:nosuch-cfg  arg:dev.Cfg  comment:"Default names a key that does not exist"
```

The field is `reftype:Pkey` with an `arg` that names an ssimdb ctype, so its
`dflt` is a foreign key, and it names no row.  Fix the default, or create the
row it names:

```bash
acr cfg:%                                        # what the table actually holds
echo 'dmmeta.field  field:command.atf_comp.cfg  dflt:'"'"'"release"'"'"'' | acr -update -write
```

Read `n_file_mod:1` to know the write landed.  `acr -update -write -check` on a
bad row checks before it writes, so it refuses the write and still echoes the
`acr.update` line, and `n_file_mod:0` is the only sign.

Two defaults do not report even when they name nothing:

- A default that is not a string literal is not a key: `dflt:0` initializes a
  pointer and `dflt:'""'` says the operator must supply the value.
- A target table that loaded zero rows is skipped, because a checkout with no
  dataset layer attached cannot tell a missing key from an absent layer.

Check such a default by handing acr both layers as one stream:

```bash
(acr %; acr % -in:<dataset>) | acr -in:- -check %
```

#### acr -insert drops a misspelled attribute and reports n_err:0
<a href="#acr-insert-drops-a-misspelled-attribute-and-reports-n_err0"></a>

`acr` ignores an attribute name it does not know, so the row lands with that
field at its declared default and the insert reports success:
`report.acr_check  records:13  n_err:0`, then `n_insert:13  n_file_mod:3`.

Typing `atg:bool` for `arg:bool` on a new `dmmeta.field` row produced

```ssim
dmmeta.field  field:report.acr.n_skip  arg:""  reftype:Val  dflt:""  ...
```

which is a field with no type.  `amc` fails on it later and names the generated
artifact, not the typo.

The check validates values, not attribute names, so an unknown attribute fires
no rule.  `n_err:0` on an insert does not show that the row you meant is the
row you got.

Grep the file for the key after any insert that matters, and read the
attributes:

```bash
grep -n 'field:report.acr.n_skip' data/dmmeta/field.ssim
```

Repair with `acr -replace -check -write` and the whole corrected tuple; it
reports `n_update:1`.

#### A data row carrying `'""'` holds two characters, and the program reading it never matches empty
<a href="#a-data-row-carrying-holds-two-characters-and-the-program-reading-it-never-matches-empty"></a>

`dflt:'""'` on a `dmmeta.field` row is a C++ initializer.  In a data row it is a
value, so acr stores the two characters `""` and a test for empty never
matches.

acr's own quoting tells the two apart:

```
jsonattr:""      the empty string
jsonattr:'""'    the two-character string ""
```

`omdb.ommetric` carried the quoted form on all seventeen of its log-parsed rows.
omparse admits a metric to its token index only when `jsonattr` is empty, so
every metric was discarded and the tool exited 0 with a table of dashes.  One
column of dashes among filled neighbors is the discriminant.

Find the shape across the database; outside `dmmeta.field.dflt` it is nearly
always a mistake:

```bash
grep -rn ":'\"\"'" data/ | grep -v '^data/dmmeta/field.ssim'
```

`acr -insert` ignores any tuple whose key exists, whatever its attributes, so
it cannot clear such a value.  It reports `n_ignore:1` and `n_file_mod:0` while
the literal stays.  Repair it with `-replace` and the whole corrected tuple:

```bash
echo 'omdb.ommetric  ommetric:pb_msg  parsenum:2  jsonattr:""  comment:"Pub rate msg/s"' \
  | acr -replace -write      # acr.update ... n_update:1  n_file_mod:1
```

Write `jsonattr:""`, not an omitted attribute, because the field's `dflt` is
`'""'` and the empty string differs from it.  A hand-deleted attribute is
undone by the next rewrite.

#### ssim2mysql.error Incorrect integer value for a u8 fconst column
<a href="#ssim2mysql-error-incorrect-integer-value-for-a-u8-fconst-column"></a>

`normalize_acr_my` fails with a MySQL error that names an enum's symbol:

```
ssim2mysql.error  Incorrect integer value: 'steady' for column `atfdb`.`benchprofile`.`shape` at row 1
```

A `u8` field with a matching `dmmeta.fconst` table is an enum, and `acr` and
`amc` accept the symbol (`shape:steady`) or the number.  `ssim2mysql` copies the
raw ssim text into the `INSERT`, so a `TINYINT` column gets the word `steady`
and a strict-mode server refuses it.

Store the enum as a number in ssim data (`shape:0`, the `fconst` `value:`), and
let each `fconst` row's comment carry the name.  `dflt` follows the same
convention: `algo_lib.RegxOp.op` and `atfdb.Benchprofile.shape` both declare
`dflt:0`.

### The generated tree goes stale in ways that read as success
<a href="#the-generated-tree-goes-stale-in-ways-that-read-as-success"></a>

`amc` runs with no arguments and regenerates globally.  Its query forms --
`amc <ctype>` prints a struct, `amc <func>` prints a function -- only read.

Each failure below has one shape: a generator or an input is older than the
schema, every command exits zero, and the damage surfaces elsewhere.

**A stale `bin/amc` deletes the branch's generated code.**  On a branch that
modifies `amc`, rebuild it with `abt amc -build -install` before running it.
The old binary emits the previous generator's output, and consumers of
`cpp/gen` fail to compile.  Any move across commits that touched `cpp/amc`
stales it the same way; see [Rebasing and regenerating](#rebasing-and-regenerating).

**A stale generator can also fail outright.**  It reports `amc.dangling_pointer`
naming an upstream field, then `amc.no_output`, because it judges the merged
schema by old rules.  Confirm the ssim inputs match upstream with
`git diff origin/master -- data/`, rebuild `amc`, and rerun.

**`amc` reaching `n_filemod:0` does not show the generated tree is current.**
The citests `pbapi_gen`, `fast_gen` and `doc_catalog` regenerate their own files
and fail when the tree differs, and a tree that extends openacr adds generators
of its own.  Drive `amc` to a fixpoint before committing, then check the gates
as a group:

```bash
atf_ci -citest:'pbapi_gen|fast_gen|doc_catalog|apm_check|normalize_acr|checkclean'
```

A citest that reports `atf_ci.modified_files` names a file it regenerated, so
commit that file.  `atf_ci -check_clean` refuses a dirty tree, so commit before
the gate runs.

**A mixed cached build can parse one command schema and execute another.**  The
process reports `algo_lib.signal text:Segmentation fault`, and its backtrace may
end in a generated command destructor or `algo_lib::lpool_FreeMem`.  Compare the
installed program's `-h` output with the fields in `include/gen/command_gen.h`.
A field in the header and absent from help means stale objects, even when `abt`
reports `ood_src:0`.  Rebuild without the cache:

```bash
abt '<target-regx>' -build -install -force -cache:none
```

Matching help output points the diagnosis elsewhere.  Otherwise repeat the
command after the uncached build before you read its runtime code.

**Taking a generated tree from another ref can leave objects built from it.**
After `git checkout origin/master -- cpp/gen include/gen` and an `amc` run that
rewrote those files, `abt` and `ai` can report a clean build and touching the
files still gets a full cache hit, while an object holds the checked-out text.
Check a constant the change moved with
`objdump -dr build/release/cpp.gen.<ns>_gen.o`.  The uncached build above repairs it.

**An edit stales artifacts past `amc` and `update-hdr`, so commit last.**  The
tree builds at every step while a file downstream of the edit is stale:

| the edit                          | regenerated by |
| --------------------------------- | -------------- |
| rename a citest function          | `update-hdr` |
| edit a function's leading comment | `update-hdr` |
| add a `command.<tool>` field      | `abt_md -evalcmd:N` |
| set a `dmmeta.ns` comment         | `update-hdr` (`src_ed -hdr`) |
| add a namespace                   | `gli -label:% -generate` |

- A citest rename or a function comment stales `include/<ns>.h`.
- A `command.<tool>` field stales `txt/exe/<tool>/README.md`,
  `txt/exe/README.md` and `txt/protocol/command/README.md`.
- A `dmmeta.ns` comment stales the `// Target:` line in every `.cpp` of that
  ns, then its header.
- A new namespace stales `data/glidb/label.ssim`.

- The order that converges: make every edit, run `amc`, `update-hdr` and
  `abt_md -evalcmd:N` as a group, commit, then run `bin/normalize`, which runs
  the full `abt_md`, inline commands included.

### A cross-commit A/B disagrees with the same commit built elsewhere
<a href="#a-cross-commit-a-b-disagrees-with-the-same-commit-built-elsewhere"></a>

`abt <exe> -build` builds the executable's whole dependency closure, but `abt`
rebuilds a dependency only when its sources are out of date against the build
directory's timestamps.  A `git checkout` of another commit can set mtimes that
miss that test, so a shared library like `algo_lib` stays as the last build left
it.  An A/B across commits then compares mismatched libraries, and a runtime bug
appears to bisect to a commit whose diff cannot explain it.

- **the same commit behaves differently built here than in another checkout**:
  build the executable's whole dependency closure with
  `abt <exe> -build -install -force`, and compare again.
- **a bisect lands on a commit whose diff cannot explain the behavior**: re-run
  each point with `-force`.  A result that moves is a stale-link artifact, not a
  real bisect.

`-force` relinks every dependency from its own commit's sources, and with
gcache warm it costs seconds.  Build the executable by name (
`abt ams_sendtest -build -install -force`), never a target list that stops at the library you
edited.  Take the baseline from `origin/master`, because the local `master`
trails it after a fetch of other branches only -- check with
`git rev-list --count master..origin/master`.

### Rebasing and regenerating
<a href="#rebasing-and-regenerating"></a>

#### Regenerate before you build, after a rebase
<a href="#regenerate-before-you-build-after-a-rebase"></a>

After a rebase, build the generator before you run it: `abt amc -build -install`,
then `amc`, which reports `n_filemod:0` when the tree was consistent.  The same
holds for any tool whose output you commit: `acr`, `update-hdr`, `abt_md`.

The `bin/amc` you hold is the binary the previous tree built.  When a file of
amc's own source (the `dev.targsrc` rows of target `amc`, generated files apart)
differs from the commit the binary was built from, matches HEAD, and is newer
than the binary, `amc` refuses with `amc.stale_binary` and writes nothing: that
binary would drop the new generator's change from every file it writes, and the
result builds.  A rebase, checkout or pull across an amc change rewrites those
files; rebuild, and run `amc` again.  An uncommitted edit to amc passes the test,
since amc's code may need what amc generates from the edited schema before it
builds; a commit of the edit makes the test read it.  An amc built from edits
runs, also after a commit, reset or amend that leaves the files alone, and in a
sandbox that copies the edited files and `build/` with their times.  `amc` runs without the test when it cannot compare: no git
checkout, an unversioned build, or a build commit that git lacks (a shallow
clone).  The test reads file times to the second, so a rebase in the second the
build ended passes it.

A rebase can leave no amc that both builds and runs: amc's own generated code
conflicted, the recipe below takes upstream's `cpp/gen`, and the branch's
`cpp/amc` uses a field of its own amc schema change that upstream's `amc_gen`
lacks, so `abt amc -build` fails, while the old binary refuses.  Bootstrap from
upstream: build amc at `master@{u}` in a helper worktree and run that binary in
this tree.  It is newer than the branch's amc files, so the test passes, and
it writes `amc_gen` from the merged schema, which holds the branch's fields.
Then build amc here and run it again.  `glmr`'s regeneration after a rebase
runs this bootstrap itself, from a `git archive` of the commit whose generated
files the rebase kept:

```bash
main=$(dirname "$(git rev-parse --path-format=absolute --git-common-dir)")   # wt makes every worktree here
wt amcboot -create -ref:master@{u}
(cd "$main/wt/amcboot" && abt amc -build)
"$main/wt/amcboot/build/release/amc"
abt amc -build -install && amc
```

A range that changed a library amc links (`algo_lib`, `lib_amcdb`, `lib_json`),
or only amc's generated code, passes the test, and the stale binary still rewrites generated output.  `amc`
then reports a nonzero `n_filemod` for files your branch never touched, and the
run looks legitimate.

- The stale binary also rewrites `data/gendb`, so `ssimfile:gendb.msgfield` rows
  return in the old columns, which reads as a schema edit nobody made.
- Symptom 1 is a build error in hand-written code that calls a generated
  accessor the old generator spelled differently, in a file the change never
  opened:

```c++
cpp/lib_x2net/sock.cpp: error: cannot convert 'algo::aryptr<ams::MsgHeader>' to 'ams::MsgHeader*' in initialization
```

- Symptom 2 is `git status` listing generated files and `data/gendb` tables
  modified in namespaces the work never touched.

Recover with one rebuild:

```bash
git checkout HEAD -- cpp/gen include/gen data/gendb
abt amc -build -install
amc
```

A second `amc` then reports `n_filemod:0`, and its changes are scoped to the
change.  Rebuild everything with `abt % -build -install`, because bad objects
stay in `build/` and the targets that failed to compile were never installed.

Then run the citests that have a `genpath`, which glmr's regeneration runs too:
`acr atfdb.citest -where:genpath:%_% -field:citest` lists them, `acr atfdb.citestdep`
the tools each runs, `atf_ci amc` (the
`amc -fixpad` step of normalize) first.  `ts/gen` taken from upstream brings
upstream's catalogs, such as `doc_cat.ts`, which `amc` does not write, so a field
the branch added is missing from them while `amc` sits at its fixpoint.  A
rebase repair ends with the gate group, not with the fixpoint.

#### Regenerate after a rebase that conflicted in generated code
<a href="#regenerate-after-a-rebase-that-conflicted-in-generated-code"></a>

Task: resolve conflicts in `cpp/gen` and `include/gen` by regenerating them.  When the
rebased range touched neither `cpp/amc` nor the schema:

```bash
amc
abt amc -build -install
amc
```

Otherwise start from upstream's generated tree:

```bash
git checkout "$(git config branch.master.remote)"/master -- cpp/gen include/gen
abt amc -build -install
amc
```

Repeat `amc` until it reports `n_filemod:0`.  Before trusting an ssim merge, check that
`git config --get merge.acr_dm.driver` prints the driver, and after one, compare the
name order of `data/dmmeta/field.ssim` with upstream's.

A rebase across a commit that moved a directory leaves your new files behind.
Git carries your edits into moved files, but a file the branch added keeps
imports of the old directory, which is a compile error and not a conflict.
`tsc --noEmit` finds them (`abt_ts -normalize` for `ts/`), so a TypeScript
branch rebased across a move is unresolved until that has run.

A branch that adds a unit test conflicts with a master commit that also added
one, in the registering rows and in the two generated `atf_unit` files.

- Every such conflict is a union, so keep both arms in sorted order.
- Resolve the generated pair by taking your arm and letting `amc` re-derive it.
- A build before the `amc` rerun fails on an undeclared
  `unittest_<ns>_<Name>`, which is the expected intermediate state.

A merge driver that gives up without writing leaves a file with no conflict
markers.

- The driver runs with `-write_ours`, and during a rebase "ours" is master, so a
  nonzero exit leaves master's copy with the path marked `UU`.
- Searching for `<<<<<<<` finds nothing, and staging the file drops the branch's
  rows silently, so the loss shows up later as missing generated code or a
  missing fixture.
- A current `acr_dm` holds a line it cannot key (a `# SHA1 = <base64>` above a
  `dev.gitfile` row) as text of the row below it, so
  `acr_dm.error  Missing key attribute` means `bin/acr_dm` predates the fix;
  `abt acr_dm -build -install` repairs it.
- A failure that does happen prints `acr_dm.mergefail` on stderr and exits 2,
  and `bin/acr_dm-merge` rebuilds `acr_dm`, runs it again, and merges the file as
  text when it fails again.

Either way, merge the three stages explicitly, then check that the result
still contains your rows:

```bash
for s in 1 2 3; do git show :$s:<path> >temp/stage$s; done
git merge-file -L mine -L base -L master temp/stage3 temp/stage1 temp/stage2
cp temp/stage3 <path> && git add <path>
```

Stage 3 is the branch's arm, stage 1 the merge base and stage 2 master's arm.
`git merge-file` writes the result into its first file.

A `UU` ssim path can come from a missing driver.  Rule this out first, because
it costs a rebase.

- The driver line runs `bin/acr_dm-merge`, which builds `acr_dm` with `bin/abt` when
  it is missing or fails (`acr_dm-merge.build`).  When `bin/abt` is missing or the
  build fails, it prints `acr_dm-merge.textmerge` per ssim path, merges as text with
  `git merge-file`, and every ssim file both arms touched comes out `UU` with every
  row of both arms.
- Do not resolve those with the stage recipe.  Abort the rebase, run `ai`, and
  redo the rebase.
- A genuine driver refusal hits one or two paths and prints `acr_dm.error`.

A clone that has not run `gitconfig-setup` since the driver line moved into
`bin/acr_dm-merge` keeps an older line until a rebase by gli runs it.  A hand-typed `git rebase` in such a clone, with no `acr_dm`
built, leaves each `UU` path holding master's copy with no markers.  The tell
is that every ssim file both arms touched is `UU` while `grep -c '^<<<<<<<'`
returns 0 on all.  Abort, run `bin/gitconfig-setup`, and redo the rebase.

A clone with no driver line at all can lose row order with no `UU`, and `ai`
does not help.  `.gitattributes` names `merge=acr_dm`, but the name resolves
through local git config, so git falls back to a text merge.  It picks a row
order silently, and order inside a ctype's group in `dmmeta.field` is struct
member layout.  Run this before you trust any ssim merge:

```bash
git config --get merge.acr_dm.driver   # empty means every .ssim merged as text
```

A merge can move a row with no announcement.  `dmmeta.ssimsort` sorts
`dmmeta.field` by `dmmeta.Field.ctype` only, so field order within a ctype is
file order and is the struct layout `amc` generates.  The next `acr` write
regroups rows and hides the move.  `acr_dm.FieldOrder` and `acr_dm.Reorder` pin
the two known causes.  To check a merge:

```bash
acr_dm <base> <ours> <theirs> -anchor
```

Each row prints with the row it follows, so a row that jumped has an anchor far
from it.  A table is order-dependent exactly when `acr` prints `acr.rowid` for
it:

```bash
acr <ssimfile>:% -rowid | head -3
```

`dmmeta.field` shows `acr.rowid:0`, `acr.rowid:1`, ... and is at risk;
`dmmeta.ctype`, sorted by its primary key, shows none and a merge cannot
reorder it.

A merge treats a position like an attribute, so a deliberate move survives a
rebase and a contested one is reported.

- `acr_dm.moveconflict` on stderr, or a `# acr_dm.moveconflict` line above a
  marker block with byte-identical sides, means both arms moved the row to
  different places.  The line names both positions; pick one and delete the row
  from the other side.
- The same message with `cycle:Y` means the moves ask for a loop (one arm puts
  `a` after `b`, the other `b` after `a`).  The merge refuses it because a row
  on a cycle would come out missing.

`abt_md` has a second trap after a rebase.  `bin/normalize`'s `quickreadme` step
runs `abt_md` tree-wide in write mode, and that pass normalizes markdown that a
narrowed `abt_md <path> -check` leaves alone, such as a heading with no blank
line above it.  Deleting a `=======` marker while resolving a conflict produces
that shape, so the narrowed check passes and `quickreadme` fails on a one-line
whitespace diff.  Run `abt_md -evalcmd:N`, the pass `quickreadme` runs, and commit
what it rewrites before you push a doc edit that came out of a conflict.

A narrowed `-check` refuses:

```ssim
abt_md.narrow_check  nselect:16  nreadmefile:1284  comment:"-check reads every readme; drop -readmefile and -ns, or use -update to regenerate a selection"
```

The link check reads every readme at once.  Run `abt_md -check` with no
selection to check links, and `abt_md -ns:<ns>` to regenerate one namespace's
documents, which checks no link.

`abt_md -check` resolves a link against `dev.gitfile`, so a target that exists
on disk but is not tracked (a build artifact, a gitignored path, a path through
a symlinked directory such as `.claude/skills/`) is reported as
`target is not a file the repo tracks`.

No check tests that a document is reachable.  `doc` reaches every document
through `dev.readmefile`, so an unreferenced one is still findable.

Resolve a conflict in a generated ssimfile by regenerating it.  Take either arm
and run the generator, which rewrites the file from the schema, including
master's additions.  `acr` aligns columns, so a widened ctype reformats every row
and git reports one conflict with both arms different on every line, as with
`gendb.ctypelen`.  The schema is the authority and it merged cleanly, so the
file holds no content of its own.  The tell is that both arms carry the same
keys.

"Ours drops your rows" is worse in hand-written C++, because the compiler can
stay silent.

- Taking master's arm of a refactored file drops all the branch's additions in
  it.
- A dropped function with callers in other targets fails the build, but a dropped
  assignment has no caller: the pointer keeps its generated `NULL` initializer
  and the reader silently takes its fallback path forever.
- The build, `amc`, `acr -check` and `abt_md` all pass such a tree, and only a
  behavior test catches it.

So a resolution is not finished when the tree builds.  Check it against the
branch's pre-rebase delta, which the reflog still reaches by sha:

```bash
git merge-base <old-tip> origin/master              # the branch's original base
git diff <base> <old-tip> -- cpp/<ns>/foo.cpp       # every line the branch added
```

Confirm each added line is present in the rebased tree or superseded by a
mechanism master now has.  A replaced signature is superseded; an assignment
nobody calls is lost.  Do this for every hand-written file resolved with
`--ours`.  `git checkout --ours <path>` leaves the file unresolved in
`git diff --name-only --diff-filter=U`, so read that list and not the rebase
banner.

Run `abt_md -check` bare, never narrowed and never piped (`openacr.mdcheck`).

- A narrowed run (the positional argument is a regx over readme paths, so
  `abt_md txt/openacr/recipes.md -check` matches) prints
  `abt_md: disable link checking, not all files being loaded` and exits 0
  whatever the links do.
- Only the bare tree-wide run names a broken link, with `target:` and
  `comment:"target file doesn't exist"`.
- `abt_md -check | tail` reports the exit status of `tail`, so a failure that
  scrolled past reads as a pass, and the hidden complaint is often a stale
  binary.

A rebase across a commit that deletes a source file leaves residue in two
artifacts `amc` does not own: the `update-hdr` block in a hand-written header
and the `quickreadme` usage block in a tool's readme.  The merge driver keeps
the branch's arm of each, so the header declares functions nothing defines and
the readme documents options the tool dropped, while `amc` reports
`n_filemod:0`.  Run `update-hdr` and `abt_md -evalcmd:N` after the rebase and read what they
rewrite; a hunk that removes a verb the branch never worked on is master's
deletion arriving late.

#### abt reports nothing out of date, and the binary lacks a field the generated source carries
<a href="#abt-reports-nothing-out-of-date-and-the-binary-lacks-a-field-the-generated-source-carries"></a>

After a rebase that replaced the generated tree wholesale (
`git checkout origin/master -- cpp/gen include/gen ts/gen`, then a fresh `amc`), the build
ends with `n_err:0` and the installed binaries are still the old ones.  A
command refuses an option its own generated help text (`cpp/gen/command_gen*.cpp`) lists,
and a client crashes on a message layout it was not compiled for.

```
acr: unknown option value:-newopt
echo -> algo_lib.signal  text:Segmentation fault
abt.config  builddir:Linux-g++.release-x86_64  ood_src:0  ood_target:0  cache:gcache
```

- **the object cache answered the regenerated sources from before the checkout**:
  `strings build/release/<tool> | grep "<a comment from the regenerated header>"`
  finds nothing while `include/gen` carries it, and `abt <tool> -build -install`
  says `ood_src:0`.

`abt % -build -install -force -cache:none` rebuilds every object from the
sources as they stand.

#### abt reports ood_src:0 after a dev.tool_opt change
<a href="#abt-reports-ood_src0-after-a-dev-tool_opt-change"></a>

A row added to `dev.tool_opt` changes the compile command line, and the next
`abt` run reports nothing to do:

```
abt.config  builddir:Linux-g++.profile-x86_64  ood_src:0  ood_target:0  cache:gcache
```

- **abt dates an object against its sources and not against the flags that
  produced it**: `abt <target> -cfg:<cfg> -printcmd` shows the new flag while the
  object predates the row.

`abt <target> -cfg:<cfg> -build -force` recompiles with the flags as they stand.

#### The readme_tut citest rewrites txt/tut/tut01.md with gcache.warning lines in a captured build
<a href="#the-readme_tut-citest-rewrites-txt-tut-tut01-md-with-gcache-warning-lines-in-a-captured-build"></a>

The `comp-1` job on a CI runner fails with
`atf_ci.modified_files  during:readme_tut files:txt/tut/tut01.md`, and the diff adds lines of this shape to the
tutorial's captured `amc && ai samp_tut1` output:

```
+abt.exec  gcache  -- g++ -x c++ -Wno-invalid-offsetof ... -c cpp/gen/dev_gen.cpp -o build/release/cpp.gen.dev_gen.o ...
+gcache.warning  from:build/release/cpp.gen.dev_gen.o  to:/tmp/gcache/cd/00/cd00d74a2f9884d93b789cf613272ba7bceb5d99  comment:"cache entry could not be published"
```

- **the runner's compiler cache disk is full, so gcache builds the object and
  cannot store it, and says so on the build's stdout**: `df` of the `to:` path's
  filesystem on that runner reads full.  The same job retried on another runner
  passes with no diff.

The tree and the tutorial are right.  Retry the job so it lands elsewhere, and
free the cache on the runner that printed the lines.

#### A job fails in get_sources with `Directory not empty` on temp/cov
<a href="#a-job-fails-in-get_sources-with-directory-not-empty-on-temp-cov"></a>

A merge-request job on a CI runner ends before its script starts: the
`get_sources` section prints `Removing temp/...` lines and closes with

```
warning: failed to remove temp/cov/atf_x2_cov.d: Directory not empty
ERROR: Job failed: exit status 1
```

- **a coverage job the CI schedule canceled on that runner left instrumented processes
  alive, and they write `.gcda` files into the checkout while `git clean` empties
  it, so the clean fails and the runner stops there**: the `Removing` lines name
  `temp/cov/atf_x2_cov.d/...gcda` files; `ps` on the runner shows processes of the
  canceled job; the same job retried lands elsewhere and runs.

Nothing of the branch ran.  Retry the job.

#### amc run before the toolchain is rebuilt rewrites every generated file in the tree
<a href="#amc-run-before-the-toolchain-is-rebuilt-rewrites-every-generated-file-in-the-tree"></a>

After one schema row, `amc` reports a filemod count in the dozens or hundreds,
and `git status` names every `cpp/gen/%_gen.cpp` in the tree:

```bash
report.amc  n_cppfile:611  n_ctype:4922  n_filemod:74
```

A second `amc` run reports `n_filemod:0`, which is no fixpoint: the stale
generator agrees with its own output.  The extra generated files show up in the
commit diff.

- **`bin/amc` is built from a different commit than the schema it is reading**:
  run `git diff --stat origin/master HEAD` right after the commit.  A file count
  far above what the branch touched, made up of `%_gen.cpp`, is this.
- **the schema change genuinely reaches that many targets**: read one of the
  surprising diffs.  A hunk adding or removing a line unrelated to the change (an
  `ApplyTrace` call, a field the branch never named) is the stale generator.

`amc` is built from the tree, so every rebase and pull can move it.  Run before
the build, it regenerates the tree in the old format, and the result compiles and
passes its checks.  Rebuild the generator, restore the generated files, and
regenerate:

```bash
abt amc -build -install
git checkout origin/master -- cpp/gen include/gen
amc
```

The filemod count is then the handful the change reaches.  The pre-push order
puts `ai` before anything that regenerates for this reason.

#### amc.error unrecognized attr, naming a field you just added to a table amc reads
<a href="#amc-error-unrecognized-attr-naming-a-field-you-just-added-to-a-table-amc-reads"></a>

After `acr_ed` adds a field to a table `amc` loads, such as `dmmeta.msgtype`, and
a row gets a value for it, every `amc` run stops before it writes anything:

```
amc.error    comment:"unrecognized attr"  attr:heartbeat
```

`amc` reads its input strictly and the installed binary predates the field.
Rebuilding it needs generated code that knows the field, which needs a working
`amc`.  The cycle exists while some row carries a value for the new field.

- **the installed `amc` predates the field**: `grep <field> include/gen/dmmeta_gen.h`
  finds no hit.
- **the attribute is misspelled**: `acr dmmeta.field:<ns>.<Ctype>.%` does not list
  the field under that name.

Run the installed `amc` once on a copy of the data with the field's values
removed, keeping the field's definition, then rebuild and regenerate:

```bash
cp -r data temp/bootdata
sed -i 's/  heartbeat:[YN]//' temp/bootdata/dmmeta/msgtype.ssim
amc -in_dir:temp/bootdata
abt amc -build -install
amc
```

#### A rebase leaves an amc count constant stale when both sides added the same number of rows
<a href="#a-rebase-leaves-an-amc-count-constant-stale-when-both-sides-added-the-same-number-of-rows"></a>

`bin/normalize` fails with
`atf_ci.modified_files  during:pbapi_gen files:include/gen/command_gen.h`, and the citest's diff is one line:

```bash
-enum { command_FieldIdEnum_N = 915 };
+enum { command_FieldIdEnum_N = 917 };
```

The name `pbapi_gen` is incidental: it re-runs the generator and is the first
citest that regenerates this header.  Plain `amc` gives the same diff with
`n_filemod:1`.

Git's text merge of a checked-in generated file caused it.  A count constant
sits far below the list it counts, so a rebase treats them as unrelated.  Each
side added two enum entries and both rewrote the count from `913` to `915`, so
the three-way merge took the shared value and left 915 over 917 entries.  The
tree compiles and `acr -check % -x` is clean, but the stale constant indexes the
generated tables, so it is a real defect.

Confirm by counting the list against the constant on each ref; the
neighboring recipe above has an overlapping symptom:

```bash
f=include/gen/command_gen.h
for ref in origin/master HEAD; do
  n=$(git show $ref:$f | grep -m1 command_FieldIdEnum_N)
  c=$(git show $ref:$f | sed -n '/^enum command_FieldIdEnum {/,/^};/p' | grep -c command_FieldId_)
  echo "$ref  $n  entries:$c"
done
```

A ref whose count disagrees with its entries is the stale one.  Run `amc` and
fold the result into the commit.

- `atf_ci` refuses a dirty tree with `atf_ci.dirty_tree`, so commit the
  regenerated file before `bin/normalize`, or the run tests nothing.
- `glmr -prep` and `glmr -babysit` guard against this: they rebase, regenerate
  and run `bin/normalize` before they push, because a conflict-free rebase can
  leave a generated file inconsistent.  `gli -push` publishes HEAD as it
  stands.

#### A rebase moves a field row, and only a generated doc shows it
<a href="#a-rebase-moves-a-field-row-and-only-a-generated-doc-shows-it"></a>

After a branch renamed a cmdline option and gave the freed name to a new one
declared elsewhere, the rebase built clean and the only symptom was a
`(resource)` option printed outside the resource listing in three regenerated
docs.

`ssimfile:dmmeta.field` is ordered by declaration, not sorted, and the help text
and generated docs follow that order.  The `acr_dm` driver matches a row by key
and keeps the incoming side's position, so a row whose key existed on master
lands where master had it.

Move the row back by editing the file and re-run `amc`.  Byte-identical
generated C++ to the branch's commit means the authored order is right.
`acr -insert` sorts, so it is the wrong tool here.

Extend the test to the whole generated tree.  Every generated file that upstream
did not touch must regenerate to its pre-rebase blob, which
`git rev-parse <old-tip>:<path>` gives without a checkout.

The reversion can also hide when the readmes go the other way.  The branch
regenerated its readmes in its own order, the rebase reverts the row and keeps
those readmes, and `quickreadme` rewrites them to master's order.  The artifact
that could name the loss absorbs it, and committing what a citest regenerated
bakes it in.

Measure the branch's delta against itself:

```bash
old=<pre-rebase tip>
base=$(git merge-base $old origin/master)
git diff $base $old -- data/dmmeta/field.ssim | wc -l          # intended
git diff origin/master HEAD -- data/dmmeta/field.ssim | wc -l   # actual
```

An actual delta much shorter than the intended one means moved rows have come
back (59 lines against 268 on one lease branch, while `acr -check % -x`, the
build and the branch's comptest all passed).  No gate tests row order inside a
ctype block, which is help-text order.

#### amc.varlen_last after a rebase, and the cascade that hides it
<a href="#amc-varlen_last-after-a-rebase-and-the-cascade-that-hides-it"></a>

```ssim
amc.varlen_last  field:<ns>.<Msg>.signature  varlen:<ns>.<Msg>.clustername  comment:"fixed field follows a varlen field; varlen fields must be last"
amc.no_output  comment:"no files were modified"
algo_lib.exec  cmd:"bin/amc  -query:'' -report:N"  comment:"exit code 2"
```

For a message ctype the row order is the wire layout and a varlen field must be
last.  `amc` refuses the whole tree when one is not, exits 2 and writes nothing.

The cascade hides the cause.  `quickreadme`, `pbapi_gen`, `readme`,
`indent_srcfile` and `fast_gen` all fail behind it.  The `fast_gen` report is the
loudest and most misleading: 490 pure deletions of `emdi12`, `fast` and
`fasttest` rows from `ctypelen.ssim`, `msg.ssim` and `msgfield.ssim`, which is a
missing build.  `bin/fast` was fine.  The single quiet `varlen_last` line names
the cause.

Read the `varlen_last` line and go to `ssimfile:dmmeta.field`.  The rebase kept
the branch's older order for ctypes where master had moved a varlen field last
and moved two signature fields ahead of an id, and it reported no conflict.
Take master's order verbatim for any ctype the branch does not own.  `amc` then
answers `n_filemod:0`, which confirms the generated headers merged correctly and
only `field.ssim` was stale.

Find every reversion at once by diffing against master and dropping your own
rows:

```bash
git diff origin/master HEAD -- data/dmmeta/field.ssim | grep '^[+-]dmmeta' \
  | grep -v 'field:<ns>\.'                      # your branch's own namespaces
```

A matched `+`/`-` pair of identical text is a row the merge moved.  Put back
every row left after the filter.

### Documentation is generated too
<a href="#documentation-is-generated-too"></a>

`abt_md` is to `txt/` what `amc` is to `cpp/gen`: a section whose heading matches
a pattern in `acr mdsection` is regenerated, and an `inline-command:` line in a
preformatted block has its output replace the rest of the block.

#### Renaming a command option across the tree
<a href="#renaming-a-command-option-across-the-tree"></a>

A rename changes one command's option, and a text substitution matches every
tool that spells the option the same way.  A tree-wide substitution of `-set:`
for the `acl -set` to `-addperm` rename also rewrote gli's own `-set:` in
`cpp/gli/`, `txt/exe/gli/README.md` and the recipes.

Two checks together catch it:

- `grep` the new name back and read every hit outside the renamed command.
- Run `abt_md -check`.  It evaluates the documented command lines through
  `acr_compl`, so a misplaced option prints as
  `acr_compl.check error:"unknown option" value:<newname> command:<tool>` with
  file and line.

`abt_md -check | tail` reports `tail`'s status, so redirect to a file and check
the status of `abt_md` itself.

`abt_md -check` reads markdown and is blind to a command line that code
assembles as a string.  The `-exec` to `-cmd` rename left a TypeScript file
composing the old spelling into the line that spawns a pty bridge, and the web
UI tests mock the runner, so two features broke on a green tree.  A doc with
the old spelling is cosmetic, and code with it is broken.

`ts/` holds no ssim and no handler, but a single-page app composes command
lines as strings, so it calls the option table as `cpp/` does.  Sweep it.

Sweep for the *old* name over code and docs, excluding `*/gen/*`, `wt/` and `temp/`:

```bash
grep -rInE -- '-oldname' --include='*.cpp' --include='*.h' --include='*.ts' \
    --include='*.tsx' --include='*.md' --include='*.ssim' . \
  | grep -vE '/gen/|/node_modules/|^\./wt/|^\./temp/'
```

Read every survivor instead of substituting over it.  A hit under `cpp/gen/` is
regenerated from ssim.  A hit in another namespace belongs to another tool, as
`command.atf_cmdline.exec` keeps that tool's own `-exec`.

#### quickreadme rewrites a README that abt_md just regenerated
<a href="#quickreadme-rewrites-a-readme-that-abt_md-just-regenerated"></a>

A command gained an option, `abt_md` ran, the README was committed, and
`bin/normalize` stops at `quickreadme`:

```
atf_ci.modified_files  during:quickreadme  files:txt/exe/samp_agg/README.md  success:N  comment:"Please resolve modified files and try again"
```

- **the first `abt_md` pass after a new option does not reach its fixpoint**:
  `git diff` shows one added blank line after the new option's `<a href>` anchor,
  and a second `abt_md` leaves the file unchanged.

Run `abt_md -evalcmd:N` twice after adding a `command.<tool>` field, and commit
what the second pass leaves.

### Building and testing
<a href="#building-and-testing"></a>

**Start with `ai` after pulling work that changed the build tools.**
An `abt` in `build/` that predates `build/gitinfo.h` prints
`abt can't find build/gitinfo.h` and dies.  `ai` plants an empty `build/gitinfo.h`, and the
fresh `abt` it installs writes the real stamp.

**A rebase leaves the built tools a version behind.**  Two failures follow.

- `amc` writes tables as well as code, such as `ssimfile:gendb.ctypelen` and
  `ssimfile:gendb.dispsig`, so a stale `amc` silently *deletes* a row it does
  not know to emit.  The run exits zero and `acr -check % -x` passes; the only
  tell is a generated row that disappears after a rebase.  Rebuild and
  regenerate; never accept the deletion.
- `abt` fails and segfaults with
`cpp/lib/algo/arg.cpp:36: abt can't find build/gitinfo.h` when it predates a header it writes itself.  The cause is a
  stale binary.

The order after a rebase that moved the toolchain is `ai`, then `amc`, then
`abt % -build -install`.

**The first `bin/normalize` in a fresh worktree can time out at the `readme`
gate.**  The gate runs the tutorials' inline commands in the worktree's own
copy-on-write `abt_md` sandbox.  A fresh sandbox holds no object files, so the
first run compiles the whole tree and exceeds the 600-second budget that
`acr citest:readme` records.

- The timeout depends on the sandbox's state, not on the branch, so it also
  happens on `master`.
- The run exits 124 and later gates stay unrun, so the verdict is incomplete.
- Run `bin/normalize` again.  A cold run fills the sandbox's build directory
  steadily; a stuck gate does not.

**`atf_comp -capture` rewrites `dev.gitfile` from `git ls-files`, and a row for
a file git does not track yet goes with it.**  The capture runs `update-gitfile`,
which deletes the gitfile rows and the `dev.targsrc` row of a new fixture or
driver source not yet in git.  The report line shows it, as `n_delete:9` on a run
that should delete nothing, and the next `abt atf_comp` fails to link.
`git add` the new files before the capture, or re-insert the rows after it, and read
the capture's `report.acr` line either way.

#### A worktree's link fails with undefined references the main checkout links
<a href="#a-worktree-s-link-fails-with-undefined-references-the-main-checkout-links"></a>

The link of `atf_leveldb` in a worktree failed with `undefined reference to`
each `leveldb_` function, and the main checkout built it clean.

| conjecture                                    | discriminant |
| --------------------------------------------- | ------------ |
| gcache answered an object without its symbols | `abt <target> -build -install -cache:gcache-force` links |
| the branch changed what the target links      | the link fails after that run too |

- The first conjecture held once, for `extern.leveldb.c.o`.  The forced run
  compiles every object again and replaces the cache entries.
- For the second, read the branch's diff of the target's `dev.targdep` and
  `dev.targsrc` rows.

### Gates that pass without checking anything
<a href="#gates-that-pass-without-checking-anything"></a>

#### A gate's printout is a sample, not an inventory
<a href="#a-gate-s-printout-is-a-sample-not-an-inventory"></a>

A check that names what it objects to usually names only the first few, so
reproduce the gate's own query and count before writing the fix.  One counter
that both caps the printout and feeds the summary stops counting at the cap.
`apm.keyword` keeps `n_bad` (every hit) apart from `n_shown` (the cap).

```bash
apm -package:openacr -l -showrec | grep -iE '<word>|<word>'
```

An empty result is no evidence of absence, and a bounded result is no evidence
of extent.

#### A test reports on code the tree no longer holds
<a href="#a-test-reports-on-code-the-tree-no-longer-holds"></a>

After you restore a stubbed file by copying a backup over it, `abt` can believe
the target is current and install nothing.  The test then reports the stub's
behavior while the source reads correctly.

```
report.abt  n_target:22  time:00:00:00.036165061  hitrate:0%  pch_hitrate:0%  n_warn:0  n_err:0  n_install:22
```

- The runtime is the discriminant: a build that recompiled a translation unit
  does not finish in thirty milliseconds.
- `touch` the source and build again.
- Restore with `git checkout -- <path>` or an edit, never a copy.

#### A delete proved harmless by reading the function body alone
<a href="#a-delete-proved-harmless-by-reading-the-function-body-alone"></a>

A proof that a delete commutes with a read must trace the delete, because
`<ctype>_Delete` runs every `Cleanup` ffunc on the ctype's fields and every
`cascdel` on its xrefs, and none of that is in the caller's body.
`algo_lib.FProc.pid` carries a `Cleanup` that kills the child process.

```bash
acr ffunc:algo_lib.FProc.%      # the Cleanup hooks the row's fields carry
acr cascdel:acr.FDb.%           # the xrefs whose rows go with the parent
```

The generated `<Ctype>_Uninit` in `cpp/gen/<ns>_gen.cpp` lists the same hooks in
call order, and `grep -n "<field>_Cleanup" cpp/<ns>/*.cpp` finds each body.  A
delete is independent of a read only when the hooks and cascades touch nothing
the read consults.

#### A citest that reports success in eleven milliseconds
<a href="#a-citest-that-reports-success-in-eleven-milliseconds"></a>

```ssim
atf_ci.citest  citest:<name>  runtime:00:00:00.011441083  success:Y  comment:"...checks every link"
```

A handler whose body sits inside `#if 0` does nothing and reports the same
`success:Y` as one that ran.  The runtime column is the only discriminant, so
scan it before you trust a green `comp-0` or `comp-1` job.  A sub-second
runtime on a citest that builds, runs a cluster or walks the tree is the
symptom.

```bash
grep -n "#if 0" cpp/atf_ci/*.cpp
```

#### A comptest job that names three failing goldens has stopped counting
<a href="#a-comptest-job-that-names-three-failing-goldens-has-stopped-counting"></a>

`comp-0` and `comp-1` run `atf_comp` at its default `-maxerr:3`, so the log
names only the first three differing goldens, and an `atf_comp.unrun` line for
each test the stop left out.

```
atf_comp.end  comptest:samp_exch.Addorder  success:N  nlines:52  duration:0.71
atf_comp.end  comptest:acr_ed.CreateCtype  success:N  nlines:147  duration:0.75
atf_comp.end  comptest:acr_in.Reverse  success:N  nlines:78  duration:0.70
atf_ci.citest  citest:atf_comp_1  runtime:00:04:51  success:N
```

Three is the cap, not the count.  A change to one table's layout, such as a
format entry that right-aligns a column, moves every golden that lists the
table.  Run the whole sweep with the cap lifted before the push:

```bash
atf_comp % -maxerr:200 2>&1 | grep -E 'success:N|report.atf_comp'
```

A recapture of a table whose values did not move is whitespace.  Check it with
`git diff -w -- test/atf_comp` before amending.  A line that survives is
another change, most often the exit lines of spawned processes in a new order,
so restore it from the old golden.

#### A comptest golden passes locally and reorders its sorted lines on CI
<a href="#a-comptest-golden-passes-locally-and-reorders-its-sorted-lines-on-ci"></a>

```
14,15d13
< acr -> dmmeta.ctype  ctype:amc.FCtype  comment:""
18a17,18
> acr -> dmmeta.ctype  ctype:amc.FCtype  comment:""
```

- **a `sort` in the comptest's command follows the locale**: the command sorts
  without `LC_ALL=C`, and `LC_ALL=C atf_comp <test>` fails locally the way CI does.

A locale collation such as `en_US.UTF-8` skips spaces and punctuation, and a
runner sorts byte-wise.  Pin every `sort`, `uniq` and `comm` a comptest runs to
`LC_ALL=C sort`, then recapture.

#### A set difference computed with grep -v fails open
<a href="#a-set-difference-computed-with-grep-v-fails-open"></a>

`grep -Fxv -f <pattern file> <input>` over tens of thousands of patterns
printed nothing and was read as full containment.  `grep` in this repo's shell
is a function that runs `ugrep`.  `ugrep` refuses a large pattern set, writes
`ugrep: error: ... exceeds complexity limits` to stderr, and matches nothing.
Empty stdout and exit status zero then mean both "contained" and "the matcher
gave up".  Use `comm -23` over sorted input:

```bash
LC_ALL=C comm -23 <(LC_ALL=C sort -u <input>) <(LC_ALL=C sort -u <patterns>)
```

`comm` has no complexity ceiling and prints
`comm: file N is not in sorted order` with a nonzero exit on a mistake.  Pin the sort and the comparison to
the same `LC_ALL=C`.

#### abt exits 144 and prints only its config line
<a href="#abt-exits-144-and-prints-only-its-config-line"></a>

```ssim
abt.config  builddir:Linux-g++.release-x86_64  ood_src:1  ood_target:15  cache:gcache
```

There is no `abt.exec` line, no compiler diagnostic and no `report.abt`.  The
exit status is 144.

The cause is a stale `build/<cfg>/abt.lock`, which holds the pid of an abt that
was killed before it released the lock.

```bash
cat build/release/abt.lock
ps -p $(cat build/release/abt.lock) -o pid,cmd
```

- An empty `ps` answer means the lock is abandoned, so
`rm -f build/release/abt.lock`.
- A live pid in this build directory is a second abt, and removing its lock
  corrupts both runs.  Another worktree has its own lock file.

The kill that orphans the lock is memory exhaustion.  `ai` starts one compiler
per core, and 128 concurrent g++ processes exhaust memory.  The kernel kills
them (`status 9`), and abt terminates the rest (`status 15`):

```ssim
report.abt  n_target:148  time:00:01:41  hitrate:0%  pch_hitrate:98%  n_warn:0  n_err:88  n_install:144
```

`n_err` in the dozens with no diagnostic under it is memory, not code.  Cap the
parallelism with `abt % -build -install -maxjobs:24`.

#### A normalize pass that times out leaves the tree dirty
<a href="#a-normalize-pass-that-times-out-leaves-the-tree-dirty"></a>

`bin/normalize` regenerates files as it goes, so a pass killed by a runtime cap
leaves partial output in the tree.  The next pass exits at once with
`atf_ci.dirty_tree` because `checkclean` refuses a dirty tree, and it exits
zero, so a reader of the status code alone records a pass.

- Read the modified files as the previous pass's product, commit or amend them,
  and rerun.  The builds are incremental, so the rerun resumes.
- A leftover can be a partial rewrite, such as two `fast.FDb.fs_%` rows of
  `ssimfile:dmmeta.field` reordered against master, which looks like sort drift.
- Revert the leftovers you cannot attribute to a citest that finished.  Only a
  pass that reached the end of that citest is evidence.

#### Leaks a leak check does not report (pool memory)
<a href="#leaks-a-leak-check-does-not-report-pool-memory-"></a>

`Lpool` and `Tpool` mark each block they hand out, so
`valgrind --leak-check=full` reports a row that was allocated from an amc pool and never
deleted, with its allocating stack.  Without the marks the checker sees only the
2MB mapping from `algo_lib.FDb.sbrk`.

The marks are sound only over a base that valgrind does not track.  A `Tpool`
whose base resolves to `algo_lib.FDb.malloc` takes each block from the real
malloc, and the record at offset 0 shares the block's address.  Its free then
reads

```
Mismatched free() / delete / delete []
   at MemcheckFree (algo.inl.h)
   by pdep_FreeMem (acr_gen.cpp)
```

and the records the block still holds report as `definitely lost`.  Which pools
reach this state depends on the record count of the run.  The base of a `Tpool`
is the field's `dmmeta.basepool` row, else the namespace's `nsx.pool`, else
malloc.  Every namespace whose records matter under memcheck names an `Lpool`
over `algo_lib.FDb.sbrk` there, as `amc`, `abt`, `acr` and `lib_x2` do.

The marks exist in `cfg:memcheck` only, because a client request costs its
instructions with no checker attached.  A memcheck run in another configuration
reports no leak inside a pool.  `atf_comp` prints `atf_comp.memcheck_cfg` when
it notices; the fix is `-cfg:memcheck`:

```bash
atf_ci -cijob:'memcheck%'                                 # each shard's mem_prep builds it, then runs
abt % -cfg:memcheck -build                                # by hand: build it
atf_comp -mode:memcheck -cfg:memcheck <comptest regx>     # then drive it
grep -l "definitely lost" temp/atf_comp.fail/*/run/*.memcheck.*.log
```

- In a worktree the command answers `abt.builddir builddir:-.memcheck-`
  because `wt` plants no `build/memcheck`.  Create the
  `Linux-g++.memcheck-x86_64` directory and the `memcheck` symlink, then build
  `%`, because a partial build ends a cluster before readiness
  (`atf_comp.not_ready`).
- `atf_comp -mode:memcheck` answers `atf_comp.nomatch` on a row just switched
  to `memcheck:Y` until `amc` and a rebuild of `atf_comp` carry the row in.
- The install repoints `bin/` at the memcheck builds; `git checkout -- bin`
  restores release.
- The configuration is release plus client requests and `-g`, so it costs 20%
  under valgrind where `cfg:debug` costs 190%.  `acr ns:algo_lib` shows about
  23,700 blocks in use at exit under memcheck against about 10,800 as release.
- The wrap asks for `--leak-check=full --errors-for-leak-kinds=definite`, so
  only `definitely lost` is an error.  `still reachable` and `possibly lost` are
  normal.
- `conf/memcheck.supp` drops leaks of `bash`, `sed` and `cp` children, scoped
  to leaks so an invalid read or write still reports.
- `Blkpool` returns memory a buffer at a time, so the report names the buffer's
  `ReserveBuffers` stack and not the element's.

#### A coverage job fails with atf_cov.coverage_lost
<a href="#a-coverage-job-fails-with-atf_cov-coverage_lost"></a>

The tests of a coverage job pass, and the merge says the run lost data.  In
a coverage job the merge is the last citest, `cov_gcov_<N>`.  In `covfinal` it
reads the line counts that the four jobs uploaded.

```ssim
atf_cov.merge  covdir:temp/cov/atf_comp_cov.d  n_gcda:812  n_gcov:0  n_fail:0  success:N  comment:"gcov read nothing here; every target this citest alone exercises is lost"
atf_cov.coverage_lost  n_covdir_empty:1  n_covtarget:18  n_unmeasured:56  success:N  target:"abt_md acr acr_compl amc ..."  comment:"run lost coverage data; no target is judged against its floor"
```

The named targets are evidence, not findings, and the diff under test does not
choose them.  The `atf_cov.merge` line names the directory, which names the
citest or job that lost its data.

- **a job wrote no line counts**: the merge line in `covfinal` names
  `temp/cov/coverage-<N>` with
  `n_ssim:0`.  Read that job's `atf_cov.merge` lines; a directory with `n_gcda:0`
  wrote no profile data.  A failed job or failed upload skips `covfinal`.
- **a job's line counts come from another commit**: `covfinal` stops with
  `atf_ci.cov_stale` before any merge line, naming the directory and the two
  commits.  A directory with no `commit` stamp reads `commit:""`.  Locally, run
  the job again; in CI the upload lost the stamp.
- **the instrumented binary died instead of exiting**: a binary writes its
  coverage database at exit, so a crash or SIGKILL leaves none.  Read the
  citest's output for the process that ended badly.
- **the coverage build produced no program graphs**: `atf_ci.cov_prep` fails
  when `n_obj` and `n_gcno` differ.  A passing `cov_prep_0` or `cov_prep_1`
  rules this out.
- **gcov could not read one of the profiles**: an `atf_cov.gcov_fail` line above
  the merge line names the `.gcda` or `.gcno` and gcov's reason.  `n_fail`
  counts such commands, and a directory that still yielded coverage is judged
  per target.

`n_gcda:0` means the binary wrote no coverage database.  A non-zero `n_gcda`
with `n_gcov:0` means gcov could not read the program graphs beside the objects.

#### gli refuses to load with lib_gli.duplicate_key after a rename
<a href="#gli-refuses-to-load-with-lib_gli-duplicate_key-after-a-rename"></a>

```
gli.load_input  lib_gli.duplicate_key  xref:lib_gli.FDb.ind_label
data/glidb/label.ssim:<line>: glidb.label  label:<new>  ...
```

- **a `sed` rename turned one row into a copy of another**:
  `awk '{print $2}' data/<ns>/<file>.ssim | sort | uniq -d` names the repeated
  key.  The earlier copy sits where the old name sorted.
- **the file held the pair before the rename**: the same pipe over
  `git show origin/master:<path>` names it too.

`acr -check % -x` reports `n_err:0` with two rows under one key.  The tool that
indexes the table, `gli` for `glidb.label`, is the one that objects.  Run the
pipe over every ssimfile after a rename, drop the repeats, and let
`acr '<ssimfile>:%' -write` restore the order.  A rename by `sed` to an existing
name duplicated rows in `glidb.label` and `dev.pkgkey`.

#### A wait loop on pgrep -f never ends
<a href="#a-wait-loop-on-pgrep-f-never-ends"></a>

```
until ! pgrep -f "atf_x2 stream.bound" >/dev/null; do sleep 20; done
```

`pgrep -f` matches whole command lines, and the loop's own `bash -c` carries
the pattern, so the loop finds itself.  Run the command in the foreground under
`timeout`, or keep `$!` and wait on that pid (`while kill -0 <pid>`).

#### A regex-scoped comptest run is not the comptest gate
<a href="#a-regex-scoped-comptest-run-is-not-the-comptest-gate"></a>

A new field on a ctype whose rows a test prints changes every golden that
prints one, and also inline command output in docs and the TypeScript
interface with its hand-built fixtures.  `atf_comp '<pattern>'` runs only the
tests the author thought of, so the others pass by not running.  The gate is
the citest, never a pattern:

```bash
atf_ci -citest:'atf_comp_0|atf_comp_1|atf_comp_2|atf_comp_3'   # what the comp jobs run
```

A complete check needs no test run, because the goldens are text and the
field's absence is greppable:

```bash
# an ssim-form row of the ctype that predates the new field
grep -l '<ns>.<Ctype>' test/atf_comp/* | while read f; do
  grep -H '<ns>.<Ctype>' "$f" | grep '<oldfield>:' | grep -v '<newfield>:'
done
# a table-form header without the new column
grep -H '<column>  *<column>' test/atf_comp/* | grep -v '<newfield>'
```

Run both against `origin/master`'s goldens first.  They report 22 rows and 13
headers there, which shows the greps can fail.  Then an empty result on your
tree is a complete pass.

### Reasons
<a href="#reasons"></a>

- `openacr.example`: `apm -package:openacr -l -showrec` lists the shipped rows.
- `openacr.keepword`: `apm -check` reads every attribute of a shipped record; the
  Syntax mdsection path regx is an example.
- `openacr.keycomp`: `acr -check` accepts an extra key component.
- `openacr.newtable`: a second table adds an xref to keep in step.
- `openacr.enum`: `normalize_acr_my` refuses the symbol of a u8 field with fconst
  constants.
- `openacr.onetool`: abt and a readme regeneration interleave their output into a
  page that reaches a commit; `abt_md -tut` runs `acr_ed -write`.
- `openacr.amcsandbox`: a broken amc leaves a `cpp/gen` no build recovers from.
- `openacr.syslib`: abt drops a target whose need is unmet (`abt.unavailable`).
- `openacr.stepdelay`: a zero delay spins the process.
- `openacr.sigchld`: a child that exits fast races the default handler if the
  handler is not installed before the fork.
- `openacr.inlinecmd`: the readme citest fails on an unintended inline-command
  hunk.

### Glossary
<a href="#glossary"></a>

A noun names a key, and the same word names the whole set, read as the query
`noun:%`.  Plurals are never used.  An attribute of one element is a two-word
`noun noun` phrase: `ctype name`, `field reftype`, `target license`.

Each term is defined in `ssimfile:dev.term`; read one with
`acr dev.term:'<term>' -field:definition`.  A table name is a key whose rows
define it, so no term spells one (the `term` citest checks).  A word with two
senses is no term.  A concept that fields refer to, such as partition, is one.

```
inline-command: acr dev.term -where:readmefile:txt/rule/openacr.md -field:term
FDb
base
continuation
curs
in-memory database
pkey
pseudocode
ssim tuple
ssimdb
via
```
