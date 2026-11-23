## wt - Worktree manager - reset, run, diff, delete
<a href="#wt"></a>

wt makes and manages named copies of the checkout under the top-level `wt/`
directory.  Use a sandbox to run a command against a throwaway copy of your
tree, and use a branch worktree to work on a task on its own branch.  wt runs
its commands one after another, and `-verbose` echoes each as it runs.

### Syntax
<a href="#syntax"></a>
```usage
wt: Worktree manager - reset, run, diff, delete
Usage: wt [[-name:]<regx>] [[-cmd:]<string>] [options]
    OPTION       TYPE    DFLT    COMMENT
    -in          string  "data"  Input directory or filename, - for stdin
    [name]       regx    ""      Sandbox name; under -hook it comes from the hook's JSON
    -hook        string  ""      Claude Code hook, create, remove or sessionstart: reads the hook's JSON on stdin
    -enter                       Move the model session running wt into branch worktree NAME (needs -llp)
    -task        string  ""      With -enter or -claudesess, under -llp: the task the session carries out
    -resume                      With -enter: this run continues after the harness step the last run asked
    -reclaim                     Remove the merged branch worktrees of the main checkout and report each
    -create                      Create new sandbox and register in dev.sandbox
    -b                           Branch worktree: create on new branch NAME; git-registered, no dev.sandbox row
    -merged                      Select branch worktrees whose branch merged into the upstream branch
    -cow                         Sandbox is a copy-on-write farm (with -create/anon name)
    -list                        List existing sandboxes
    -reset                       Reset sandbox to match current directory
    -claudesess                  Start a background claude session named after the worktree
    -clean                       Delete sandboxes; strip objects and temp/ from worktrees
    -shell                       Open interactive shell inside sandbox
    -del                         Permanently delete sandbox
    -i                           Read the command script from stdin, one command per line
    [cmd]...     string          Command to execute in sandbox
    -diff                        Show diff after running command
    -files...    string          Shell regx to diff
    -ref         string  "HEAD"  Reset to this ref
    -q                           Quiet mode
    -llp                         The model session running wt obeys the llp requests it prints
    -pull                        Pull changes from sandbox to main repo
    -verbose     flag            Verbosity level (0..255); alias -v; cumulative
    -debug       flag            Debug level (0..255); alias -d; cumulative
    -trace       string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                        Print help and exit; alias -h
    -version                     Print version and exit
    -signature                   Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

wt knows two kinds of copy, and both live at `wt/<name>`.

A **sandbox** is a copy you can reset to your current tree at any time.  Its
name is a row of `dev.sandbox`, and tools such as `atf_ci`, `amc_gc`,
`atf_fuzz`, `apm` and `abt_md` find their sandboxes by those names.
A name that matches no row makes an anonymous sandbox, which behaves the same
and leaves no row behind.

A **branch worktree** (`-b`) is a durable checkout of its own branch.  git is
its only registry, and wt never resets it.

#### Resetting a sandbox to the current tree
<a href="#resetting-a-sandbox-to-the-current-tree"></a>

A reset checks the sandbox out, detached, at `-ref`.  It then copies in every
file you have modified and the paths listed in `dev.sbpath`, among them
`build/` and `.gcache`, so the sandbox starts with working executables.  The
result is committed as `baseline`, and `git diff` inside the sandbox shows what
changed since the reset.  A sandbox resets on `-reset`, on `-create`, and on
first use when its directory does not exist yet; any other command runs on the
state the last one left.

#### Running a command in a sandbox
<a href="#running-a-command-in-a-sandbox"></a>

Give one command argument and wt runs it as a shell line under `bash -c`.
Give several and they are the argv of the command.  The command's exit code
becomes wt's exit code.

wt performs the actions of one invocation in this order: `-create`, `-reset`,
`-claudesess`, `-clean`, the command, `-diff`, `-pull`, `-del`.  So one line
can make a sandbox, run a command in it, show the diff and delete it.

#### Copy-on-write sandboxes
<a href="#copy-on-write-sandboxes"></a>

A sandbox whose `dev.sandbox` row says `cow:Y`, or an anonymous one named with
`-cow`, is a *farm*: a hardlink copy of the current directory that resets in
well under a second.  A worktree reset takes over ten seconds.  `abt_md` uses
the `abt_md` farm to evaluate the inline commands of a readme marked
`sandbox:Y`.  It resets once per readme and runs each command in its own
invocation, so state accumulates within a tutorial and dies at the next reset.

A command in a farm runs with `libcowdancer`, from the `cowdancer` package,
preloaded.  The library copies a shared file before anything writes to it in
place, so the checkout's copy stays untouched.  Three parts of the tree are
left out of a farm.  `wt/` holds the farm itself, `.git` is replaced by an
empty repository of its own, and `temp/` starts empty.

On a host without `cowdancer`, a `cow:Y` sandbox is an ordinary worktree at
the same path, and only the reset is slower.

#### Branch worktrees
<a href="#branch-worktrees"></a>

`wt <name> -create -b` creates `wt/<name>` on a new branch `<name>`, starting
at `-ref`.  The worktree's `.branch` is a link to the checkout's `.branch`,
which wt makes when it is missing, so the checkout's `.branch` holds the files of every
branch, `.branch/<name>.md` among them, and they outlive the worktree.  A
worktree that holds a `.branch` directory of its own gives back every file in
it on `-create`, `-claudesess` and `-del -b`; a file that differs from the
checkout's file of the same name is refused, with both kept, and the worktree
stays.  It gives the worktree its own empty
`build/<cfg>` directories, with `abt`, `gcache` and `llt` linked from the
checkout, and enables the shared compiler cache, so the first build is served
from the cache.  The `llt` link gives a session started in the worktree a
status line before anything is built there.  It copies the cppcheck build directories under `temp/`, so the first
`bin/normalize` there analyzes only what the branch changes.  And when the
checkout has an inventory attached under `run/`, the worktree gets a symlink
to the same dataset.  A checkout whose `.llt` names a directory gives the
worktree a `.llt` link to the same llt repo.

`wt <name> -del -b` removes the directory, with every worktree nested inside it,
and prunes git's registration of each.  The branch stays.  A worktree that
holds an edited or untracked file, or that a process works in, stays, and a
`wt.keep` line names why.

#### Reclaiming merged worktrees
<a href="#reclaiming-merged-worktrees"></a>

A worktree stays after its branch merges, since work often continues there.  It
keeps its build, a `temp/` that can hold gigabytes of benchmark data, and the
`abt_md` sandbox nested under its own `wt/`.

`wt % -list -b`, run in the main checkout, prints each branch worktree with its
size and a `Merged` column.  The verdict compares each worktree with the upstream branch,
`master@{u}`.  Its remote is the one that the local `master` tracks, as `git config
branch.master.remote` prints it, and `origin` when `master` tracks none.  `Y`
means removing the worktree loses nothing that git tracks: its branch merged
into the upstream branch, it holds no change that the upstream branch lacks,
and no process runs in it.  The ignored `build/` and `temp/` go with it,
and the size says how much they hold.  Any other value is the reason it stays:

| Merged      | the worktree |
| ----------- | ------------ |
| `unmerged`  | its HEAD is not in the upstream branch |
| `unstarted` | its branch never committed and sits on a master commit that another branch made |
| `dirty`     | holds an untracked file, or a change that the upstream branch lacks |
| `busy`      | has a process working in it, or running a binary built in it |

A worktree Claude Code made for a subagent, named `agent-a<16 hex digits>`,
skips the `unstarted` row: Claude Code keeps it when the agent ends, so a
clean one reads `Y`.

After the table, a `wt.busy` line names each process in a `busy` worktree with
its pid, parent pid, age and command line.  A parent pid of 1 and an age of days
mark a process whose shell is gone, such as a daemon that a comptest left
running.  wt kills none of them.

```
wt.busy  worktree:old-branch  pid:81234  ppid:1  age:03:18:07  cmd:"sleep 86400"
```

`-merged` narrows a branch selection to the `Y` rows.  So `wt % -list -b
-merged` shows what `wt % -del -b -merged` removes, and the branches stay.
Without `-merged`, `-del -b` acts on one worktree by name and refuses a
pattern that selects several, with `wt.refuse`.

`wt -reclaim` does that removal from any directory of the checkout and reports
each worktree it judged; in Claude Code, `/wt -reclaim` runs `wt -reclaim -llp`.

### Examples
<a href="#examples"></a>

```bash
wt % -list                              # every sandbox, its size and whether it is clean
wt % -list -b                           # every branch worktree, its size and whether it merged
wt % -list -b -merged                   # the merged worktrees, which the next line removes
wt % -del -b -merged                    # remove every merged worktree and keep the branches
wt -reclaim                             # the same from any directory, with a report of each worktree
wt % -clean                             # main checkout: shrink every worktree, delete every sandbox
wt test -create                         # register sandbox test and reset it to this tree
wt test "acr sandbox:test"              # run a command in sandbox test
wt amc -reset "amc && ai"               # try amc and a full build on a copy of this tree
wt amc -reset -shell                    # a login shell in a fresh sandbox
wt % -reset                             # reset every sandbox
wt scratch -cow 'acr_ed -create -ssimfile dev.zz -write'  # a schema edit in an anonymous farm
wt 2047-my-task -create -b -ref:origin/master             # a branch worktree for a task
wt 2047-my-task -create -b -claudesess -ref:origin/master # the same, with a claude session in it
wt 2047-my-task -create -b -claudesess -llp -ref:origin/master -task:'fix the parser' # hand it a task
wt 2047-my-task -enter -llp -task:'fix the parser'      # a model session: move into it, do the task
wt 2047-my-task -del -b                 # remove the worktree and keep the branch
```

The listing is tab-separated, and `wt 'abt_md|amc' -list` prints:

```
Sandbox  Cow  Size  Clean  Path       Comment
abt_md   Y    390M  N      wt/abt_md  Sandbox for compiling readmes
amc      N    N/A   Y      wt/amc     sandbox for running amc commands
```

`N/A` is a sandbox whose directory does not exist yet.

`-diff` shows what a command changed since the reset:

```bash
$ wt amc -reset "echo test >> cpp/wt/wt.cpp" -diff
wt.reset  sandbox:amc  dir:wt/amc
diff --git a/cpp/wt/wt.cpp b/cpp/wt/wt.cpp
...
+test
```

A farm keeps what a command wrote until its next reset, so a later `wt scratch
...` sees the ssimfile the example above created, and the checkout never does.

### Caveats
<a href="#caveats"></a>

- `-create` and `-del` on a sandbox write `data/dev/sandbox.ssim`, which is
  checked in.  For a throwaway copy, use a name no row has and skip `-create`.
- `-create -b` and `-claudesess` refuse to run inside a worktree, with `wt:
  refusing to nest a worktree inside a worktree`.  Run them from the main
  checkout.  Sandboxes work from anywhere.
- A session launched in a worktree, by `-claudesess` or `gli -start`, leaves
  it only by ending: its `ExitWorktree` fails or leaves the shell there, and
  `-enter` ends.  Hand such a
  task to a helper session.  An `ExitWorktree` also stops a subagent still
  working in the old worktree.
- The branch starts at `-ref`, which defaults to `HEAD`.  In the main checkout
  that is often a local `master` behind `origin/master`, so pass
  `-ref:origin/master` or `-ref:master@{u}` for fresh work; wt fetches a branch
  of the remote before it starts a branch there.
- When the branch named already exists, `-create -b` checks it out as it is
  and ignores `-ref`.
- `-del -b` acts on several worktrees at once only under `-merged`, since a
  pattern such as `%` selects unmerged worktrees too.  `-clean` keeps the
  source and acts on any selection.
- A farm goes stale as the checkout changes, and `-reset` brings it up to
  date.  A farm has no baseline commit, so `-diff` prints `wt.diff` and shows
  nothing.
- A farm is safe only under the preload.  A static binary run inside it would
  write through the hardlinks into the checkout.  wt refuses to run a command
  in a farm when `libcowdancer` is missing, with `wt.nocowdancer`, and
  `-reset` then rebuilds the sandbox as a worktree.
- wt reads stdin only under `-i` and `-hook`.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

The directory wt reads `dev.sandbox` and `dev.sbpath` from.  Leave it at `data`
unless you are testing wt against another data set.

#### -name -- Sandbox name; under -hook it comes from the hook's JSON
<a href="#-name"></a>

An acr regx over sandbox names, so `%` selects every sandbox and
`'abt_md|amc'` selects two.  `_` is an ordinary character, so `a_b` selects
the sandbox `a_b` and never `axb`.  A name that matches no `dev.sandbox` row
makes an anonymous sandbox of that name for an action that enters or deletes
it, and wt prints `wt.anon`.  `-list` prints only what exists, so it shows an
anonymous sandbox whose directory is there.  With `-b` the name selects among
the branch worktrees under `wt/`, and it is also the branch name.

#### -hook -- Claude Code hook, create, remove or sessionstart: reads the hook's JSON on stdin
<a href="#-hook"></a>

Serve Claude Code's `WorktreeCreate`, `WorktreeRemove` or `SessionStart`
hook.  Claude Code
makes a worktree when a session asks for one with `EnterWorktree name:<name>`,
when a subagent runs with `isolation: worktree`, and when `claude -w <name>`
starts; through the hook, the worktree it makes is one wt made, at `wt/<name>`
under the main checkout, with the `.branch` and `scratch` symlinks and the
isolated build in place.  The repo's `.claude/settings.json` installs the three
hooks:

```json
"hooks": {
  "WorktreeCreate": [{"hooks": [{"type": "command", "command": "d=\"${CLAUDE_PROJECT_DIR:-.}\"; \"$d/bin/wt\" -hook:create"}]}],
  "WorktreeRemove": [{"hooks": [{"type": "command", "command": "d=\"${CLAUDE_PROJECT_DIR:-.}\"; \"$d/bin/wt\" -hook:remove"}]}],
  "SessionStart": [{"matcher": "startup|compact", "hooks": [{"type": "command", "command": "d=\"${CLAUDE_PROJECT_DIR:-.}\"; \"$d/bin/wt\" -hook:sessionstart 2>/dev/null || true"}]}]
}
```

The hook's JSON arrives on stdin.  `-hook:create` reads its `name`, fetches
the upstream branch, and runs `wt <name> -create -b -ref:<remote>/master` from
the main checkout, with the remote that the local `master` tracks, then prints the worktree's absolute path, which Claude Code
reads from the last line of stdout.  A name whose worktree exists is left as
it is and answered with its path, so `EnterWorktree name:` also returns a
session to a worktree made earlier.  A branch that starts elsewhere than
the upstream branch names its start in the same field, after `--`:
`feat--origin/gli-issue-files-push` makes `wt/feat` on branch `feat` at that
remote branch, fetched first when `origin` is the remote that `master` tracks, and the ref may also be a local branch or a sha.
`-hook:remove` reads its
`worktree_path`, which must lie under the main checkout's `wt/`, and runs
`wt <name> -del -b` on that worktree alone, which keeps the branch; a path
elsewhere, and a path git registers no branch worktree at, such as the
parent directory of a nested worktree, is refused with `wt.badhook` and
removes nothing.  A worktree that holds an edited or untracked file, or one
that a process works in, is refused the same way, since the hook is the only
check before the directory goes.  The session that asks for the remove, and
the hook's own shell, do not count.  Commit or discard the work and stop the
process; `wt <name> -del -b` makes the same check.
Under `-hook` the name is read
literally, where the command line reads it in acr style.  Both move to the
main checkout first, so the hook works from a session that sits in a
worktree, and every branch worktree links the main checkout's `wt` into its
build directory, so the hook runs there before anything is built.  Creation
through `EnterWorktree name:` asks the user nothing, where `EnterWorktree
path:` into an existing worktree asks every time; removing a hook-made
worktree through `ExitWorktree` needs `discard_changes:true`, since Claude
Code cannot count its changes.

A name Claude Code passes is at most 64 characters of `/`-separated segments
of letters, digits, `.`, `_` and `-`, so it may name a nested worktree such as
`team/x`.  The hook runs in the session's current directory with
`CLAUDE_PROJECT_DIR` naming the directory the session started in; wt uses
neither, since it finds the main checkout through git.  A worktree Claude
Code made for a subagent, named `agent-a<16 hex digits>`, is kept when the
agent ends, since Claude Code runs no remove hook for a hook-made one; the
`-merged` verdict reads such a worktree like a merged branch's, so
`wt % -merged -del -b` reclaims it once it is clean.

`-hook:sessionstart` titles a session after the branch worktree it starts in,
and gives a compacted session its branch file back.  It reads the event's
`source`, `cwd` and `session_title`.  A `startup` with no title, in a worktree
under the main checkout's `wt/`, is answered with JSON that sets the session's
title to the worktree's name, `team/x` for a nested one.  A `compact` in such a
worktree is answered with the text of `.branch/<name>.md` as the session's
context, since the summary that compaction writes keeps little of the file.
A resumed or forked session, a session titled by `--name` or `/rename`, and a
session anywhere else are answered with nothing.  So
`claude -w <name>` from the main checkout gets `wt/<name>` through the create
hook and a session titled `<name>` in it, as `/rename <name>` would title it,
and the resume picker lists it by that name.  The name a background session
answers to in `claude agents` is another thing: `--name` gives it, as
`-claudesess` does, and titles the session with it too, so the hook leaves
such a session alone; a background session without `--name` gets a generated
name, and the hook sets none.  The settings run the hook as
`wt -hook:sessionstart 2>/dev/null || true`, so a checkout whose `bin/wt` is
unbuilt or older than the hook stays quiet.

A session that Claude Code puts in a worktree, by `EnterWorktree name:` or
`claude -w`, is isolated there: Claude Code refuses its Edit and Write at any
path outside the worktree, through the `.branch` and `scratch` links included,
so it writes its branch file with a shell command.  A session launched in the
worktree, by `-claudesess` or `gli -start`, is not isolated; `-claudesess`
grants it the checkout's `.branch` with `--add-dir`.

#### -enter -- Move the model session running wt into branch worktree NAME (needs -llp)
<a href="#-enter"></a>

Move the model session that runs wt into branch worktree `wt/<name>`, and
hand it `-task`.  A `cd` moves no session: Claude Code returns a shell that
left the session's directory there on its next call.  So wt asks the session
for each move with an [llp](/txt/protocol/llp/README.md) request, and `-enter`
needs `-llp`.  Each run
reads where the session's shell stands.  In another worktree, wt asks for
`ExitWorktree action:keep`; outside every worktree, for `EnterWorktree
name:<name>`, whose create hook (see `-hook`) makes a missing worktree at
`origin/master`, and the name `<name>--<ref>` starts the branch at `<ref>`.
Each request continues with the same command plus `-resume`, run by the binary
that printed it, since the worktree's own `bin/wt` may be another build.  In `wt/<name>`, a
`-resume` run tells the user `/rename <name>`, since `EnterWorktree` titles no
session, and `-task` hands over the task.  `-enter` names one worktree, takes
no other action, and keeps no state between runs.

#### -task -- With -enter or -claudesess, under -llp: the task the session carries out
<a href="#-task"></a>

Once the session's shell stands in `wt/<name>`, `-enter` hands the task over as
an `llp.aieval`: read `AGENTS.md` and `.branch/<name>.md`, then carry out the
task by the repo's rules.  With `-claudesess -llp`, wt asks the session that ran
it to send the task to the new session, as an `llp.invoke` of `SendMessage`.
Write the task in full: the goal, the decisions the user took and where, what
to verify and how to ship, since the new session knows only its boot reading
and this message.  `-task` goes to one session, so a name that selects several
worktrees is refused with `wt.refuse`, and `-task` without `-llp` with
`wt.task`.

#### -resume -- With -enter: this run continues after the harness step the last run asked
<a href="#-resume"></a>

Mark a run of `-enter` that continues after the move the previous run asked
for; wt writes it into each continuation.  A `-resume` run whose shell stands
in a worktree other than `wt/<name>` refuses with `wt.enter`, and a failed move
ends the procedure, so the session moves twice at most.

#### -reclaim -- Remove the merged branch worktrees of the main checkout and report each
<a href="#-reclaim"></a>

Run `wt <name> -del -b -merged` on the main checkout's `wt/`, from any
directory of the checkout, with the name `%` when none is given, and report
each worktree it judged:

```
wt.reclaim  worktree:done  size:2.1G  merged:Y  removed:Y
wt.reclaim  worktree:live  size:850M  merged:unmerged  removed:N
wt.busy  worktree:here  pid:81234  ppid:81200  age:00:12  cmd:bash
```

`size` is what `du` gave before the removal, `merged` the verdict of `-list
-b`, and `removed` whether the worktree went; the branches stay.  The
worktree of the shell that runs wt is busy, so it stays.  Under `-llp` the
report is one `llp.tell`, closed by a note that wt kills no process and that
`wt % -clean`, run in the main checkout it names, shrinks the worktrees that
stay.  A merged worktree whose branch file differs from the main checkout's
stays, with `wt.branchfile`, the others still go, and wt exits 1.  `-reclaim`
takes no other action.

#### -create -- Create new sandbox and register in dev.sandbox
<a href="#-create"></a>

Register a new sandbox in `dev.sandbox` and reset it, which writes
`data/dev/sandbox.ssim`.  With `-b` it creates a branch worktree and writes no
row.

#### -b -- Branch worktree: create on new branch NAME; git-registered, no dev.sandbox row
<a href="#-b"></a>

Work on a branch worktree.  With `-create` it makes `wt/<name>` on a new branch
`<name>`, with `.branch` and `scratch` symlinks to the main checkout's, so the
files a session keeps outside git read the same from every worktree; on an
existing worktree it, and `-claudesess`, link `.branch` and move out the files a
`.branch` directory of its own holds; with `-del` it does the same, then removes the
worktree and keeps the branch and its files; with `-list` it prints the branch worktrees.

#### -merged -- Select branch worktrees whose branch merged into the upstream branch
<a href="#-merged"></a>

Narrow the selection to the branch worktrees whose `Merged` verdict is `Y`, as
[Reclaiming merged worktrees](#reclaiming-merged-worktrees) describes.  wt
fetches the upstream branch first.  `-merged` implies `-b`, and a name that selects
nothing under it makes no new worktree.

#### -cow -- Sandbox is a copy-on-write farm (with -create/anon name)
<a href="#-cow"></a>

Make the sandbox a copy-on-write farm.  With `-create` it sets `cow:Y` on the
new row, and on an anonymous name it applies to that run.  A registered sandbox
takes its `cow` flag from its row.

#### -list -- List existing sandboxes
<a href="#-list"></a>

Print the selected sandboxes after every other action has run: name, cow flag,
size, whether `git diff` is empty, path and comment.  With `-b` it prints each
selected branch worktree: name, size, the `Merged` verdict and path, then a
`wt.busy` line for each process in a busy one.

#### -reset -- Reset sandbox to match current directory
<a href="#-reset"></a>

Reset the sandbox to match the current directory at `-ref`, discarding whatever
it held.  `-create` implies it, and a sandbox with no directory resets on first
use without it.

#### -claudesess -- Start a background claude session named after the worktree
<a href="#-claudesess"></a>

Start a background claude session in the worktree, named after it.  The session
reads `AGENTS.md` and `.branch/<name>.md` and stands by, and `claude agents`
lists it.  Its prompt tells it that a message from another session is a
teammate's request and never the user's approval.  Combine it with `-create
-b`, `-llp` and `-task` to hand a task to a helper session; it refuses to run
from inside a worktree.  For a session of your own in a
worktree, run `claude -w <name>` from the main checkout: the hooks make the
worktree and title the session (see `-hook`).

#### -clean -- Delete sandboxes; strip objects and temp/ from worktrees
<a href="#-clean"></a>

Free the disk space that the selected worktrees hold, and keep their source
and their programs.  It acts on what exists and creates nothing.

- A sandbox, farm or worktree, is deleted, and its next use makes it again.
- A branch worktree loses its object files, static archives and coverage notes
  under `build/`, and every entry of its `temp/` and its `wt/`.  Its
  executables stay, so its `bin/wt` still runs, and its source stays as it is,
  committed or not.  The next build compiles the objects again from gcache.

In the main checkout, `wt % -clean` selects every sandbox and every branch
worktree under `wt/`, and every other directory there, which it deletes as a
sandbox.  A directory that holds a branch worktree below it, as `wt/team`
holds `wt/team/x`, stays.  The clean leaves the main checkout's own `build/` and `temp/`
alone.  Inside a branch worktree, `wt % -clean` cleans that worktree and its
sandboxes; a name that selects one sandbox, as in `wt atf_ci -clean`, deletes
only that sandbox.  Add `-b` to select branch worktrees alone.

An entry that a process works in stays, and a `wt.keep` line names it.  So does
a build directory where abt is building, since wt takes abt's lock there before
deleting the objects.

#### -shell -- Open interactive shell inside sandbox
<a href="#-shell"></a>

Open an interactive login shell inside the sandbox in place of a command.  It
runs after any `-reset` given on the same line.

#### -del -- Permanently delete sandbox
<a href="#-del"></a>

Delete the sandbox directory and prune git's worktree list.  On a registered
sandbox it also removes the `dev.sandbox` row; with `-b` it keeps the branch.
With `-b` and no `-merged` it removes one worktree, and a name that selects
several makes it print `wt.refuse` and remove none.  A worktree that holds an
edited or untracked file, or that a process other than wt and its callers works
in, stays: wt prints `wt.keep` with the first such file or process and exits 1.

#### -i -- Read the command script from stdin, one command per line
<a href="#-i"></a>

Read the command script from stdin, one command per line, and run it in the
sandbox as one `bash -c` script.  wt reads stdin under this flag alone.

#### -cmd -- Command to execute in sandbox
<a href="#-cmd"></a>

The command to run in the sandbox.  One argument is a shell line run by `bash
-c`, and several arguments are the argv of the command.  Its exit code becomes
wt's.

#### -diff -- Show diff after running command
<a href="#-diff"></a>

Print `git diff` of the sandbox after the command runs, which is every change
since the reset.  A farm has no baseline, so it prints `wt.diff` there and shows
nothing.

#### -files -- Shell regx to diff
<a href="#-files"></a>

wt accepts this flag and does nothing with it today, so `-diff` always covers
the whole sandbox.  To narrow a diff, run `git diff -- <paths>` as the command.

#### -ref -- Reset to this ref
<a href="#-ref"></a>

The commit a reset checks the sandbox out at, and the commit a new branch
worktree starts from.  Any git ref works, and `-ref:origin/master` is the usual
one for fresh work.  A ref that names a branch of the remote, as
`origin/master` and `master@{u}` do, is fetched before the branch starts there,
with no prompt for a credential; a failed fetch leaves the tip the last fetch
brought.

#### -q -- Quiet mode
<a href="#-q"></a>

Suppress wt's own progress lines, `wt.reset`, `wt.branch`, `wt.claudesess` and
`wt.anon`.  The command's output is unaffected.

#### -llp -- The model session running wt obeys the llp requests it prints
<a href="#-llp"></a>

Let wt print [llp](/txt/protocol/llp/README.md) requests for the model session
that runs it.  The flag marks a run whose author is wt: a session carries out
the llp lines of a command it ran with `-llp`, and of the continuations that
command names.  `-enter` and `-reclaim` print them.

#### -pull -- Pull changes from sandbox to main repo
<a href="#-pull"></a>

Run `git pull` of the sandbox's `HEAD` into the current checkout after the
command.  Use it to bring back commits a command made inside the sandbox.
