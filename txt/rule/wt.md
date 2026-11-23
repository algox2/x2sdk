## wt: Rules
<a href="#wt-rules"></a>

wt makes, resets and removes the sandboxes and branch worktrees under `wt/`,
and answers Claude Code's worktree and session hooks.  Its rules are
`dev.llrule` rows (`llrule wt`) and the comments of `cpp/wt/wt.cpp`; the usage
is in [/txt/exe/wt/README.md](/txt/exe/wt/README.md).  What follows is the
design decisions the source does not state.

### Decisions
<a href="#decisions"></a>

**A farm isolates writes with hardlinks and a preload.**  `abt_md` evaluates
the inline commands of a tutorial in a sandbox, and those commands need a
directory that looks exactly like the checkout and absorbs writes.  They need
no git history.  A git worktree costs a checkout of the whole tree plus a copy
of the build directory, which is over ten seconds per reset.  An overlayfs
mount would isolate writes with no preload, but mounting one needs privileges
the development containers do not grant.  A full physical copy also isolates
writes, and copying every data block takes over half a minute on a CI runner.
A hardlink farm built by `rsync --link-dest` costs directory entries and no
data blocks, and resets in well under a second.  Its limit is the limit of
`LD_PRELOAD`: only a dynamically linked program writing through libc is
intercepted.  Every tool in the repo qualifies, and so do the compilers and
linkers.

**A host without cowdancer gets a worktree, and a farm without the preload is
refused.**  A `cow:Y` sandbox falls back to an ordinary git worktree at the
same path, so the caller sees the same name and directory with a slower reset.
A directory holding `.ilist` is a hardlink farm, and wt refuses to run a
command there without `libcowdancer`, since an in-place write would reach the
checkout through the links.

**A farm's `.git` is a fresh empty repository.**  A command that stages files,
such as `acr_ed -create -target`, which runs `git add`, then works on a private
index and never touches the real one.  The farm therefore has no baseline
commit, so `-diff` is refused on it and `-clean` removes the farm.

**A branch worktree reads the datasets its checkout reads.**  A checkout keeps
each dataset it has attached under `run/`, which tools read by path.  `run/`
is gitignored, so without a link every query of a dataset in a fresh worktree
answers empty, and the first tool that needs one fails after the build is
done.  The checkout it was cut from already knows where each dataset is, so wt
links every entry of `run/` into `wt/<name>/run/`, resolved with `readlink -f`.  The resolved path serves both
forms an attached dataset takes, a symlink and a clone, and a checkout with
nothing attached leaves the worktree with nothing.  An entry the worktree
already holds is left alone, since a repository that tracks a `run/` of its
own, as one the review daemon clones may, checks the branch's files out
there.

**A branch worktree links `llt`, `wt` and `acr_dm` from its checkout.**
The repo's status line runs `bin/llt -status` in the directory a session was launched
in, and a fresh worktree has nothing built, so the session `-claudesess` starts
there would show an empty line until somebody built `llt`.  `-status`
prints only what the json Claude Code writes to its stdin says.  The binary
also loads the price list of the checkout it was built in, and `-status`
prints nothing from it, so the checkout's binary serves any worktree.  Claude
Code's worktree hooks run `bin/wt` of the same directory, and a session
launched in a fresh worktree would otherwise get no worktree at all, since
Claude Code makes none of its own once a hook is configured.  Git runs `acr_dm`
as the merge driver of every ssimfile, so a rebase in a fresh worktree would
otherwise fail the driver, and git would keep master's version of each ssimfile
with none of the branch's rows.  wt links `llt`, `wt` and `acr_dm` into
each `build/<cfg>` beside `abt` and `gcache`, which costs one symlink each where
a build would cost a minute on a cold cache.  A build inside the worktree
replaces a link with a file of its own.  The `wt.WireBuild` comptest checks the
set of links.

