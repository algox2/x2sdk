## doc: Rules
<a href="#doc-rules"></a>

`doc` resolves a key to a markdown file or to a query over the ssim database, and
draws what it finds at a terminal, as an HTML page from a server, or as a static
site.  Its rules are `dev.llrule` rows (`llrule doc`) and the comments of
`cpp/doc/` and `www/doc/`.  What follows is why the resolution and the devices are
built as they are, and the hazards of the code.

### Why a view of a query, rather than a flag
<a href="#why-a-view-of-a-query-rather-than-a-flag"></a>

Three answers about one selection looks like `-meta`, which is a flag on the reader, so
a fourth and fifth flag beside it is the obvious move.  The obvious move is wrong, and
the reason is `Backspace`.

A flag survives a link, which is right for `c`: it asks a further question about whatever
is on screen.  `f` asks no question -- it replaces the page with a different kind of
content, and a reader who reaches it wants out again.  A flag offers nothing to press for
that; a location does.

The location also settles the testing.  The reader needs a terminal and cannot be
driven from a comptest, so a keystroke's effect is observable only where the thing it
produced is addressable some other way.

### Why the browser is a second emitter and not a second tool
<a href="#why-the-browser-is-a-second-emitter-and-not-a-second-tool"></a>

A static site generator over `txt/` would produce the document half with less code, and
none of the other half.  A record page is `acr`'s answer to a query, and the queries a
reader asks are not enumerable; the function and code views are answers about a
selection that was itself computed.  A generator would have to render the tree's cross
product with itself.

So pages are made when they are asked for, and the thing that renders is the thing that
already resolves a key, runs `acr`, reads a subject off a record and colours a listing.
A separate web tool would be a second copy of every one of those decisions.

`-site` is the third device and it does not reopen this.  What it writes is not the cross
product but the closure of the documents under linking: a location is admitted when its
kind is drawn from a table -- a document, a directory, a tracked file, a namespace, a
ctype, a function, a message -- and a page of records is a leaf, written when the
documentation cites it and never followed.  So the set is what the tree's own writing
points at, it is found by reading the pages rather than listed beside them, and the thing
that renders it is still the thing that resolves a key.  What the argument above rules
out is a second tool enumerating every query, and a site is neither half of that.

### Ideal final state
<a href="#ideal-final-state"></a>

Every documented key in the repository is readable at the terminal by naming the
thing it describes, every record of the ssim database is readable by naming its
key, and every citation -- between two documents, or between two records -- can
be followed without leaving the reader.  The rendering is good enough that reading a document
through `doc` is preferable to opening the file, which means the tool has to be
faithful: anything it cannot render correctly it renders plainly rather than
approximately.

### Why the reader is not less
<a href="#why-the-reader-is-not-less"></a>

`less` owns the screen and the keyboard once it starts.  It cannot say which row
is showing or which run the cursor is over, and it has no hook through which
another program could say so, which means there is no arrangement where `less`
keeps the paging and `doc` keeps the links.  Following a citation is most of
what reading this corpus consists of -- tens of thousands of links across a
thousand-odd documents -- so the links won and the paging moved in-process.

The cost is the rest of what `less` does, and search is the part of it that had
to be rebuilt rather than dropped: a recipe file can hold several thousand rows
that the project's own instructions say to search rather than read.  Scrolling,
paging and the jumps to either end came with it.  What was not rebuilt is
horizontal scrolling, marks, and the mouse.

### Why the database is read through acr rather than in process
<a href="#why-the-database-is-read-through-acr-rather-than-in-process"></a>

A record page is `acr`'s answer, produced by running `acr`.  The tool could load
the ssimfiles itself -- it already loads about twenty of them -- so the subprocess
wants justifying.

What a query page shows is not a table but a selection, and two of the three
flags a reader toggles make that selection follow the cross-reference graph.
Computing a closure means holding the whole database with its xrefs and walking
them, which is the entirety of what `acr` is.  A second implementation of it
inside `doc` would be a second answer to every question `acr` answers, and the
two would drift.

The cost is a process per page, which is tens of milliseconds, and the reader
sees it as the pause between pressing Enter and the next page.  What it buys is
that `doc` never has an opinion about what a query means: the page is `acr`'s
answer, the flags are `acr`'s flags, and a change to either arrives here without
an edit.

### Why the table renderer is local
<a href="#why-the-table-renderer-is-local"></a>

`algo_lib::FTxttbl` is the repository's table renderer, and `doc` does not use
it.  A record dump pads every column to its widest cell, because a record's
fields are short and the terminal is assumed wide enough.  Under `txt/` the
median table row is a hundred columns and the widest is eight hundred, so a
table has to be fitted to the measure instead -- choosing column widths first,
wrapping each cell into the width it was given, then printing as many lines per
row as the deepest cell needed.  `FTxttbl` also computes its widths with `ch_N`,
which a cell model makes moot but which would have had to be solved to use it.

### Hazards
<a href="#hazards"></a>

The abt_md anchors are load-bearing noise.  Every heading under `txt/` is
followed by an `<a href="#...">` line and the generated contents blocks are made
of `&nbsp;` and `&bull;` entities.  A renderer that passes those through
produces something worse than the raw file, so the parser drops anchor and
comment lines and the inline renderer decodes entities and discards tags.

Markdown's line breaks inside a paragraph are not breaks.  The parser joins
continuation lines with a space, and only an explicit `<br/>` produces a
newline; joining with a newline instead makes every generated contents block
come out double-spaced.

`cppcheck` runs in the normalize gate and cannot follow a null test that happens
a few lines above the dereference.  Where a block pointer is conditionally live,
the test that proves it non-null sits directly on the branch that dereferences
it, which is why the continuation case carries its own pointer rather than a
boolean.

The reader cannot be driven from a comptest, because it needs a real terminal.
What it decides -- which links exist, in what order, where each one landed, and
what a target resolves to -- is reachable through `-links` and `-follow`, and
those are what the tests drive.  The key handling and the drawing are covered by
neither.

The row a numeric target resolves to is the one thing `-links` cannot reach.
`-links` computes each target's anchor against the page now on screen, and a page
that is one file listing carries no link into itself, so no capture can put a line
target and the listing it names on the same page.  The arithmetic is one line, and
what exercises it is the reader.

A capture of `src_ed`'s answer would go stale on every edit to the sources it
read.  What the function-view tests pin is the `src_ed` line the page is answered
by, which is doc's own decision -- the subjects it read off the records and how
it spelled them.  The answer belongs to src_ed and is src_ed's to test.

A utf-8 character takes more bytes than columns, which is why layout counts
cells (`doc.cell`).  GitLab follows a link to a file or to nothing, so a
`txt/ssimdb/<ns>/` directory keeps its README (`doc.ssimdb`).  A bare fence
reaches the shell lexer, so every fence names its language (`doc.fence`).
