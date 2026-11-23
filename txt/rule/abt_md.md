## abt_md: the rules
<a href="#abt_md-the-rules"></a>

abt_md regenerates and checks the readmes under `txt/`, and the usage is in
[/txt/exe/abt_md/README.md](/txt/exe/abt_md/README.md).  Its rules are
`dev.llrule` rows (`llrule abt_md`) and the comments of `cpp/abt_md/`.  What
follows is a design the source does not state.

### Decisions
<a href="#decisions"></a>

Recording what each tutorial's commands read, so a pass could skip only a
tutorial whose inputs are unchanged, was built and set aside.  The inputs reach
the blocks through tools that run other tools, through the filter script and
the tables its tool reads, and through every row a block prints, and each of
those is a dependency somebody declares by hand.  A review kept finding the next
undeclared one, and a digest that misses an input keeps a stale block with
nothing reporting it.  Forty seconds in a job nobody waits for costs less than
that table.
