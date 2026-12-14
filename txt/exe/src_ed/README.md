## src_ed - Read, query, check and rewrite source files as blocks
<a href="#src_ed"></a>
src_ed reads the tracked files of the tree as blocks, runs of whole lines of one block
type: a file header, a function, an update-hdr section, or the plain text between
them.  It selects blocks with `-where`, prints them, runs checks over them, and
rewrites the ones an action owns: the file header, the prototypes in a header, and
stubs for the functions amc declared and nobody wrote.

### Syntax
<a href="#syntax"></a>
```usage
src_ed: Read, query, check and rewrite source files as blocks
Usage: src_ed [[-gitfile:]<regx>] [options]
    OPTION          TYPE    DFLT    COMMENT
    -in             string  "data"  Input directory or filename, - for stdin
    [gitfile]       regx    "%"     Files to read: sql regx over the path
    -origin         regx    "hand"  Origins of files to read: hand, gen or extern
    -where...       string          Condition <field>:<value>, both sql regx; repeat for more, all must hold
    -nextfile       string  ""      (action) Print the source file after this one in its target
    -other                          (with -nextfile) Print the file before it
    -createmissing                  (action) Write a stub for each function amc declared and nobody wrote
    -hdr                            (action) Rewrite the header of each file from ssim
    -copyright                      (action) Add this year to the default company's copyright; implies -hdr
    -indent                         (action) Indent the body of each file by its braces
    -proto                          (action) Fill the selected update-hdr sections with prototypes
    -check          regx    ""      (action) Run these checks (acr dev.srccheck) over the selected files
    -badline        regx    "%"     (with -check:badline) Rules to check: sql regx over dev.badline
    -write                          Save the files an action changed and print the blocks it wrote; else a diff
    -select         enum    block   (output) Kind of tuple to print (block|gitfile)
    -field...       string          (output) Fields to print: sql regx, comma-separated; repeat for more
    -loc                            (output) Print each block as <file>:<line>: <first line>
    -text                           (output) Print each block's text, or the -field values as they are
    -e                              (output) Open the selected blocks in the editor; implies -write with an action
    -report                         Print final report
    -verbose        flag            Verbosity level (0..255); alias -v; cumulative
    -debug          flag            Debug level (0..255); alias -d; cumulative
    -trace          string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                           Print help and exit; alias -h
    -version                        Print version and exit
    -signature                      Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

src_ed reads `dev.gitfile`, `dev.targsrc`, `dev.target`, `dev.scriptfile`, `dmmeta.ns`,
`dmmeta.nsx`, `dev.license`, `dev.copyright`, `dev.ext`, `dev.badline`, `dev.targdep`,
`gendb.cppsym` and `gendb.ctypelen` from the `-in` directory, and the license texts from
`conf/<license>.license.txt`.

#### Files and blocks
<a href="#files-and-blocks"></a>

The positional argument is an sql regx over the path of a `dev.gitfile` row, and
`-origin` keeps the files of the origins it names: `hand` (the default), `gen` for a file
under a directory that a row of ssimfile:dev.gendir names, which a tool writes (`cpp/gen`,
`bin/bootstrap`), and `extern` for a file under `extern/`.  src_ed reads each selected file into blocks.  Joined, the blocks give the
file back byte for byte, which `-check:roundtrip` checks.

```ssim
inline-command: acr dev.srcblocktype -report:N | ssimfilt -t
SRCBLOCKTYPE  COMMENT
copyright     Copyright lines of the file header, one per company
func          A function: the comment above it, its first line and its body
license       License: line and license text of the file header
loosecomment  Comment lines a blank line separates from the code below: they describe no code
plaintext     Lines that src_ed reads as none of the other kinds, kept as they are
protosect     An update-hdr namespace section, which src_ed -proto fills with prototypes
shebang       The #! line of a script, and a Python coding line or a #!/bin/sh launcher's exec line after it
srccomment    Other lines of the file header: what the file does
tag           Target:, Exceptions:, Source: and Header: lines of the file header

```

The header comes first: the `#!` line, then the leading comment lines up to the first
blank line, each in a copyright, license, tag or srccomment block.  A blank comment line
joins the block above it, and the blank lines after the header join the last header
block.  A leading comment that runs into code with no copyright, `License:` or `Target:`
line documents the code, as a Go package doc does, and stays in the body.  The comment
string of a file is the `cmtstring` of its extension's `dev.ext` row, or the one its `#!`
line implies; a file with neither has no header.

