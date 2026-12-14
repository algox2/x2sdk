## wt: Rules
<a href="#wt-rules"></a>

wt lists, makes and removes the local branches and their worktrees under
`wt/`, and answers Claude Code's worktree and session hooks.  Its rules are
`dev.llrule` rows (`llrule wt`) and the comments of `cpp/wt/wt.cpp`; the usage
is in [/txt/exe/wt/README.md](/txt/exe/wt/README.md).  What follows is the
design decisions the source does not state.

### Decisions
<a href="#decisions"></a>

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
in, and a fresh worktree has nothing built, so a session started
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
each `build/<cfg>` beside `abt` and `gcache`, each one the checkout has built
(a checkout of openacr builds no `llt`), which costs one symlink each where
a build would cost a minute on a cold cache.  A build inside the worktree
replaces a link with a file of its own.  The `wt.WireBuild` comptest checks the
set of links.

**A create of a worktree that exists enters it.**  Claude Code enters an
existing worktree by path only after asking the user, and no permission rule
turns that question off, where a worktree its create hook answers with is
entered with no question.  So the create hook answers an existing worktree
with its path and changes nothing in it, and `EnterWorktree name:` serves as
the one way a session moves between worktrees: it makes the worktree the
first time and returns to it after.  `wt <name> -enter -llp:<file>` asks the session
for it, after an `ExitWorktree` when the shell stands in another worktree.  A
fetch of the upstream branch sets a new branch's start, so an existing worktree
skips it.

**A subagent's worktree is reclaimed by the sweep.**  Claude Code makes a
worktree named `agent-a<16 hex digits>` for a subagent that runs with
`isolation: worktree`, and it keeps a hook-made one when the agent ends: it
runs no `WorktreeRemove` for it, and its own sweep skips it.  The hook at the
agent's end, `SubagentStop`, carries no worktree path, and a backgrounded
agent may be resumed after it, so wt removes nothing there.  Instead `wt
-prune` removes such a worktree once it is idle, and its branch with it, since
a branch with no commit of its own sits on an upstream commit.

**The remove hook prunes: it keeps uncommitted work, a busy worktree, and an
unmerged branch.**  Say a person works in a worktree, commits, pushes nothing,
closes the session and picks "remove the worktree".  The hook ran `wt <name>
-del`, which deleted the branch too, and printed the sha that brings it back
into the hook's output, which nobody reads; once `git gc` runs, the commits are
gone.  So the hook runs `wt <name> -prune`: the worktree goes, and the branch
goes only when the upstream branch holds its change.  An unmerged branch costs
no disk and shows in `wt -list` with no worktree.  Claude Code records no head
commit for a hook-made worktree, so it cannot count the changes, and the
remove needs `discard_changes:true`, which skips Claude Code's own checks; so
the hook refuses while the worktree holds an edited or untracked file, or while
a process works inside, since a build or a test there would lose its directory.

wt reads stdin only under `-hook` (`wt.stdin`), since a read taken on a guess
hangs a caller that forks wt holding a stdin that never closes.

The scan for such a process leaves out wt and every process above it, under
the hook alone.  Claude Code runs the hook in the session's current directory,
which is the worktree itself, so the session and the hook's shell sit inside
the worktree they remove.  A scan that counted them refused every remove.  A
process above wt asked for the removal, so it has nothing there to lose.  A
`-prune` from the command line and the verdict count them: a session that sits
in its own worktree and runs `wt -prune` asked to reclaim the idle worktrees,
and its own directory is not one it meant to give up.

**`.llt/branch` holds every branch's files, and each worktree reaches it through its `.llt` link.**
One directory lists the branches a person works on and outlives each worktree, as `.git`
holds every object of every worktree.  It lives in the repository's llt repo, until rows of
that repo replace the files.  wt gives each worktree it touches the `.llt` link, and `-del`
leaves the files in place.  A `.branch` directory of the earlier layout gives back every
file in it on `-create` and `-del`, and a file whose text differs from the
one in `.llt/branch` is refused with both kept.  The `.branch` links of that layout go in
two steps: a worktree's stays until the worktree goes, since its checkout, until it rebases,
reads its branch file through it, and the main checkout's goes once no worktree's link
reaches it.  Claude Code refuses an isolated session's Edit and Write through the link; such
a session writes the file with a shell command.

