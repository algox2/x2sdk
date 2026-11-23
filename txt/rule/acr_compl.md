## acr_compl: the rules
<a href="#acr_compl-the-rules"></a>

`acr_compl` is the Tab handler for every OpenACR tool.  Its rules are
`dev.llrule` rows (`llrule acr_compl`) and the comments of `cpp/acr_compl/`;
the comment of `Main_Line` lists the five sources an option completes from.
The usage is in [/txt/exe/acr_compl/README.md](/txt/exe/acr_compl/README.md).

### Decisions
<a href="#decisions"></a>

**A name that is a directory completes from the directory.**  `wt -del -b`
takes the name of a branch worktree, and a branch worktree has no row in any
ssimfile, since git is its registry.  Git's registry still misses part of
`wt/`: a sandbox made as a hardlink farm carries its own empty `.git`, so
`git worktree list` never shows it.  The thing `wt` acts on is the directory
`wt/<name>` itself, so the listing of `wt/` is the one source that holds every
name `wt` accepts.  A registry kept beside it would go stale whenever a
directory changed without `wt`, and a listing stays current.  The `acr` query
is the one tool-specific branch left to move into the schema.