**A create of a worktree that exists enters it.**  Claude Code enters an
existing worktree by path only after asking the user, and no permission rule
turns that question off, where a worktree its create hook answers with is
entered with no question.  So the create hook answers an existing worktree
with its path and changes nothing in it, and `EnterWorktree name:` serves as
the one way a session moves between worktrees: it makes the worktree the
first time and returns to it after.  `wt <name> -enter -llp` asks the session
for it, after an `ExitWorktree` when the shell stands in another worktree.  A
fetch of the upstream branch sets a new branch's start, so an existing worktree
skips it.

**A subagent's worktree is reclaimed by the sweep.**  Claude Code makes a
worktree named `agent-a<16 hex digits>` for a subagent that runs with
`isolation: worktree`, and it keeps a hook-made one when the agent ends: it
runs no `WorktreeRemove` for it, and its own sweep skips it.  The hook at the
agent's end, `SubagentStop`, carries no worktree path, and a backgrounded
agent may be resumed after it, so wt removes nothing there.  Instead the
`-merged` verdict reads such a worktree like a merged branch's, so a clean one
with no commit of its own is `Y` and `wt % -merged -del -b` takes it, where
any other branch that never committed stays `unstarted`.

**The remove hook keeps uncommitted work and a busy worktree.**  Say an
agent edits a file in a worktree that the create hook made, then asks
`ExitWorktree` to remove it.  Claude Code records no head commit for a
hook-made worktree, so it cannot count the changes, and the remove needs
`discard_changes:true`.  That flag skips Claude Code's own checks and runs the
hook, so the hook is the only check.  The branch survives the remove, so only
an edited or untracked file is at risk, and the hook refuses while the
worktree holds one.  A build or a test the session left running there would
lose its directory, so the hook refuses while a process works inside, as the
`-merged` verdict does.

The scan for such a process leaves out wt and every process above it.
Claude Code runs the hook in the session's current directory, which is the
worktree itself, so the session and the hook's shell sit inside the worktree
they remove.  A scan that counted them refused every remove.  A process above
wt asked for the removal, so it has nothing there to lose.  The `-merged`
verdict counts them.  A session that runs `wt -reclaim` from inside its own
worktree asked to reclaim the merged worktrees, and its own directory is not
one it meant to give up; `-reclaim` acts on the main checkout's `wt/` from any
directory, so the session's worktree is the one it reads as busy.

**The main checkout's `.branch` holds every branch's files, and each worktree links to it.**
One directory lists the branches a person works on and outlives each worktree, as `.git`
holds every object of every worktree.  `-create -b` makes `wt/<name>/.branch` a relative
link to it, and `-del -b` leaves the files there.  A worktree holding a `.branch` directory
of its own gives back every file in it on `-create`, `-claudesess` and `-del -b`, and a
file whose text differs from the main checkout's is refused with both kept.  Claude Code
refuses an isolated session's Edit and Write through the link; such a session writes the
file with a shell command.

**A merged worktree goes on request, and its tip's footer says it merged.**
One host held 22 branch worktrees, and 18 of them sat on a commit already in
the upstream branch, with 42G of the host's 47G between them.  Removing each
worktree the moment its merge request merges would have kept that space free,
but work often continues in a worktree after the merge, and a session working
there would lose its directory.  So wt removes a worktree only when `-del`
names it, and `-merged` selects the worktrees whose removal loses nothing that
git tracks.  The ignored `build/` and `temp/` go with them, and `-list -b` shows
their size first.

`%` under `-b` selects every branch worktree, and `-del` discards each one's
uncommitted work.  So `-del -b` acts on several worktrees in one command only
under `-merged`, and refuses a wider selection with `wt.refuse`.  A rule that
refused any worktree with changes, as `git worktree remove` does, would also
refuse the review daemon, which removes each review worktree it made with
`wt <branch> -del -b`, and those worktrees would then pile up.

