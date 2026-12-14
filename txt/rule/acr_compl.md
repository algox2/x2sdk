## acr_compl: the rules
<a href="#acr_compl-the-rules"></a>

`acr_compl` is the Tab handler for every OpenACR tool.  Its rules are
`dev.llrule` rows (`llrule acr_compl`) and the comments of `cpp/acr_compl/`;
the comment of `Main_Line` lists the five sources an option completes from.
The usage is in [/txt/exe/acr_compl/README.md](/txt/exe/acr_compl/README.md).

### Decisions
<a href="#decisions"></a>

**A name that is a directory completes from the directory.**  `sandbox -del`
takes the name of a sandbox, and an unregistered sandbox has no `dev.sandbox`
row, so the listing of `temp/sandbox/` is the one source that holds every name
the tool accepts.  `wt` takes the name of a local branch, which has no row in
any ssimfile, since git is its registry; the listing of `wt/` completes the
branches that have a worktree, and `wt -list` names the rest.  A registry kept
beside a listing would go stale whenever a directory changed without the tool,
and a listing stays current.  The `acr` query
is the one tool-specific branch left to move into the schema (`acr_compl.schema`).
