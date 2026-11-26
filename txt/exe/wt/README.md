## wt - Manage branches and their worktrees: list, create, prune, delete
<a href="#wt"></a>

wt manages the local branches of a repository and their worktrees.  Use a
worktree to work on a task on its own branch, and `wt -prune` to remove the
idle worktrees and the branches whose work has landed.  A scratch copy of your
tree, to run a command against, is a [sandbox](/txt/exe/sandbox/README.md).  wt
runs its commands one after another, and `-verbose` echoes each as it runs.

### Syntax
<a href="#syntax"></a>
```usage
wt: Manage branches and their worktrees: list, create, prune, delete
Usage: wt [[-name:]<regx>] [options]
    OPTION       TYPE    DFLT    COMMENT
    -in          string  "data"  Input directory or filename, - for stdin
    [name]       regx    ""      Branch name, an acr regx; under -hook, from the hook's JSON
    -hook        string  ""      Claude Code hook, create, remove or sessionstart: reads the hook's JSON on stdin
    -llp                         Enable printing of llp requests
    -enter                       (with -llp) Move the model session running wt into branch worktree NAME
    -task        string  ""      (with -llp, -enter or -claudesess) The task the session carries out
    -resume                      (with -llp, -enter) This run continues after the harness step the last run asked
    -create                      Create the worktree wt/NAME, on a new or an existing branch
    -list                        List the selected branches, the default action; the name defaults to %
    -size                        (with -list) Report the disk usage of each worktree, as du measures it
    -verdict                     (with -list) Judge whether each branch merged and its worktree is idle
    -f           enum    table   (output) Format of -list: an aligned table, or one ssim tuple per row (table|ssim)
    -claudesess                  Start a background claude session in the worktree, named after it
    -prune                       Remove idle worktrees and delete merged branches
    -del                         Delete the branch and its worktree, whatever they hold
    -ref         string  "HEAD"  Starting point for the new branch
    -q                           Quiet mode
    -verbose     flag            Verbosity level (0..255); alias -v; cumulative
    -debug       flag            Debug level (0..255); alias -d; cumulative
    -trace       string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                        Print help and exit; alias -h
    -version                     Print version and exit
    -signature                   Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

Each row of wt is a branch: a local branch of the repository other than
`master`.  A branch may have a worktree, a durable checkout of the branch that
git registers under `wt/` of the main checkout, at `wt/<name>`; the name of a
branch is the path of its worktree below `wt/`.

wt creates a worktree for a new or an existing branch, lists branches with
their worktrees, and deletes a branch with its worktree.  The name selects
branches.  wt runs in the main checkout from any checkout of the repository,
so every checkout lists the same branches, and a worktree nests in no other
checkout.  A branch that a worktree outside `wt/` checks out, such as the main
checkout's own, is no row.  A directory under `wt/` that git registers as no
branch worktree belongs to no branch.

wt performs the actions of one invocation in this order: `-create`,
`-claudesess`, `-prune` or `-del`, and `-list` last.  `-create` and `-claudesess`
check out a branch with no worktree into `wt/<name>`.

#### Listing branches
<a href="#listing-branches"></a>

`wt` prints a `wt.Branch` row for each selected branch: its name and its
worktree, empty when it has none.  It reads one `git worktree list` and one `git for-each-ref`, so it
answers in milliseconds on a checkout with hundreds of branches.  Two enrichments cost
more: `-size` adds the disk usage `du` measures, and `-verdict` adds the
verdict of [Pruning worktrees and branches](#pruning-worktrees-and-branches).
`-f:table`, the default, prints aligned tables, and `-f:ssim` prints each tuple
as soon as wt has judged and measured it.

```
$ wt 'fix%' -size
NAME     WORKTREE     SIZE  MERGED
fix-a    wt/fix-a     2.1G  -
fix-b    -            N/A   -
```

`N/A` is a branch with no worktree.

#### Branch worktrees
<a href="#branch-worktrees"></a>

`wt <name> -create` creates `wt/<name>` on a new branch `<name>`, starting
at `-ref`; on an existing branch it checks the branch out as it is.  The
worktree's `.branch` is a link to the checkout's `.branch`,
which wt makes when it is missing, so the checkout's `.branch` holds the files of every
branch, `.branch/<name>.md` among them, and they outlive the worktree.  A
worktree that holds a `.branch` directory of its own gives back every file in
it on `-create`, `-claudesess` and `-del`; a file that differs from the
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

`wt <name> -del` removes the directory, with every worktree nested inside it,
prunes git's registration of each, and deletes the branch, whatever they hold:
unmerged commits, uncommitted files, a process working there.  It prints the sha
the branch held, as `git branch -D` does: `wt.del  name:x  worktree:wt/x  branch:x  was:abc1234`,
so `git branch x abc1234` brings the commits back.  A name that selects no
branch refuses with `wt.nomatch`.

#### Pruning worktrees and branches
<a href="#pruning-worktrees-and-branches"></a>

A worktree stays after its branch merges, since work often continues there.  It
keeps its build, and a `temp/` that can hold gigabytes of benchmark data and
the sandboxes its tools reset.  Its branch stays too, and so do
local branches whose worktrees went some other way.  `wt -prune` removes what
git holds elsewhere:

- a worktree that is idle: it holds no untracked file and no edit the upstream
  branch lacks, and no process works in it.  Its branch stays, and `wt <name>
  -create` checks it out again.
- a branch that merged, once its worktree is gone or when it has none.  A
  branch that never committed sits on an upstream commit, so it merged too.

The verdict (`-verdict`) shows both judgments.  It compares the branch with the
upstream branch, `master@{u}`.  Its remote is the one that the local `master`
tracks, as `git config branch.master.remote` prints it, and `origin` when
`master` tracks none.  A branch merged when its tip is in the upstream branch,
or when rebasing it onto the upstream branch would leave no diff, as after a
squash or a rebase on the server; `git merge-tree` computes that rebase without
a worktree.  The merge takes seconds on an old branch, so wt runs it only for a
branch that an upstream commit made since the fork names in its footer,
`closes #<iid> (<branch>)`.  A branch landed without such a footer reads `N`
and stays.