Git alone cannot tell a merged branch from one that never committed.  A branch
that `-create -b` cut from master, or that somebody reset onto master, also has
its HEAD in the upstream branch.  The project merges fast-forward, so a merged
branch's tip is its own commit, whose footer ends in `(<branch>)`.  The tip of
a branch that never committed is a master commit, and its footer names the
branch that made it.  Three of the 18 worktrees were such branches, and one of
them held the only copy of a benchmark's raw logs.  Whether the branch is still
on the remote adds nothing: once its own commit is in the upstream branch, its
work is there too.

The server is the remote that the local `master` tracks, and `origin` when
`master` tracks none.  A clone may name its server otherwise, `upstream` for
example, and a verdict taken against a fixed `origin/master` then reads every
worktree as unmerged.

A worktree with a change that the upstream branch lacks, an untracked file, or a
process working in it or running a binary built in it stays, and the `Merged`
column names which.

**-clean frees space and keeps the source.**  The same host's 122 worktrees
held most of their bytes in what a build or a test makes again: one worktree's
`temp/` held 122G of a test's instance directory and its log, and a build
directory holds about 400M of objects beside its programs.  Restoring a
worktree to its last commit frees none of that, since `build/` and `temp/` are
ignored, and it discards uncommitted work, so it cannot run over every worktree
at once.  So `-clean` deletes what a later run recreates:
each sandbox whole, registered or not, and in a branch worktree the objects under `build/` and
every entry of `temp/` and `wt/`.  The executables stay, so `bin/wt` and the
tools a session runs keep working, and the source stays, committed or not.
Because it loses no work, `-clean` acts on any selection, and `wt % -clean` in
the main checkout reaches every worktree.  The main checkout's own `build/` and
`temp/` stay, since that is where the user builds.

`-clean` makes nothing.  `%` selects every registered sandbox, and making a
missing one copies the checkout's `build/` into it, so a clean that entered its
selection would grow the tree it shrinks.  A selected sandbox with no directory
stays absent.

A directory under `wt/` that no row names is a sandbox too, made by a test
that registered none, and `-clean` deletes it like one.  A directory with a
row's directory below it stays, since it is the parent of a nested worktree,
as `wt/team` holds the branch worktree `wt/team/x`.

**A busy worktree names its processes, and wt kills none of them.**  One merged
worktree read `busy` because a comptest had left a `-watch` tool running in
it for three hours, and another held an orphan for four days.  The session that
met such a verdict had to read the source and scan `/proc` by hand to learn
which process it was.  The scan that decides `busy` already finds
each process, so `-list -b` prints it as a `wt.busy` line with its pid, parent
pid, age and command line.  The remove hook's refusal names the first such
process with the same fields, from the same scan.  A parent pid of 1 and a long
age mark a process its shell left behind.  Killing it stays with a person,
since the same verdict also covers a session somebody is working in.

**A name is read in acr style, so `_` in it is itself.**  Every caller passes
wt a branch or sandbox name: gli runs `wt <branch> -create -b`, the review daemon
removes a review worktree with `wt <branch> -del -b`, and `atf_ci` resets the
sandbox `atf_ci`.  Read as SQL, `_` matches any one character, so `wt a_b -del
-b` on a checkout that held only `wt/axb` removed `wt/axb` with its uncommitted
file.  Ten branches on origin carry `_`, and so does nearly every sandbox name.
Nobody types `_` to mean any character, while `%` and `|` are the patterns
people do type.  So the name's `dmmeta.fregx` row says `Acr`, which keeps `%`
and `|` and reads `_` and `.` as themselves.  `(`, `)` and `]` stay regx
characters, and git allows them in a branch name, but no branch here uses one.

A name that selects nothing names a worktree of its own only for an action
that enters or deletes it.  `-list` reports what exists, so it shows an
anonymous sandbox whose directory is there and prints no row for one that is
not.  Under `-b` git registers every branch worktree, so `-list -b` prints only
the worktrees git lists.