**-del is an unconditional remove; -prune is the heuristic.**
One host held 22 branch worktrees, and 18 of them sat on a commit already in
the upstream branch, with 42G of the host's 47G between them.  Removing each
worktree the moment its merge request merges would have kept that space free,
but work often continues in a worktree after the merge, and a session working
there would lose its directory.  So wt removes a worktree only on request, by
one of two verbs, `-del` (`wt.del`) and `-prune` (`wt.prune`).  The ignored
`build/` and `temp/` go with a worktree, and `-list -size` shows their size
first.

`%` selects every branch, unmerged ones included.  So `-del` takes one exact name
(`wt.onedel`), and the single-branch `-del` lines that a pattern prints wait for
a person or a session to read them before `| bash` runs them.  `-prune` takes a
pattern (`wt.prunepat`), since each of its removals loses nothing git lacks.

A branch that never committed sits on an upstream commit, so it reads merged,
and `-prune` deletes it with its idle worktree.  An earlier verdict kept such a
branch as `unstarted`, told apart by its tip's footer naming another branch,
since one of three such worktrees on a host held the only copy of a
benchmark's raw logs, git-ignored under `temp/`.  The verdict guarded nothing a
strip of the worktrees did not take anyway, and 16 of 48 worktrees on one host
sat as `unstarted`, some of 5G.  The imperfection: git-ignored files of an idle
worktree go with it, the session's notes under `temp/` among them.  Whether a
branch is still on the remote adds nothing: once its change is in the upstream
branch, its work is there too, and an unmerged branch stays whether pushed or
not.

**A merged branch goes with its worktree, and its change proves the merge.**
The checkout held about 480 local branches, 400 of them with no worktree, and a
removal that kept each branch left them behind.  A branch that a squash or a
rebase on the server landed has its tip outside the upstream branch, so the
ancestry test alone calls it unmerged.  A branch merged when rebasing it onto
the upstream branch would leave no diff, the test a deleted `git-branch-gc`
script made by rebasing every branch in turn.  wt asks `git merge-tree` for the
merge of the branch into the upstream branch, which needs no worktree, and
compares its tree with the upstream branch's.  So a verdict judges the
branches with no worktree too, and `-prune` deletes each merged branch with
its idle worktree, with `git branch -D`, since `-d` refuses a branch that is no
ancestor.  The merge reads its attributes from the empty tree: the repo's merge
driver for ssim files took 20 seconds a branch, and a landed change merges
cleanly with git's own.  Even so it takes one to three seconds on a branch
forked hundreds of commits ago, so wt merges only a branch that an upstream
commit since the fork names in its footer, a search of a few dozen
milliseconds.  The imperfections: a change the upstream branch landed and later
edited again yields another tree, and a change landed without the footer is
never merged; either branch reads unmerged, which keeps it.

The server is the remote that the local `master` tracks, and `origin` when
`master` tracks none.  A clone may name its server otherwise, `upstream` for
example, and a verdict taken against a fixed `origin/master` then reads every
worktree as unmerged.

A worktree with a change that the upstream branch lacks, an untracked file, or a
process working in it or running a binary built in it stays, and the `idle`
column names which.

**An idle worktree goes whole, and its branch stays.**  The same host's 122
worktrees held most of their bytes in what a build or a test makes again: one
worktree's `temp/` held 122G of a test's instance directory and its log, and a
build directory holds about 400M of objects beside its programs.  A strip that
deleted the objects and `temp/` of every worktree, and kept the source, freed
most of it; but a worktree that holds nothing uncommitted is a copy of its
branch, and `wt <name> -create` makes it again, links and branch file
included, for the same rebuild the strip left.  So `-prune` removes an idle
worktree whole and keeps an unmerged branch, and no second verb strips.  A
strip run from a merged branch's babysitter also stripped every worktree on the
host, since wt runs in the main checkout.  The imperfection: a worktree that
holds uncommitted work keeps its build; commit the work, and the branch keeps
it.  A directory under `wt/` that git registers as no branch worktree belongs
to no branch, as `wt/team` above the branch worktree `wt/team/x` belongs to
none.