| column   | value   | the branch or worktree |
| -------- | ------- | ---------------------- |
| `merged` | `Y`     | the upstream branch holds its change |
| `merged` | `N`     | holds a change the upstream branch lacks |
| `idle`   | `Y`     | removing the worktree loses nothing git lacks |
| `idle`   | `dirty` | holds an untracked file or an unlanded edit |
| `idle`   | `busy`  | has a process working in it |

- `idle` is empty for a branch with no worktree.
- `busy`: a process works in the directory, or runs a binary built there.
  A session that runs `wt -prune` from a worktree keeps that worktree busy.

After the rows, a `wt.busy` line names each process in a `busy` worktree with
its pid, parent pid, age and command line.  A parent pid of 1 and an age of days
mark a process whose shell is gone, such as a daemon that a comptest left
running.  wt kills none of them.

```
wt.busy  worktree:old-branch  pid:81234  ppid:1  age:03:18:07  cmd:"sleep 86400"
```

`-prune` prints a `wt.del` line per removal; a kept worktree or branch prints
nothing and is no failure.

```
$ wt -prune
wt.del  name:done  worktree:wt/done  branch:done  was:3f2a91c
wt.del  name:wip  worktree:wt/wip
wt.del  name:old  worktree:""  branch:old  was:77d0e4b
```

### Examples
<a href="#examples"></a>

```bash
wt                                      # every branch and its worktree, in milliseconds
wt -verdict -size                       # every branch, its worktree's size, whether it merged and is idle
wt -verdict -f:ssim                     # the same as ssim tuples, each as soon as it is judged
wt -prune                               # remove idle worktrees, delete merged branches
wt 2047-my-task -create -ref:origin/master                # a branch worktree for a task
wt 2047-my-task -create -claudesess -ref:origin/master    # the same, with a claude session in it
wt 2047-my-task -create -claudesess -llp -ref:origin/master -task:'fix the parser' # hand it a task
wt 2047-my-task -enter -llp -task:'fix the parser'      # a model session: move into it, do the task
wt 2047-my-task -del                    # delete the worktree and its branch, printing its sha
```

### Caveats
<a href="#caveats"></a>