In a `.cpp` or `.inl.h` source of a target, a function runs from the comment lines directly
above its first line to the `}` in column 0 that ends it.  Its first line starts in column 0,
holds a paren, and ends in `{`.  A blank line ends a function's comment: a run of comment
lines with a blank line, a divider or the end of the file after it describes no code and is
a loosecomment block, which `-check:loosecomment` reports.  In a source of a target whose
origin is not `gen`, an update-hdr section runs from its `namespace ... { // update-hdr` line to its
closing brace.  Every other line is plaintext.

#### Selecting blocks
<a href="#selecting-blocks"></a>

`-where:<field>:<value>` keeps the blocks whose tuple field matches the sql regx value.
Repeat the flag for more conditions; a block is selected when it meets all of them, as
with `acr -where`.  A field the tuple lacks, such as `name` on a plaintext block, reads
as empty.  A field the tuple does not define is refused.  With `-select:gitfile`, a
condition on a field of the file tuple reads that tuple, and a condition on a field only the
block tuple holds, such as `srcblocktype` or `name`, picks the blocks the file's counts cover
(see [Counting lines](#counting-lines)).  The selected blocks are the counted blocks of each
file that meets the rest.
A condition on a field known before a file is read (`gitfile`, `target`, and with
`-select:gitfile` also `ext`, `origin`, `license`) keeps src_ed from reading a file that
fails it, so `-where:target:acr` reads only acr's sources.  A file read with no text holds
one empty `plaintext` block, so every readable file holds a block that `-where` can select.

The block tuple, a `dev.srcblock` row, has the key `<gitfile>:<line>`, the file and the first
line of the block, and the block type.  `gitfile` and `line` are parts of the key, which
`-where` and `-field` read and the default output leaves out.  `dev.srcblock` has no rows on
disk; src_ed computes them, and a program reads them with the generated reader of
`dev.Srcblock`.  A function also has its name `<ns>.<name>`, the line of its first line
(`protoline`), that line (`proto`), its arguments, whether it is static or inline, the
`acrkey` of its `gendb.cppsym` row, the `genkey` that amc writes above a generated
function, and its comment.  A protosect has the namespace as its name, and a srccomment
its comment.  The fields `body`, `head` (the comment and first line of a function) and
`text` copy code, so they print only when `-field` selects them.

#### Printing
<a href="#printing"></a>

src_ed prints each selected block as a tuple, its fields at their default value left out;
an action without `-write` prints its diff instead, and with `-write` the selected blocks
are the blocks the action wrote.  `-field` prints the fields it selects.  `-loc` prints
`<file>:<line>: <first line>`, the line of a function being its first line, below its
comment.  `-text` prints the text of each block, or with `-field` the value of each field
it names, as it is.  `-e` writes the locations to `temp/src_ed.txt` and runs `errlist` on
it, which opens them in the editor.

With `-select:gitfile`, src_ed prints a `src_ed.Gitfile` tuple per file: its extension,
origin, target, license, and its numbers of lines, blocks and functions.  Each line of the
file counts once, as the first of these that holds: `ngen`, a line of a file whose origin is
gen or of an update-hdr section; `nblank`, a line of whitespace; `ncomment`, a line whose
every other byte lies in a comment; else `ncode`.  The four sum to `nline`.  The line
comment opens with the file's comment string, and a block comment runs from `cmtbeg` to
`cmtend` of the extension's `dev.ext` row, across lines.  `nfunc_nocmt` counts the
functions with no comment above their first line.

#### Counting lines
<a href="#counting-lines"></a>

The counts of a `src_ed.Gitfile` cover the blocks of the file that meet every condition on a
block field, and with no such condition every block.  `-select:gitfile
-where:srcblocktype:func` counts the lines of functions with their comments and leaves out
file headers, loose comments and update-hdr sections; `nblock` and `nfunc` count the kept
blocks.  A file that holds no kept block prints no tuple.  A block comment opened in a left-out
block still classifies the lines after it.  Each block condition builds the block tuple
(`dev.srcblock`) of every block of a read file, which costs a few microseconds per block.

#### Actions
<a href="#actions"></a>

An action changes the text of a file.  A block whose type and text the file on disk lacks
is dirty.  With `-write`, src_ed saves each changed file and selects exactly the dirty blocks,
which then print, so `src_ed -write` with no action prints nothing; without it, src_ed prints a
unified diff of each change against the file on disk, from a copy under `temp/src_ed/`, and
writes no file.  An action that rewrites a whole file takes
each selected file that has a selected block.  An action runs only when every selected
file was read, since a partial index writes wrong prototypes and stubs.  The actions run
in this order:

- `-createmissing` appends a stub for each function amc declared and nobody wrote;
- `-hdr`, `-copyright` and `-indent` rewrite the file header and the body;
- `-proto` fills the selected update-hdr sections.

`-hdr` writes the header of each file with a license, its target's or its
`dev.scriptfile` row's, in this order:

- the `#!` line of a script, and a Python coding line or a `#!/bin/sh` launcher's exec line;
- one `Copyright (C) <years> <company>` line per company in `dev.copyright` that the old
  header names, the most recent years first;
- a `License:` line and the license text;
- for a source of a target, a `Target:` line with the namespace, its type and its
  comment, an `Exceptions:` line from `dmmeta.nsx`, and a `Source:` or `Header:` line
  with the path and the `dev.targsrc` comment;
- every srccomment line, with its indentation and the blank lines between its
  paragraphs.

A C++ source such as `cpp/acr/main.cpp` comes out like this:

```
// Copyright (C) 2026 AlgoX2 Corp
// ...
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// ...
// Target: acr (exe) -- Algo Cross-Reference - ssimfile database & update tool
// Exceptions: NO
// Source: cpp/acr/main.cpp -- Main file
//
// ACR: Algo Cross-Reference
// ...
```

`-proto` replaces the body of each update-hdr section with a prototype for every
non-static function of its namespace in the sources of the file's target, grouped by
source file, each with its comment above it.  It reads the target's hand-written
sources, and the sources `-origin` takes, whatever the positional argument selects.  Put `srcfile:<regx>` after
the tag to take prototypes only from the matching source files.  A function that amc
declares in a generated header appears in the section commented out.  A section line
that carries a brace is hand-written code, so src_ed refuses the file and leaves it
unchanged; so does a section that never closes, names no namespace, or opens and closes
on one line, and a file whose braces do not balance.

`-createmissing` takes the targets that have a selected block.  For each `extrn:Y`
`gendb.cppsym` function of such a target that no source of the target defines, it asks
amc for the prototype and appends an empty stub to the hand-written source whose
functions share the most leading words of its name.  It reads every hand-written source
of the target, whatever `-origin` says.  Add `-e` to open the stubs in the editor.
`-check:missing` reports the same functions as `src_ed.missing` rows and writes nothing,
so the normalize citest finds a declared function that no source defines before a
program that calls it fails to link.

#### Checks
<a href="#checks"></a>

`-check:<regx>` runs the checks whose `dev.srccheck` key matches.  A check runs on each
selected file that has a selected block, as an action that rewrites a whole file does,
and whose origin the check's `origin` takes.  Each finding prints with its location and
adds one to the exit code; a check that finds nothing prints nothing.  A pattern that
names no check is refused.  The normalize citest `src_ed` runs `src_ed -origin:% -check:%`.

```ssim
inline-command: acr dev.srccheck -report:N | ssimfilt -t
SRCCHECK             ORIGIN      COMMENT
baddecl              hand        A function signature fits on one line that ends in {
badline              hand        No line matches a dev.badline rule that applies to its file
badperms             %           A source file is executable exactly when it opens with #!
encoding             %           A C++ source holds only valid UTF-8
iffy                 hand        A function signature avoids big by-value types and stray namespaces
loosecomment         hand        Every comment block describes the code directly below it
missing              hand        Some source defines each user function amc declares
roundtrip            %           The blocks of a file, joined, give the file back byte for byte
shebang              %           A script's #! line names /usr/bin/env or /bin/sh
stray_include        (hand|gen)  Some source includes each tracked .h file outside extern/
stray_srcfile        %           Every tracked .cpp file has a dev.targsrc row
unversioned_include  %           Every include of a project header names a tracked file

```

A `dev.badline` row names a line pattern that must not appear in a file.  Its `expr` is a
regular expression that must match the whole line, its `gitfile_regx` is an sql regx over
the paths it applies to, its `exempt_regx` names paths it does not apply to, its `lib`,
when set, keeps it to the sources of that target and of every target that links it, and
its `comment` says what to write instead.  A `secret_%` rule forbids a credential, such
as a GitLab or GitHub token, an AWS access key or a private key.  `-badline` selects the
rules that `-check:badline` runs.  Write `ignore:<rule>` anywhere on a line to exempt
that line from that rule.

`stray_include` and `unversioned_include` read every include of the tree from
`abt -listincl`.  `iffy` reports a `cstring` returned by value (`bigret`); a `cstring`, a
`tempstr` or a type of 32 bytes or more passed by value (`bigarg`, `temparg`); a pointer
passed by reference (`ptr_byref`); a function defined in another target's namespace
(`funcns`); a `gitfile:<path>` in the comment that names no `dev.gitfile` row
(`bad_gitfile`); and an `ind_end` indented differently from its `ind_beg`
(`unbalanced_ind_beg`, `extra_ind_end`).  Write `ignore:<error>` in a function's comment
to silence that finding.

#### Stepping through a target's source files
<a href="#stepping-through-a-target-s-source-files"></a>

`-nextfile` prints the source file that follows the given one in its target's list of
sources, and `-other` prints the one before it.  The list wraps around at both ends.
The editor bindings in `conf/emacs.el` use it to step through a target's files.

### Examples
<a href="#examples"></a>

```bash
src_ed cpp/acr/main.cpp                                 # the blocks of one file
src_ed cpp/acr/% -select:gitfile                        # each file of acr with its counts
src_ed cpp/acr/% -select:gitfile -where:srcblocktype:func   # each file of acr, counting its functions only
src_ed -where:name:acr.% -loc                           # every hand-written function of acr, with file:line
src_ed -where:name:acr.% -text -field:head              # the functions of acr, each with its comment
src_ed -where:name:acr.Main -text                       # one function with its comment and body
src_ed -where:name:acr.Main -field:srcblock,body           # the key and body of one function
src_ed -where:name:acr.Main -field:%                    # every field of one function
src_ed -where:name:acr.% -where:body:%prerr% -loc       # acr functions whose body calls prerr
src_ed -where:name:acr.% -where:proto:%FCtype% -loc     # acr functions that take or return an FCtype
src_ed -where:acrkey:dmmeta.main:acr -loc               # the function amc declared as the main of acr
src_ed %/acr_gen% -origin:gen -where:name:acr.%ind_ctype% -loc   # the API amc generated for acr's ind_ctype index
src_ed cpp/acr/main.cpp -where:srcblocktype:srccomment -text -field:comment   # the description in a header
src_ed -hdr -proto                                      # show what update-hdr would change
src_ed -hdr -proto -write                               # rewrite every header and update-hdr section
src_ed cpp/acr/% -copyright -write                      # add this year to the copyright in acr's sources
src_ed -where:target:acr -createmissing -e              # stub out and open acr's unwritten user functions
src_ed -check:%                                         # run every check, as the normalize citest does
src_ed -check:badline -badline:secret_%                 # look for credentials in every hand-written file
```

A function prints as one tuple:

```
$ src_ed -where:name:acr.Main
dev.srcblock  srcblock:cpp/acr/main.cpp:288  protoline:288  srcblocktype:func  name:acr.Main  target:acr  proto:"void acr::Main() {"  args:") {"  acrkey:dmmeta.main:acr
```

### Caveats
<a href="#caveats"></a>

- Every regx matches the whole string.  `-where:name:acr` and `-where:body:prerr` match
  nothing, and the run exits 0 with empty output.  Write `acr.%` and `%prerr%`.  An empty
  result proves nothing until the pattern finds a case you know exists.
- In an sql regx `_` matches any character, so a path pattern can select a file whose
  name differs from it in that place.
- The function scan misses a signature split over lines, which reads as plaintext;
  `-check:baddecl` lists such lines.  It reads no function in a plain `.h` file.
- A file listed in `dev.gitfile` and missing from disk fails the run.  After moving a
  file, run `update-gitfile` before src_ed.
- `-hdr` regenerates the `Target:`, `License:`, `Source:`, `Header:` and `Exceptions:`
  lines and drops the `Comment:` and `File:` lines, so text added to them is lost.  It
  drops a copyright line whose company has no `dev.copyright` row.
- `-hdr` on a file with a license and no comment syntax (`.json`, `.md`, an unlisted
  extension with no `#!` line) fails the run with `src_ed.no_cmtstring` and leaves the file
  alone.
- The line counts read comments by their opening bytes, outside double-quoted strings on
  one line.  A Python docstring and every other string spanning lines (a JavaScript
  template, a C++ raw string, a shell heredoc) counts as code, or as comment when its lines
  look like one; a comment opener inside a single-quoted literal opens a comment; a nested
  Rust block comment ends at its first `*/`.  A file with no comment syntax (`.md`,
  `.json`, `.ssim`, an image) counts every nonblank line as code: select code files by
  `dev.ext.code`.
- A file from `-in` loads in its row order, so a test dataset lists `dev.gitfile` and
  `dev.target` rows before the rows that name them.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

Read the ssim tables from this directory, which is `data` by default.  Pass an ssim
file, or `-` for stdin, to run against a hand-built set of rows.

#### -gitfile -- Files to read: sql regx over the path
<a href="#-gitfile"></a>

Read the `dev.gitfile` rows whose path matches, such as `cpp/acr/%`.  The positional
argument sets it, and `%`, the default, takes every file.

#### -origin -- Origins of files to read: hand, gen or extern
<a href="#-origin"></a>

Read the files whose origin matches this sql regx: `hand`, the default, `gen`, `extern`,
or `%` for all.

#### -where -- Condition <field>:<value>, both sql regx; repeat for more, all must hold
<a href="#-where"></a>

Select the blocks whose tuple field matches the value, such as `srcblocktype:func` or
`name:acr.%`.  See [Selecting blocks](#selecting-blocks).

#### -nextfile -- (action) Print the source file after this one in its target
<a href="#-nextfile"></a>

Print the path of the source file that follows this one in its target's sources, and
exit.  The path may be absolute; src_ed finds the root of the checkout by looking for
`.ffroot` in the directories above it, and prefixes that root to the answer.

#### -other -- (with -nextfile) Print the file before it
<a href="#-other"></a>

With `-nextfile`, print the source file before the given one.

#### -createmissing -- (action) Write a stub for each function amc declared and nobody wrote
<a href="#-createmissing"></a>

Append an empty stub for every user function amc declared in a target with a selected
block and no source of the target defines.  See [Actions](#actions).

#### -hdr -- (action) Rewrite the header of each file from ssim
<a href="#-hdr"></a>

Rewrite the header of each selected file with a license.  See [Actions](#actions).

#### -copyright -- (action) Add this year to the default company's copyright; implies -hdr
<a href="#-copyright"></a>

Add the current year to the copyright of the `dev.copyright` row marked `dflt:Y`, and
rewrite the header.  A file whose line for that company already names the year stays as
it is.  The run fails when no row carries `dflt:Y`.

#### -indent -- (action) Indent the body of each file by its braces
<a href="#-indent"></a>

Reindent the text after the header of each selected file by its braces, four spaces a
level.  A line starting with `#` goes to column zero.  The rule suits C++ and
brace-delimited languages, so keep the flag away from shell and perl scripts.

#### -proto -- (action) Fill the selected update-hdr sections with prototypes
<a href="#-proto"></a>

Replace the body of each selected update-hdr section with the prototypes of its
namespace.  See [Actions](#actions).

#### -check -- (action) Run these checks (acr dev.srccheck) over the selected files
<a href="#-check"></a>

Run the checks whose key matches this sql regx.  See [Checks](#checks).

#### -badline -- (with -check:badline) Rules to check: sql regx over dev.badline
<a href="#-badline"></a>

Run the `dev.badline` rules whose name matches, such as `goto`, or `%`, the default, for
every rule.

#### -write -- Save the files an action changed and print the blocks it wrote; else a diff
<a href="#-write"></a>

Save each file an action changed, and select exactly the blocks the action wrote, which
then print; with no action, nothing prints.  Without it, src_ed prints a unified diff of each
change and writes no file.  A failed write fails the run, and the blocks of that file do
not print.

#### -select -- (output) Kind of tuple to print
<a href="#-select"></a>

Print a `dev.srcblock` tuple per block (`block`, the default), or a `src_ed.Gitfile` tuple per
file (`gitfile`), whose fields `-where` then reads; a `-where` on a block field picks the
blocks the file's counts cover.

#### -field -- (output) Fields to print: sql regx, comma-separated; repeat for more
<a href="#-field"></a>

Print only the fields that the value selects: a comma-separated list of sql regx, each
naming fields of the tuple.  The fields print in the order of the list, the fields one regx
matches in tuple order, each field once.  `-field:%` prints every field, `body`, `head`,
`text`, `gitfile` and `line` included; `-field:srcblock,body` prints the key and the body.  A
regx that matches no field is refused.

#### -loc -- (output) Print each block as <file>:<line>: <first line>
<a href="#-loc"></a>

Print one line per selected block, the form an editor's error list reads.

#### -text -- (output) Print each block's text, or the -field values as they are
<a href="#-text"></a>

Print the text of each selected block, or with `-field` the value of each named field,
with no quoting.

#### -e -- (output) Open the selected blocks in the editor; implies -write with an action
<a href="#-e"></a>

Open the selected blocks in an editor through errlist, which opens a vim quickfix list
when `EDITOR` is `vim` and an emacs compilation buffer otherwise.  With an action that
rewrites files, `-e` implies `-write`, so the editor opens the file on disk; with
`-createmissing`, it opens the stubs the run wrote.

#### -report -- Print final report
<a href="#-report"></a>

Print a `report.src_ed` line at the end, which counts the functions and lines read, the
static, inline and uncommented functions, the files written and the bad declarations
found.