**A busy worktree names its processes, and wt kills none of them.**  One merged
worktree read `busy` because a comptest had left a `-watch` tool running in
it for three hours, and another held an orphan for four days.  The session that
met such a verdict had to read the source and scan `/proc` by hand to learn
which process it was.  The scan that decides `busy` already finds
each process, so `-list -verdict` prints it as a `wt.busy` line with its pid, parent
pid, age and command line.  The remove hook's refusal names the first such
process with the same fields, from the same scan.  A parent pid of 1 and a long
age mark a process its shell left behind.  Killing it stays with a person,
since the same verdict also covers a session somebody is working in.

**A name is read in acr style, so `_` in it is itself.**  Every caller passes
wt a branch name, as gli runs `wt <branch> -create`, and sandbox reads its names
the same way.  Read as SQL, `_` matches any one character, so `wt a_b
-del` on a checkout that held only `wt/axb` removed `wt/axb` with its uncommitted
file.  Ten branches on origin carry `_`.
Nobody types `_` to mean any character, while `%` and `|` are the patterns
people do type.  So the name's `dmmeta.fregx` row says `Acr`, which keeps `%`
and `|` and reads `_` and `.` as themselves.  `(`, `)` and `]` stay regx
characters, and git allows them in a branch name, but no branch here uses one.

`-del` on a name that selects nothing refuses with `wt.nomatch`: every
directory it may delete loads as a branch's worktree, and a directory that holds a nested
worktree, as `wt/team` holds `wt/team/x`, is none, so a deletion by an unknown
name would take what the directory holds.

**Every row is a branch, and a worktree is an attribute of it.**  wt grew
a flag, `-b`, that switched every verb between sandboxes and branch worktrees,
and a verb, `-reclaim`, that removed the merged worktrees of the main checkout
from any directory, while `-clean` acted on the checkout it ran in.  Removing
merged worktrees took two verbs, a local branch with no worktree was no row at
all, and `-list -b` judged every branch before it printed a row, about five
minutes on a checkout of 480 branches.  A next design named each row an object
of one of two types, a wt or a branch, selected with `-type`; but "object"
already names what a build writes under `build/`, and a wt is a branch too.
Every row holds one line of history, and a worktree is where that history is
checked out, or nothing.  So a row is a local branch other than `master`, with
its worktree under `wt/` or none; `-list` reads the set from one worktree
listing and one ref listing, in milliseconds, and the verdict and the size are
enrichments a run asks for.  The branches belong to the repository and every
worktree lies under the main checkout's `wt/`, so wt runs in the main checkout
from any checkout, and each lists the same branches.  `wt -prune` does what
`-reclaim` did.  `-del` removes a branch with its worktree, and prints the sha
the branch held, as `git branch -D` does.  The imperfection: a branch that a
worktree outside `wt/` checks out, such as the main checkout's own, is no row,
and `wt -prune` in a worktree prunes every worktree, its neighbors' included.

**Sandboxes are a tool of their own.**  wt once managed sandboxes beside branch
worktrees, both under `wt/`, as three types of one set.  Its users could
not tell the two apart: one help screen mixed `-reset`, `-diff` and `-shell`,
which act on a scratch copy, with `-create`, `-enter` and `-del`, which
act on a line of history, and each verb refused half the rows with
`wt.badtype`.  The two share almost nothing: a sandbox is a copy of the current
tree that a tool reuses by name and resets at will, holds no work, and nests in
any checkout; a worktree holds a branch's work, outlives sessions, and nests in
none.  No caller used both: atf_ci, atf_fuzz, amc_gc, abt_md and apm reset
sandboxes, and gli makes worktrees.  So [sandbox](/txt/rule/sandbox.md) manages
sandboxes under `temp/sandbox/`, and wt keeps the worktrees and branches; the
two share the process scan in algo_lib.