- A session launched in a worktree, by `-claudesess` or `gli -start`, leaves
  it only by ending: its `ExitWorktree` fails or leaves the shell there, and
  `-enter` ends.  Hand such a
  task to a helper session.  An `ExitWorktree` also stops a subagent still
  working in the old worktree.
- The branch starts at `-ref`, which defaults to `HEAD`, read in the checkout
  wt starts in, a branch worktree's own included.  In the main checkout
  that is often a local `master` behind `origin/master`, so pass
  `-ref:origin/master` or `-ref:master@{u}` for fresh work; wt fetches a branch
  of the remote before it starts a branch there.
- When the branch named already exists, `-create` checks it out as it is
  and ignores `-ref`.
- `-del` acts on one branch named exactly, since a pattern such as `%` selects
  unmerged branches too; a pattern prints the commands, and `| bash` runs
  them.  `-prune` acts on a pattern, since it removes only what git holds
  elsewhere; git-ignored files in a worktree, such as `build/` and `temp/`, go
  with it.
- wt reads stdin only under `-hook`.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

The directory of the ssim database.  wt reads no table from it.

#### -name -- Branch name, an acr regx; under -hook, from the hook's JSON
<a href="#-name"></a>

An acr regx over branch names, so `%` selects every branch and
`'fix-a|fix-b'` selects two.  `_` is an ordinary character, so `a_b` selects
the branch `a_b` and never `axb`.  A branch's name is the path of its worktree
below `wt/`.  `-list`, `-prune` and `-del` select `%` when no name is given.  A
run that names no action lists, so `wt` alone lists every branch.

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
the upstream branch, and runs `wt <name> -create -ref:<remote>/master` from
the main checkout, with the remote that the local `master` tracks, then prints the worktree's absolute path, which Claude Code
reads from the last line of stdout.  A name whose worktree exists is left as
it is and answered with its path, so `EnterWorktree name:` also returns a
session to a worktree made earlier.  A branch that starts elsewhere than
the upstream branch names its start in the same field, after `--`:
`feat--origin/gli-issue-files-push` makes `wt/feat` on branch `feat` at that
remote branch, fetched first when `origin` is the remote that `master` tracks, and the ref may also be a local branch or a sha.
`-hook:remove` reads its
`worktree_path`, which must lie under the main checkout's `wt/`, and runs
`wt <name> -prune` on that worktree alone: it removes the worktree, and
deletes its branch only when the branch merged, since nobody reads the hook's
output to bring a deleted branch back.  An unmerged branch stays, with its
commits, and `wt -list` shows it with no worktree.  A path elsewhere, a path
git registers no branch worktree at, such as the parent directory of a nested
worktree, and a branch with no worktree are refused with `wt.badhook` and
remove nothing.  A worktree that holds an edited or untracked file, or one
that a process works in, is refused the same way.  The session that asks for
the remove, and the hook's own shell, do not count.  Commit or discard the work
and stop the process, or delete it with `wt <name> -del`.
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
agent ends, since Claude Code runs no remove hook for a hook-made one;
`wt -prune` removes it once it is idle, with its branch once that merged.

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

#### -llp -- Enable printing of llp requests
<a href="#-llp"></a>

Let wt print [llp](/txt/protocol/llp/README.md) requests for the model session
that runs it.  The flag marks a run whose author is wt: a session carries out
the llp lines of a command it ran with `-llp`, and of the continuations that
command names.  `-enter` and `-claudesess -task` print them.

#### -enter -- (with -llp) Move the model session running wt into branch worktree NAME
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

#### -task -- (with -llp, -enter or -claudesess) The task the session carries out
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

#### -resume -- (with -llp, -enter) This run continues after the harness step the last run asked
<a href="#-resume"></a>

Mark a run of `-enter` that continues after the move the previous run asked
for; wt writes it into each continuation.  A `-resume` run whose shell stands
in a worktree other than `wt/<name>` refuses with `wt.enter`, and a failed move
ends the procedure, so the session moves twice at most.

#### -create -- Create the worktree wt/NAME, on a new or an existing branch
<a href="#-create"></a>

