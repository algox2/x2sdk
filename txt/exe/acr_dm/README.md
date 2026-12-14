## acr_dm - ACR Diff/Merge
<a href="#acr_dm"></a>

`acr_dm` merges ssimfiles as sets of records, each identified by its key.  Two branches
that touch different records, or different attributes of one record, merge without a
conflict.  A person is asked only when two files say different things about one thing,
and the question arrives between the standard markers `<<<<<<<`, `=======` and
`>>>>>>>`.  Git runs it as the merge driver for `*.ssim`, see
[Git integration](#git-integration).

### Syntax
<a href="#syntax"></a>
```usage
acr_dm: ACR Diff/Merge
Usage: acr_dm [[-arg:]<string>] [options]
    OPTION       TYPE    DFLT    COMMENT
    -in          string  "data"  Input directory or filename, - for stdin
    [arg]...     string          Files to merge: older ours theirs...
    -write_ours                  Write result to ours file
    -msize       int     7       Conflict marker size
    -anchor                      Print each row's anchor, the row it was placed after
    -rowid                       Print acr.rowid, each row's position in the merged file
    -path        string  ""      Path of the merged file in the tree, as git's %P names it, for the remedy
    -verbose     flag            Verbosity level (0..255); alias -v; cumulative
    -debug       flag            Debug level (0..255); alias -d; cumulative
    -trace       string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                        Print help and exit; alias -h
    -version                     Print version and exit
    -signature                   Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

`acr_dm` reads two or more versions of one ssimfile and prints the merged file to
stdout.  With `-write_ours` it writes the result over the second file, which is where
git reads it back.  It exits 1 when the result holds a conflict, and 0 when it does not.
It merges and does not diff, so nothing here prints the difference between two
ssimfiles.

#### How it is called
<a href="#how-it-is-called"></a>

The arguments are files, in the order git hands them over:

- the first is *older*, the common ancestor every other version is derived from;
- the second is *ours*, which during a merge holds the changes on the current branch;
- the third is *theirs*, the head of the integration stream.

A rebase swaps the last two, so *ours* is upstream's content and *theirs* is the
branch's own.  The merge compares branches only by key, so a rebase produces the same
file the merge would.  Each file after the second is one more branch read against the
same ancestor, and `apm` also runs a two-file merge.

#### What merges and what conflicts
<a href="#what-merges-and-what-conflicts"></a>

A merge applies one rule to each thing a file says about a row: the value of each
attribute, the lines above the row, and the row's position.  When only one file changed
it, that file's version stands.  When two files changed it to different values, the row
goes into the result between markers.

A file that lacks an attribute gives it the value "absent", and a file that lacks the
row gives every attribute of the row that value.  Absent merges like any other value.
So a file that adds an attribute, removes one or deletes the row changes it, and two
such changes that differ conflict: a removed attribute against a new value for it, and a
deleted row against a change to an attribute the row had in the ancestor.  A key rename
is a delete of the old key and an add of the new one, so it conflicts with such a
change to the old key's row.  An attribute new to a row that another file deletes, such
as a column added to every row, goes with the delete.  When the deleting file renamed the
row, the attribute moves onto the row under the new key.  A rename is a row the deleting
file adds anywhere in the file, with the same table and attributes and another key, when
no other row that file deleted or added has those attributes.  Two such rows, or a new
row of the table at the deleted row's place that differs from it, as a rename that also
edits the row and keeps its place leaves, make the attribute conflict.

A row that one file adds lacks the attributes another file added.  When that other
file gave an attribute to every row of the table it shows, the rows it added
included, and the base gave it to no row, the attribute is a new column, and acr prints every field of a row, so the merged row without it is one acr
rewrites with the field's default, a value the driver cannot know.  Such a row goes
between markers, under an `acr_dm.missingcolumn` note naming the row and the column.
A row that a file gives the column, or that takes it over from a renamed row, merges.

Resolve such a conflict in one step.  Delete the marker lines and keep the row as the
adding file wrote it, then run the command the note names in `remedy:`, such as
`bin/acr  -query:dev.badline:% -in:data/dev/badline.ssim -write:Y`, once
`data/dmmeta/field.ssim` in the tree holds the field.
acr rewrites the table from the schema, gives the row the field's default, and drops
the note line.  A rebase that stops on the conflict leaves the merged `field.ssim` in
the tree when that file merged clean, so the command runs before `git rebase
--continue`.

An attribute that one file adds takes the place that file gave it in the row, after the
attribute before it on the file's line.  So a column added to every row upstream merges
into a branch's file with each row exactly as upstream wrote it.  Attributes that two
files add at one place order by the name of the first attribute of each file's run,
which keeps its own order, and an attribute two files add at two places
takes the place whose attribute name sorts first.  Neither is a conflict, since the
order of attributes in a row carries no meaning.

A move of a row that another file deletes goes with the delete, with no marker.

A row's position is merged like an attribute, because order matters in some tables.  In
`dmmeta.field` the order of a ctype's fields is the order of members in the generated
struct.  A file that keeps its rows in the ancestor's order has moved nothing.  A row it
places elsewhere is a row it moved, and the merge keeps the move.  Rows moved together
come out together, in the order the file wrote them.

Two files that move one row to two different places conflict.  The two sides of that
marker block are the same row printed twice, so a comment line above the block names the
two positions, as `follows:` and `wanted:`.  Two moves that would form a cycle, one file
putting `a` after `b` and the other `b` after `a`, are also reported as a conflict.

A line that is not a record, such as the `# SHA1 = ...` checksum that `apm -generate`
writes above each `dev.gitfile` row, belongs to the row below it.  It merges as that
row's own text, so a checksum changed on one side stands and one changed on both sides
conflicts.  Lines below the last row come out after every row.

#### When a merge cannot run
<a href="#when-a-merge-cannot-run"></a>

When an input is missing or cannot be read, `acr_dm` prints `acr_dm.mergefail` on stderr,
writes the ours and theirs files whole between markers, and exits 2, where a conflict
exits 1.  The base file is not written, and a missing input leaves its side of the
markers empty.  The file it leaves
cannot be mistaken for a merged one.  An empty input is a valid file with no rows.

### Git integration
<a href="#git-integration"></a>

`gitconfig-setup` installs a merge driver line in the local repository's git config,
and `git config --get merge.acr_dm.driver` prints it.  The line runs `bin/acr_dm-merge`,
which runs `acr_dm -write_ours` on git's three files.  When `acr_dm` is not built, exits 2
(a failed merge), or exits non-zero and leaves the file unchanged or without a conflict
marker (a crash, or a build that predates a flag of the script), `bin/acr_dm-merge` prints
`acr_dm-merge.build`, builds `acr_dm` with `bin/abt` in the tree that holds the script,
and runs it once more.  When that fails too, it merges
the file as text with `git merge-file`, which keeps the rows of both sides, prints
`acr_dm-merge.textmerge` with the remedy, and reports a conflict, since a text merge skips
`acr_dm`'s checks.  So a failed driver leaves an unmerged file that holds every row, never
upstream's file alone.  Every rebase gli makes runs `gitconfig-setup`
first, so a clone with an older line takes the current one.  In a
tree that lacks `bin/acr_dm-merge`, as one that predates it does, the line runs `acr_dm`
when PATH finds it and merges as text with a conflict otherwise, so taking the line
early changes no other worktree's merge.

The script takes `acr_dm`, `bin/abt` and the schema (`-in`) from the tree it
sits in, so it merges in a checkout that has no `bin/` or `data/`.  A
dataset checkout is one: every tool step that merges there (the merge and the
landing of a dataset branch, a pull, the carry of rows after an update) first writes
`*.ssim merge=acr_dm` to the dataset's `info/attributes` and a driver line that
runs the script of the checkout the tool runs from by its absolute path.  When
that checkout is gone, the line prints `acr_dm-merge.missing`, merges as text and
reports a conflict.

In the code checkout, `.gitattributes` selects the driver for a file:

```bash
inline-command: grep acr_dm .gitattributes
*.ssim merge=acr_dm
```

### Examples
<a href="#examples"></a>

```bash
# Merge three versions and print the result, leaving the inputs alone
acr_dm older.ssim ours.ssim theirs.ssim

# Merge the way git does, writing the result over ours.ssim
acr_dm -write_ours -msize 7 -- older.ssim ours.ssim theirs.ssim

# Show where the merge placed each row, and its position in the result
acr_dm older.ssim ours.ssim theirs.ssim -anchor -rowid

# Show every row with the files it appeared in, the row it follows and who moved it
acr_dm older.ssim ours.ssim theirs.ssim -debug

# Check that this clone has the merge driver installed
git config --get merge.acr_dm.driver
```

#### A merge that settles, and two that do not
<a href="#a-merge-that-settles-and-two-that-do-not"></a>

Four files, of which the first is the common ancestor of the rest:

```ssim
inline-command: cat test/acr_dm/file1.ssim
garden.flower  flower:rose  color:red  thorned:Y
garden.flower  flower:dahlia  color:pink  thorned:N
garden.flower  flower:tulip  color:yellow  thorned:N
garden.flower  flower:orchid  color:white  thorned:N
garden.flower  flower:lotus  color:pink  thorned:N
garden.flower  flower:carnation color:red  thorned:N
garden.flower  flower:iris  color:yellow  thorned:N
```

```ssim
inline-command: cat test/acr_dm/file2.ssim
garden.flower  flower:rose  color:yellow  language:romance
garden.flower  flower:tulip  color:yellow  language:friendship
garden.flower  flower:orchid  color:white  language:happiness
garden.flower  flower:lily  color:white  language:sweet
garden.flower  flower:lotus  color:pink  language:purity
garden.flower  flower:iris  color:blue  language:luck
```

```ssim
inline-command: cat test/acr_dm/file3.ssim
garden.flower  flower:rose  color:red  leaf:compound
garden.flower  flower:tulip  color:red  leaf:strap
garden.flower  flower:orchid  color:white  leaf:oblong
garden.flower  flower:lotus  color:pink  leaf:round
garden.flower  flower:iris  color:yellow  leaf:sword
garden.flower  flower:daisy  color:orange  leaf:spatula
```

```ssim
inline-command: cat test/acr_dm/file4.ssim
garden.flower  flower:rose  color:red  leaf:compound
garden.flower  flower:dahlia  color:pink  leaf:compound
garden.flower  flower:tulip  color:red  leaf:strap
garden.flower  flower:orchid  color:white  leaf:oblong
garden.flower  flower:carnation  color:red  leaf:linear
garden.flower  flower:iris  color:yellow  leaf:sword
garden.flower  flower:daisy  color:orange  leaf:spatula
garden.flower  flower:lily  color:pink    leaf:bowl
```

Merging **file3** with **file4** settles without a marker.  Both files remove the
`thorned` attribute, add `leaf` to every row they keep, and add `daisy` alike.  Each
delete stands, since the other file gave the deleted row only the new `leaf`: file3
deletes `dahlia` and `carnation`, and file4 deletes `lotus`.  File4 adds `lily` with
`leaf`, so the row carries the column both files added.

```ssim
inline-command: acr_dm test/acr_dm/file1.ssim test/acr_dm/file3.ssim test/acr_dm/file4.ssim
garden.flower  flower:rose  color:red  leaf:compound
garden.flower  flower:tulip  color:red  leaf:strap
garden.flower  flower:orchid  color:white  leaf:oblong
garden.flower  flower:iris  color:yellow  leaf:sword
garden.flower  flower:daisy  color:orange  leaf:spatula
garden.flower  flower:lily  color:pink  leaf:bowl
```

Merging **file2** with **file3** does not settle.  File2 adds `language` to every row
it keeps and adds `lily` without `leaf`; file3 adds `leaf` and adds `daisy` without
`language`.  acr prints every field of a row, so a merged `lily` without `leaf` is a
row acr rewrites with the field's default, which the driver cannot know.  Each such
row goes between markers, under a note naming the column it lacks.

```ssim
inline-command: acr_dm test/acr_dm/file1.ssim test/acr_dm/file2.ssim test/acr_dm/file3.ssim; true
garden.flower  flower:rose  color:yellow  language:romance  leaf:compound
garden.flower  flower:tulip  color:red  language:friendship  leaf:strap
garden.flower  flower:orchid  color:white  language:happiness  leaf:oblong
# acr_dm.missingcolumn  row:"garden.flower  flower:lily"  attr:leaf  remedy:"bin/acr  -query:garden.flower:% -write:Y"  comment:"keep the row, then run the remedy once data/dmmeta/field.ssim holds the field"
<<<<<<< test/acr_dm/file2.ssim
garden.flower  flower:lily  color:white  language:sweet
=======
>>>>>>> test/acr_dm/file3.ssim
garden.flower  flower:lotus  color:pink  language:purity  leaf:round
garden.flower  flower:iris  color:blue  language:luck  leaf:sword
# acr_dm.missingcolumn  row:"garden.flower  flower:daisy"  attr:language  remedy:"bin/acr  -query:garden.flower:% -write:Y"  comment:"keep the row, then run the remedy once data/dmmeta/field.ssim holds the field"
<<<<<<< test/acr_dm/file2.ssim
=======
garden.flower  flower:daisy  color:orange  leaf:spatula
>>>>>>> test/acr_dm/file3.ssim
```

Merging **file2** with **file4** does not settle either.  Both add the row `lily`, with
a different color and at a different place, and file4 adds `daisy` without the
`language` that file2 added.  File2 deletes `dahlia` and `carnation`, to which file4
adds only the new `leaf`, and file4 deletes `lotus`, to which file2 adds only the new
`language`, so each delete stands.

```ssim
inline-command: acr_dm test/acr_dm/file1.ssim test/acr_dm/file2.ssim test/acr_dm/file4.ssim; true
acr_dm.moveconflict  row:"garden.flower  flower:lily"  follows:"garden.flower  flower:iris"  wanted:"garden.flower  flower:orchid"  cycle:N  source:2
garden.flower  flower:rose  color:yellow  language:romance  leaf:compound
garden.flower  flower:tulip  color:red  language:friendship  leaf:strap
garden.flower  flower:orchid  color:white  language:happiness  leaf:oblong
garden.flower  flower:iris  color:blue  language:luck  leaf:sword
# acr_dm.missingcolumn  row:"garden.flower  flower:daisy"  attr:language  remedy:"bin/acr  -query:garden.flower:% -write:Y"  comment:"keep the row, then run the remedy once data/dmmeta/field.ssim holds the field"
<<<<<<< test/acr_dm/file2.ssim
=======
garden.flower  flower:daisy  color:orange  leaf:spatula
>>>>>>> test/acr_dm/file4.ssim
# acr_dm.moveconflict  row:"garden.flower  flower:lily"  follows:"garden.flower  flower:iris"  wanted:"garden.flower  flower:orchid"
<<<<<<< test/acr_dm/file2.ssim
garden.flower  flower:lily  color:white  language:sweet
=======
garden.flower  flower:lily  color:pink  leaf:bowl
>>>>>>> test/acr_dm/file4.ssim
```

#### Two branches that move one field
<a href="#two-branches-that-move-one-field"></a>

The ancestor lists the fields `a`, `b`, `c` and `d` of a ctype `ns.C`, in that order.
One branch moves `b` after `c`, and the other moves it after `d`.  The result keeps the
rows neither branch moved, and names the two positions above the conflict:

```bash
$ acr_dm test/acr_dm/movecfl1.ssim test/acr_dm/movecfl2.ssim test/acr_dm/movecfl3.ssim
acr_dm.moveconflict  row:"dmmeta.field  field:ns.C.b"  follows:"dmmeta.field  field:ns.C.c"  wanted:"dmmeta.field  field:ns.C.d"  cycle:N  source:2
dmmeta.field  field:ns.C.a  arg:i32  reftype:Val  dflt:""  comment:""
dmmeta.field  field:ns.C.c  arg:i32  reftype:Val  dflt:""  comment:""
# acr_dm.moveconflict  row:"dmmeta.field  field:ns.C.b"  follows:"dmmeta.field  field:ns.C.c"  wanted:"dmmeta.field  field:ns.C.d"
<<<<<<< test/acr_dm/movecfl2.ssim
dmmeta.field  field:ns.C.b  arg:i32  reftype:Val  dflt:""  comment:""
=======
dmmeta.field  field:ns.C.b  arg:i32  reftype:Val  dflt:""  comment:""
>>>>>>> test/acr_dm/movecfl3.ssim
dmmeta.field  field:ns.C.d  arg:i32  reftype:Val  dflt:""  comment:""
```

Resolve it by keeping one copy of `b` and putting it where it belongs.

### Caveats
<a href="#caveats"></a>

- The merge driver is a setting in the local git config.  A clone that never ran
  `gitconfig-setup` merges ssimfiles as text, line by line, with no idea of keys or of
  field order.
- A clean merge is not a checked merge.  `amc`, `acr -check % -x` and `bin/normalize`
  accept a file whose field order no branch wrote, because each checks the tree against
  itself.  Read the result of a merge that touched the order of `dmmeta.field` rows.
- A rename that also edits the row and moves it, as acr sorting by the new key does,
  reads as a delete and an unrelated add: a column the other file added to the old row
  goes with the delete, and the row under the new key conflicts as a row without that
  column.
- When one file adds rows before a row that both files add at one place, the order of
  those rows depends on which slot holds which branch.
- Two files that add one row place it at one place when the nearest row above it that
  both files show is the same row.  A file that also moves rows around the new one can
  make that row differ and report a conflict where a reader sees agreement.
- A position conflict reads as two identical rows.  The `# acr_dm.moveconflict` line
  above it is what says which positions disagree; delete it along with the markers.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

The ssim database `acr_dm` loads for itself, `data` by default.  It holds
`dmmeta.dispsigcheck`, so a merge refuses to run under a schema its executable was not
built for.  The files being merged are the positional arguments.

#### -arg -- Files to merge: older ours theirs...
<a href="#-arg"></a>

The files, in git's order: the common ancestor, this branch's version, then the other
one.  More than three are accepted, and each extra file is one more branch read against
the same ancestor, with one marker per side in a conflict.

#### -write_ours -- Write result to ours file
<a href="#-write_ours"></a>

Writes the merged result over the second file, which is what git reads back from a merge
driver.  It takes effect when three or more files are given.  Without it the result goes
to stdout, which is how to inspect a merge without touching an input.

#### -msize -- Conflict marker size
<a href="#-msize"></a>

The number of characters in each conflict marker, 7 by default.  Git passes its own
marker size here, which is longer for a file whose content already holds a run of seven
angle brackets.

#### -anchor -- Print each row's anchor, the row it was placed after
<a href="#-anchor"></a>

Adds `acr_dm.follows:` to each row of the result, naming the row it was placed after.
An empty value is the start of the file.  Read it when a row comes out somewhere
unexpected.

#### -rowid -- Print acr.rowid, each row's position in the merged file
<a href="#-rowid"></a>

Adds `acr.rowid:` to each row of the result, a number that rises through the file.  `apm`
reads it back through `acr -replace` to keep each group of rows in the order the merge
chose.

#### -path -- Path of the merged file in the tree, as git's %P names it, for the remedy
<a href="#-path"></a>

Names the file in the tree that the merge writes, which `gitconfig-setup` passes as
git's `%P`.  The `remedy:` of an `acr_dm.missingcolumn` note then reads that file
(`-in:<path>`), so it works for an ssimfile outside `data/`.  Without it, the remedy
reads the table under `data/`.
