## sandbox: Rules
<a href="#sandbox-rules"></a>

sandbox makes, resets, runs commands in and deletes the scratch copies of a
checkout under `temp/sandbox/`.  Its rules are `dev.llrule` rows (`llrule
sandbox`) and the comments of `cpp/sandbox/sandbox.cpp`; the usage is in
[/txt/exe/sandbox/README.md](/txt/exe/sandbox/README.md).  What follows is the
design decisions the source does not state.

### Decisions
<a href="#decisions"></a>

**A sandbox lives under `temp/sandbox/` of the checkout that runs it.**  A
sandbox holds only what a reset makes again, which is what `temp/` holds, so a
removal of a branch worktree (`wt -prune`) takes the worktree's sandboxes with
its other scratch.  Every checkout has its own `temp/`, so a test driver in a
branch worktree resets that worktree's sandboxes, and a sandbox made inside a
sandbox lands inside it: sandboxes nest, where branch worktrees nest in no
checkout.  The sandboxes sit one level down, in `temp/sandbox/`, since
`temp/<name>` belongs to the process of that name: `algo_lib::GetTempDir`
gives each tool `temp/<tool>/` for its temp files, and three sandboxes, `amc`,
`acr_ed` and `atf_ci`, share a tool's name.  The imperfection: the sandbox tool
makes no temp file, so its own `temp/sandbox/` holds sandboxes only, and a
change that gave it one would mix the two.

**-create and -del edit the row, and the directory follows.**  A `dev.sandbox`
row is a name that a tool reuses through a generated constant, as `atf_ci`
names `dev_Sandbox_sandbox_atf_ci`.  `sandbox.row` and `sandbox.sync` give the
commands.  The imperfection: a deleted row breaks its tool's build at the
next `amc`, so `-del` needs a name, and a pattern only prints the commands for
a person to read before `| bash` runs them.

**A farm isolates writes with hardlinks and a preload.**  `abt_md` evaluates
the inline commands of a tutorial in a sandbox, and those commands need a
directory that looks exactly like the checkout and absorbs writes.  They need
no git history.  A git worktree costs a checkout of the whole tree plus a copy
of the build directory, which is over ten seconds per reset.  An overlayfs
mount would isolate writes with no preload, but mounting one needs privileges
the development containers do not grant.  A full physical copy also isolates
writes, and copying every data block takes over half a minute on a CI runner.
A hardlink farm shares the checkout's files, so an in-place write reaches
the checkout (`sandbox.cowwrite`).  A farm built by `rsync --link-dest` costs directory entries and no
data blocks, and resets in well under a second.  Its limit is the limit of
`LD_PRELOAD`: only a dynamically linked program writing through libc is
intercepted.  Every tool in the repo qualifies, and so do the compilers and
linkers.

**A host without cowdancer gets a worktree, and a farm without the preload is
refused.**  A `cow:Y` sandbox falls back to an ordinary git worktree at the
same path, so the caller sees the same name and directory with a slower reset.
A directory holding `.ilist` is a hardlink farm, and sandbox refuses to run a
command there without `libcowdancer`, since an in-place write would reach the
checkout through the links.

**A farm's `.git` is a fresh empty repository.**  A command that stages files,
such as `acr_ed -create -target`, which runs `git add`, then works on a private
index and never touches the real one.  The farm therefore has no baseline
commit, so `-diff` is refused on it and `-del` removes the farm.

### Stdin, names and git identity
<a href="#stdin-names-and-git-identity"></a>

A read of stdin taken on a guess hangs a caller that forks sandbox holding a
stdin that never closes, so only `-i` reads it (`sandbox.stdin`).  A fresh CI
runner has no git identity, which is why `sandbox.identity` hides the global
and system git config.  A name that no row or directory holds makes an
unregistered sandbox for an action inside it (`sandbox.name`).