Create a worktree, as [Branch worktrees](#branch-worktrees) describes, on a
new branch or on an existing branch with no worktree.  A directory under `wt/`
that belongs to no branch, such as `wt/team` above `wt/team/x`, refuses with
`wt.notworktree`.

#### -list -- List the selected branches, the default action; the name defaults to %
<a href="#-list"></a>

Print a `wt.Branch` row for each selected branch after every other action has
run, as [Listing branches](#listing-branches) describes, then a `wt.busy` line
for each process in a busy worktree.  With no name, `-list` selects `%`.  A run
that names no other action lists, so `wt` lists every branch.

#### -size -- (with -list) Report the disk usage of each worktree, as du measures it
<a href="#-size"></a>

Add the disk usage of each branch's worktree, in `du`'s human-readable form, to
the rows of `-list`; `N/A` is a branch with no worktree.

#### -verdict -- (with -list) Judge whether each branch merged and its worktree is idle
<a href="#-verdict"></a>

Add each branch's verdict to the rows of `-list`, as
[Pruning worktrees and branches](#pruning-worktrees-and-branches) describes:
`merged` and `idle` say what `-prune` would remove.  wt fetches the upstream
branch first, and judges a row just before it prints it, so `-f:ssim` streams.

#### -f -- (output) Format of -list: an aligned table, or one ssim tuple per row
<a href="#-f"></a>

Print the rows of `-list` as aligned tables, the default, with one
table per row type and an empty cell printed as `-`, or with `-f:ssim` as ssim
tuples.  gli, glci and llt print their rows the same way.  Under `-f:ssim` each
row of `-list` prints as soon as wt has judged and measured it, and a table
prints once the last row is in.

```
$ wt -verdict -f:ssim
wt.Branch  name:done  worktree:wt/done  size:""  merged:Y  idle:Y
wt.Branch  name:old  worktree:""  size:""  merged:Y  idle:""
```

#### -claudesess -- Start a background claude session in the worktree, named after it
<a href="#-claudesess"></a>

Start a background claude session in the worktree, named after it.  The session
reads `AGENTS.md` and `.branch/<name>.md` and stands by, and `claude agents`
lists it.  Its prompt tells it that a message from another session is a
teammate's request and never the user's approval.  Combine it with `-create`,
`-llp` and `-task` to hand a task to a helper session.  For a session of your own in a
worktree, run `claude -w <name>` from the main checkout: the hooks make the
worktree and title the session (see `-hook`).

#### -prune -- Remove idle worktrees and delete merged branches
<a href="#-prune"></a>

Free the disk space and the branches that hold nothing git lacks, as
[Pruning worktrees and branches](#pruning-worktrees-and-branches) describes.
wt fetches the upstream branch first.  Each selected worktree that is idle
goes, its branch file back in the main checkout's `.branch`; each selected
branch that merged goes once its worktree is gone.  `wt -prune`, from any
checkout, prunes every branch; `wt <name> -prune` prunes one.  A worktree a
process works in stays, the session that runs wt included.  A `wt.del` line
names each removal; a worktree whose branch file differs from the main
checkout's stays, with `wt.branchfile`, and the run goes on and exits 1.

#### -del -- Delete the branch and its worktree, whatever they hold
<a href="#-del"></a>

Delete one branch with its worktree, merged or not, with any uncommitted work,
and with processes working in it: the worktree loses its directory and git's
registration.  A `wt.del` line names each deleted branch, its worktree, and the
sha the branch held, so `git branch <name> <sha>` brings it back.  A name that
is no single branch's name, a pattern or `%`, prints a single-branch `-del` per
selected branch and a `wt.print` note on stderr, and deletes nothing; `| bash`
runs them.  A name that selects none prints `wt.nomatch`.  The worktree gives
its branch file back to the main checkout's `.branch` first; one whose branch
file differs from the main checkout's stays, with `wt.branchfile`.

#### -ref -- Starting point for the new branch
<a href="#-ref"></a>

The commit a new branch worktree starts from.  Any git ref works, and `-ref:origin/master` is the usual
one for fresh work.  A ref that names a branch of the remote, as
`origin/master` and `master@{u}` do, is fetched before the branch starts there,
with no prompt for a credential; a failed fetch leaves the tip the last fetch
brought.

#### -q -- Quiet mode
<a href="#-q"></a>

Suppress wt's own progress lines, `wt.branch` and `wt.claudesess`.
