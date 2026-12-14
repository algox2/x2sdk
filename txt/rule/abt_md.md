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

### Tutorials and sections
<a href="#tutorials-and-sections"></a>

- A plain `abt_md` run leaves the output blocks of a tutorial as they are (`abt_md.tut`).
- A sandbox tutorial owns its files under `temp/` (`abt_md.sandbox`).
- Keep the cells of a table short and put long text in bullets beneath it (`abt_md.narrow`).
- A section with a fixed place needs its own `dev.mdsection` row (`abt_md.section`).
- A key added to the table behind a generated list appears undocumented on the next run
  (`abt_md.genlist`).
