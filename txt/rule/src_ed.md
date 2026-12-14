## src_ed: Rules
<a href="#src_ed-rules"></a>
`src_ed` reads source files as blocks, and its actions and checks work on those blocks.
[The src_ed README](/txt/exe/src_ed/README.md) says what each option does.  Its rules are
`dev.llrule` rows (`llrule src_ed`) and the comments of `cpp/src_ed/`.  What follows are the
design decisions the source does not state.

### One reader for every job on a source file
<a href="#one-reader-for-every-job-on-a-source-file"></a>
Suppose `update-hdr` rewrites the header of `cpp/acr/main.cpp` and the prototypes in
`include/acr.h`.  With a header tool and a function tool, each reads the file with
its own parser: one finds the leading comment, the other finds functions and
update-hdr sections.  The header tool then starts the function tool to finish the
job, and the two agree on where a header ends only by accident.

Every job on a source file reads the same structure: a header, then functions,
sections and the text between them.  So `src_ed` reads each file once into blocks,
runs of whole lines of one type (`acr dev.srcblocktype`).  Joined, the blocks give the
file back byte for byte (`src_ed.roundtrip`; after a parser change, an empty diff
from `src_ed -hdr -proto` also shows it); text that `src_ed` recognizes as nothing
else is a `plaintext` block.  An action owns its block types: `-hdr` the header
blocks, `-proto` the `protosect` blocks, `-createmissing` the end of the file.  A query, a check and an action select with the same `-where`: a query
prints the selected blocks, and a check or a whole-file action takes the files that hold
one.

The function scan is a heuristic: a function's first line starts in column 0 and
ends in `{`, and its body ends at a `}` in column 0.  A signature split over lines
reads as plaintext; `-check:baddecl` lists such lines.

### An update-hdr rewrite drops only the text it generates
<a href="#an-update-hdr-rewrite-drops-only-the-text-it-generates"></a>
Suppose a header holds `namespace xx { // update-hdr` and, inside that section,
`inline int Bar() { return 1; }`.  The rewrite replaces the section's text with
the prototypes it generates, so the definition is gone.  The header still
compiles, every caller of `Bar` stops compiling, and the run exits 0.

The text the rewrite generates is a banner, which is comments, and prototypes,
which are declarations.  Neither carries a brace that nests code.  So a section
line that carries one is hand-written: a definition, a struct, a namespace, or a
macro that spells a brace.

`-proto` therefore refuses such a section (`src_ed.section`).  It
treats every other disagreement about where a section begins or ends the same
way.  A line without a brace that someone typed into the section, such as a
declaration, is still replaced, and the banner says so.

### A credential is a bad line
<a href="#a-credential-is-a-bad-line"></a>
Suppose a token lands in a test script.  Nothing that builds the tree notices,
because the file compiles, every test passes, and the token sits there until
somebody publishes a package that carries the script.  A scanner that runs only
at publish time catches it late, after the token is in this tree's history and
in every clone of it.

A token is a line pattern that must not appear in the tree, which is exactly
what `dev.badline` already states for C++ idioms.  So the secret rules are
`dev.badline` rows, `secret_%`, and `src_ed -check:badline` covers every
hand-written file.  The pre-merge gate then refuses a credential in the commit
that adds it, and publishing a package runs the same rules over what it is about
to push.
