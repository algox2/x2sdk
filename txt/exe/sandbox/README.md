## sandbox - Make, reset, run and delete sandboxes: scratch copies of the checkout under temp/sandbox/
<a href="#sandbox"></a>

A sandbox is a scratch copy of the checkout you run sandbox in, your uncommitted
edits and build included.  Use one to run a command, a code generator or a whole
build against your tree without touching the tree, and to see what the command
changed.  Branch worktrees, which hold work of their own, are
[wt](/txt/exe/wt/README.md)'s.  sandbox runs its commands one after another, and
`-verbose` echoes each as it runs.

### Syntax
<a href="#syntax"></a>
```usage
sandbox: Make, reset, run and delete sandboxes: scratch copies of the checkout under temp/sandbox/
Usage: sandbox [[-name:]<regx>] [[-cmd:]<string>] [options]
    OPTION      TYPE    DFLT    COMMENT
    -in         string  "data"  Input directory or filename, - for stdin
    [name]      regx    ""      Sandbox name, an acr regx
    -create                     Insert its dev.sandbox row, then reset it to this tree
    -cow                        A copy-on-write farm of hardlinks, with -create or an unregistered name
    -reset                      Reset it to the current tree at -ref, discarding what it held
    -ref        string  "HEAD"  Commit the sandbox resets to
    -reuse      string  ""      With -reset: move this unregistered sandbox here when this one has none
    [cmd]...    string          Command to run inside; its exit code becomes sandbox's
    -i                          Read the command script from stdin, one command per line
    -shell                      Open an interactive login shell inside, in place of a command
    -diff                       Show the diff since its reset, after the command runs
    -files...   string          (with -diff) Shell regx of the paths to diff
    -pull                       Pull its HEAD into the current branch of the checkout
    -clean                      Strip it of build objects and temp/, keeping the rest; the name defaults to %
    -del                        Delete its dev.sandbox row and its directory; several print the commands
    -list                       List the selected sandboxes, the default action; the name defaults to %
    -size                       (with -list) Report the disk usage of each sandbox, as du measures it
    -f          enum    table   (with -list) Format: an aligned table, or one ssim tuple per row (table|ssim)
    -q                          Quiet mode: print no progress line, such as sandbox.reset or sandbox.anon
    -verbose    flag            Verbosity level (0..255); alias -v; cumulative
    -debug      flag            Debug level (0..255); alias -d; cumulative
    -trace      string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                       Print help and exit; alias -h
    -version                    Print version and exit
    -signature                  Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

A sandbox named `<name>` lives at `temp/sandbox/<name>` of the checkout that
runs sandbox: the main checkout, a branch worktree, or another sandbox.  So
sandboxes nest, and a test driver in a branch worktree resets the sandboxes of
that worktree.  A sandbox holds no work of its own: a reset discards what it
held, and `temp/` holds only what a later run makes again.

A row of `dev.sandbox` registers a sandbox under a name that a tool reuses:
`atf_ci`, `amc_gc`, `atf_fuzz`, `apm` and `abt_md` find their sandboxes by the
names of these rows.  A name that no row holds makes an unregistered sandbox for
an action inside it, which behaves the same, prints `sandbox.anon`, and leaves no
row behind.

sandbox performs the actions of one invocation in this order: `-create`,
`-reset`, the command, `-diff`, `-pull`, `-clean`, `-del`, and `-list` last.  So
one line can make a sandbox, run a command in it, show the diff and delete it.

#### Resetting a sandbox to the current tree
<a href="#resetting-a-sandbox-to-the-current-tree"></a>

A reset first clears the git state a killed command left in the sandbox
worktree's own admin directory (`.git/worktrees/<name>`): every lock file, and
an interrupted rebase or sequence (`rebase-merge/`, `rebase-apply/`,
`sequencer/`, `REBASE_HEAD`), each removal printed as a `sandbox.clean` line.
Nothing owns that state, since a sandbox holds no work of its own, and a stale
lock fails the reset's own commit.  The common `.git`, which other worktrees
use, is never touched; a farm needs no such step, since its reset replaces its
`.git` whole.

Next the reset checks the sandbox out, detached, at `-ref`.  It then copies in every
tracked file that differs from `HEAD`, staged or not, a file you `git add` included,
deletes every tracked file you have deleted or removed with `git rm`, and
copies the paths listed in `dev.sbpath`, among them `build/` and `.gcache`, so
the sandbox starts with working executables; an untracked file stays out.  Each
dataset attached under `run/` gets a symlink to the
same resolved directory, as in a branch worktree, so a tool in the sandbox reads
the inventory at its default `-invdir`, and a write to an attached dataset lands
in the checkout's dataset.  A
file that vanishes while the copy runs, such as a compiler temp file a build in
the checkout deletes, counts as deleted; any other copy failure fails the reset.  The
result is committed as `baseline`, so the sandbox starts clean, and `git diff`
inside it shows what changed since the reset.  A sandbox resets on `-reset`, on `-create`, and on
first use when its directory does not exist yet; any other command runs on the
state the last one left.

#### Running a command in a sandbox
<a href="#running-a-command-in-a-sandbox"></a>

Give one command argument and sandbox runs it as a shell line under `bash -c`.
Give several and they are the argv of the command.  The command's exit code
becomes sandbox's exit code.

#### Copy-on-write sandboxes
<a href="#copy-on-write-sandboxes"></a>

A sandbox whose `dev.sandbox` row says `cow:Y`, or an unregistered one named
with `-cow`, is a *farm*: a hardlink copy of the current directory that resets
in well under a second.  A worktree reset takes over ten seconds.  `abt_md` uses
the `abt_md` farm to evaluate the inline commands of a readme marked
`sandbox:Y`.  It resets once per readme and runs each command in its own
invocation, so state accumulates within a tutorial and dies at the next reset.

A command in a farm runs with `libcowdancer`, from the `cowdancer` package,
preloaded.  The library copies a shared file before anything writes to it in
place, so the checkout's copy stays untouched.  Three parts of the tree are
left out of a farm: `wt/`, the branch worktrees; `.git`, which the farm replaces
with an empty repository of its own; and `temp/`, which starts empty and so
holds no sandbox.  `run/` comes along with the rest: a dataset that is a
directory becomes hardlinks whose in-place writes the library deflects, and one
that is a symlink stays a link to the checkout's dataset.

On a host without `cowdancer`, a `cow:Y` sandbox is an ordinary worktree at
the same path, and only the reset is slower.

#### Registering and deleting a sandbox
<a href="#registering-and-deleting-a-sandbox"></a>

`-create` and `-del` edit the sandbox's `dev.sandbox` row, and the directory
follows the row.  `-create` inserts the row when the name has none and resets
the sandbox; `-del` deletes the row and the directory, and prints a
`sandbox.del` line.  Both write `data/dev/sandbox.ssim`, which is checked in,
and a tool names a registered sandbox through a generated constant, so a deleted
row breaks that tool's build at the next `amc`.

`-del` acts on one sandbox named exactly.  A run with no name deletes nothing,
and a pattern such as `%` prints a single-sandbox `-del` per sandbox and a
`sandbox.print` note on stderr; `| bash` runs them.  A sandbox that a process
works in, the caller's shell included, stays, and `sandbox.keep` names the
process.

`-clean` frees the space a sandbox holds and keeps the sandbox: it deletes the
object files under `build/` and every entry of `temp/`, nested sandboxes
included, that no process works in.  `-reset` brings it back to the current
tree.

A copy of a sandbox at `wt/<name>`, where wt kept sandboxes, goes at the next
reset of that name, when it is a farm or a worktree detached at a baseline
commit; `sandbox.migrate` names it.

### Examples
<a href="#examples"></a>

```bash
sandbox -list -size                          # every sandbox: name, cow flag, path, size
sandbox test -create                         # register sandbox test and reset it to this tree
sandbox test "acr sandbox:test"              # run a command in sandbox test
sandbox amc -reset "amc && ai"               # try amc and a full build on a copy of this tree
sandbox amc -reset -shell                    # a login shell in a fresh sandbox
sandbox amc -reset -diff -- amc              # run amc on a copy and show what it changed
sandbox % -reset                             # reset every registered sandbox
sandbox scratch -cow 'acr_ed -create -ssimfile dev.zz -write'  # a schema edit in an unregistered farm
sandbox -clean                               # strip every sandbox of build objects and temp/
sandbox scratch -del                         # delete sandbox scratch
```

`-diff` shows what a command changed since the reset:

```bash
$ sandbox amc -reset "echo test >> cpp/wt/wt.cpp" -diff
sandbox.reset  sandbox:amc  dir:temp/sandbox/amc
diff --git a/cpp/wt/wt.cpp b/cpp/wt/wt.cpp
...
+test
```

A farm keeps what a command wrote until its next reset, so a later `sandbox
scratch ...` sees the ssimfile the example above created, and the checkout never
does.

### Caveats
<a href="#caveats"></a>

- `-create` and `-del` write `data/dev/sandbox.ssim`, which is checked in.  For
  a throwaway copy, use a name no row has and skip `-create`.
- A farm goes stale as the checkout changes, and `-reset` brings it up to
  date.  A farm has no baseline commit, so `-diff` prints `sandbox.diff` and
  shows nothing.
- A farm is safe only under the preload.  A static binary run inside it would
  write through the hardlinks into the checkout.  sandbox refuses to run a
  command in a farm when `libcowdancer` is missing, with `sandbox.nocowdancer`,
  and `-reset` then rebuilds the sandbox as a worktree.
- sandbox reads stdin only under `-i`.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

The directory sandbox reads `dev.sandbox` and `dev.sbpath` from.  Leave it at
`data` unless you are testing sandbox against another data set.

#### -name -- Sandbox name, an acr regx
<a href="#-name"></a>

An acr regx over sandbox names, so `%` selects every sandbox and
`'abt_md|amc'` selects two.  `_` is an ordinary character, so `a_b` selects the
sandbox `a_b` and never `axb`.  A name that matches no sandbox makes an
unregistered sandbox of that name for an action inside it, when the name is one
directory below `temp/sandbox/`; `sandbox.badname` refuses a name holding `%`
or `/`, or starting with `.`.  `-list` and `-clean`
select `%` when no name is given; `-del` needs a name.  A run that names no
action lists, so `sandbox` alone lists every sandbox.

#### -create -- Insert its dev.sandbox row, then reset it to this tree
<a href="#-create"></a>

Register the sandbox: insert its `dev.sandbox` row, with `cow:Y` under `-cow`,
and reset it.  On a name that has a row it resets the sandbox.

#### -cow -- A copy-on-write farm of hardlinks, with -create or an unregistered name
<a href="#-cow"></a>

Make the sandbox a copy-on-write farm.  With `-create` it sets `cow:Y` on the
new row, and on an unregistered name it applies to that run.  A registered
sandbox takes its `cow` flag from its row.

#### -reset -- Reset it to the current tree at -ref, discarding what it held
<a href="#-reset"></a>

Reset the sandbox to match the current directory at `-ref`, discarding whatever
it held.  `-create` implies it, and a sandbox with no directory resets on first
use without it.

#### -ref -- Commit the sandbox resets to
<a href="#-ref"></a>

The commit a reset checks the sandbox out at.  Any git ref works; the sandbox
shares the repository's objects, so a ref resolves with no fetch.

#### -reuse -- With -reset: move this unregistered sandbox here when this one has none
<a href="#-reuse"></a>

`-reuse:<name>` makes a sandbox that has no directory by moving the directory
of unregistered sandbox `<name>` to it (`git worktree move`), before the reset.
The reset then copies only the files that differ, where a new sandbox checks out
every file.  lltui starts a task in the sandbox of a finished task this way.  A
registered sandbox, a cow farm, or one a process works in stays where it is:
`sandbox.reuse` names the reason, and sandbox exits 1.  A name with no directory
moves nothing, and the reset makes the sandbox afresh.

#### -cmd -- Command to run inside; its exit code becomes sandbox's
<a href="#-cmd"></a>

The command to run in the sandbox.  One argument is a shell line run by `bash
-c`, and several arguments are the argv of the command.  Its exit code becomes
sandbox's.

#### -i -- Read the command script from stdin, one command per line
<a href="#-i"></a>

Read the command script from stdin, one command per line, and run it in the
sandbox as one `bash -c` script.  sandbox reads stdin under this flag alone.

#### -shell -- Open an interactive login shell inside, in place of a command
<a href="#-shell"></a>

Open an interactive login shell inside the sandbox in place of a command.  It
runs after any `-reset` given on the same line.

#### -diff -- Show the diff since its reset, after the command runs
<a href="#-diff"></a>

Print `git diff` of the sandbox after the command runs, which is every change
since the reset.  A farm has no baseline, so it prints `sandbox.diff` there and
shows nothing.

#### -files -- (with -diff) Shell regx of the paths to diff
<a href="#-files"></a>

Narrow `-diff` to these paths, as `git diff -- <paths>` takes them.

#### -pull -- Pull its HEAD into the current branch of the checkout
<a href="#-pull"></a>

Run `git pull` of the sandbox's `HEAD` into the current checkout after the
command.  Use it to bring back commits a command made inside the sandbox.

#### -clean -- Strip it of build objects and temp/, keeping the rest; the name defaults to %
<a href="#-clean"></a>

Delete the object files, static archives and coverage notes under the
sandbox's `build/`, and every entry of its `temp/`, nested sandboxes included.
Executables and source stay, and so does the sandbox.  An entry that a process
works in stays, and so does a build directory where abt is building;
`sandbox.keep` names each.

#### -del -- Delete its dev.sandbox row and its directory; several print the commands
<a href="#-del"></a>

Delete the sandbox's row and directory, as
[Registering and deleting a sandbox](#registering-and-deleting-a-sandbox)
describes.  A name that selects no sandbox prints `sandbox.nomatch` and exits 1.

#### -list -- List the selected sandboxes, the default action; the name defaults to %
<a href="#-list"></a>

Print a `sandbox.Sandbox` row for each selected sandbox after every other
action has run: its name, cow flag, path and the comment of its row.  A run
that names no other action lists: `sandbox` lists every sandbox, `sandbox amc`
lists one.

```
$ sandbox 'abt_md|amc' -list -size
SANDBOX  COW  PATH                 SIZE  COMMENT
abt_md   Y    temp/sandbox/abt_md  390M  Sandbox for compiling readmes
amc      N    temp/sandbox/amc     N/A   sandbox for running amc commands
```

`N/A` is a sandbox with no directory yet.

#### -size -- (with -list) Report the disk usage of each sandbox, as du measures it
<a href="#-size"></a>

Add each sandbox's disk usage, in `du`'s human-readable form, to the rows of
`-list`, measured just before the row prints.

#### -f -- (with -list) Format: an aligned table, or one ssim tuple per row
<a href="#-f"></a>

Print the rows of `-list` as an aligned table, the default, with an empty cell
printed as `-`, or with `-f:ssim` as ssim tuples, each as soon as it is
measured.

#### -q -- Quiet mode: print no progress line, such as sandbox.reset or sandbox.anon
<a href="#-q"></a>

Suppress sandbox's own progress lines, `sandbox.reset`, `sandbox.anon` and
`sandbox.migrate`.  The command's output is unaffected.
