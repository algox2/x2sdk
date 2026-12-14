## acr_dm: Rules
<a href="#acr_dm-rules"></a>

`acr_dm` merges ssimfiles: git runs it as the merge driver for `*.ssim`, and
`apm` runs it to merge the records of a package.  Its rules are `dev.llrule`
rows (`llrule acr_dm`) and the comments of `cpp/acr_dm/acr_dm.cpp`; its usage is
in [txt/exe/acr_dm/README.md](/txt/exe/acr_dm/README.md).  What follows is the
design those do not state.

The hazard of this tool is a wrong file that looks correct.  Its output is a
well-formed ssimfile either way, `amc` regenerates from it, every target builds,
and no check downstream asks whether the file still says what both branches
said.

### What a merge of ssimfiles is
<a href="#what-a-merge-of-ssimfiles-is"></a>

An ssimfile is a set of rows, and a key identifies a row.  Each file states the
rest about a row: the value of each attribute, the text of the lines above it,
and the row it comes after.  A merge applies one rule to each of those
separately:

- a file that lacks the attribute, or the whole row, gives it the value
  "absent";
- one value stands;
- two values with the base file's among them are one file changing it, and the
  change stands;
- any other set is two files disagreeing, and it goes in the file between
  markers.

The design states the rule once and applies it to a row's position exactly as
to its `comment:`.  A merge that treats position as a property of the algorithm
has some case where it discards a file's decision about order, because no value
in the merge represents that decision.

A delete is a change of every attribute the row had in the base file to
absent, so it merges with a change from another file to one of those by the
same rule.  The earlier design let a delete
win, on the reading that the key names a role and the delete says the role is
gone.  It discarded the other file's change with no marker: a value set, a
column added, a key renamed away from a row the other file edited.  Each of
those is a statement about the row that one file made and no file revoked.
An attribute the base row lacked had no value for the delete to revoke, and
it goes with the delete: a schema change adds a column to every row of a
table, and the rule would otherwise put a conflict into every rebase of every
branch that deleted a row of that table.  A key rename conflicts with a change to an attribute the old row had.  A
column added to the old row moves with the rename onto the row under the new
key, since dropping it with the delete loses a value one file set, such as
timeout:600.  The driver sees a rename only as a delete and an add, so it
matches one by signature: the deleting file added, anywhere in the file, a row
of the same table with the same attributes, the text above it included, under
another key, and no other row that file deleted, kept or added has that
signature.  acr writes a file sorted by key, so a renamed row usually moves, and
an earlier design that matched only between the same base rows missed most
renames.  A kept row counts because in a table whose rows say little apart from
the key, an unrelated delete and add share a signature with each other and with
the rows around them.  Where a signature is shared, or the deleting file added a
differing row of the table at the deleted row's place, the added attribute
conflicts, and so does an addition that cannot move onto the new row, such as
text above the old row.  A delete with neither takes the column with it.  What remains is a rename that also edits the
row and moves it: it shares no signature and no place, reads as a delete and an
unrelated add: the column goes with the delete, and the row under the new key
conflicts as a row without the column.  A move of a row another file deletes goes
with the delete: the move test is greedy, so a row moved up reads as every row
it jumped over moving down, and a delete of any of those would conflict.

Absent is one value whether the file lacks the attribute or the row.  A file
that removes an attribute and a file that deletes its row agree, since neither
leaves a value to print.  Comptests acr_dm.RemoveAttr, DeleteChange, DeleteAdd,
RenameAdd and MissingColumn check the cases (`acr_dm.absent`).

A row that one file adds lacks every attribute that another file added, and the
absent rule merges it without them.  A new field is the common case: one file
adds the column `lib` to every row of `dev.badline`, another adds the row
`bash_splice` without it, and the merge prints that row without `lib`, which
acr then rewrites with the field's default, and bin/normalize refuses the diff.
The driver reads no schema it can trust for the value: during a rebase the
working tree holds one side's `field.ssim`, which lacks the other side's field,
and a value copied from the other rows is a guess.  So an attribute that a file
gives to every row of a table that it shows, new rows included, and that the base
gives to no row of the table, is a column of that file, and
a row that another file adds to the table without it conflicts, under a note
`acr_dm.missingcolumn` naming the row, the column and the remedy, an acr
command that rewrites the merged file (`-path`, git's `%P`) with `-write`.  Resolving takes one step: keep the row, and once the
tree's `field.ssim` holds the field, the remedy rewrites the table from the
schema, gives the row the field's default, and drops the note line.  A row that any file
gives the column, or a rename that carries it, merges.  A file that gives an
attribute to some base rows of the table only adds no column, and a new row of
that table merges as before.

An attribute's place in its row follows the same thinking as a row's place in
the file.  An attribute new to a row goes after the attribute before it on the
line that showed it.  The order of attributes carries no meaning (acr prints a
row's fields in schema order), so a place two files disagree about takes the
place whose attribute name sorts first, with no conflict, and the rows sort
once after loading so no file's turn decides.  Appending it puts a column that upstream added before
`comment:` after it in the merged file, so every row differs from upstream's
by the column's place, and a 600-line diff with every value intact reads as a
column dropped.  Two files that add runs of attributes at one place order the
runs by the name of each run's first attribute, and each run keeps its own order, as
two runs of rows at one anchor order by their first key.

### Position is a tree
<a href="#position-is-a-tree"></a>

A row hangs off the row it follows, and the merged file is a walk from a virtual
row that stands for the start of the file.  Rows a file adds one after another
form a run, and the run hangs off one anchor as a unit.

The design people expect records each row's predecessor as a value of the row
and merges it by the rule above.  It is more uniform, and it fails: a row one
file inserts changes the predecessor of the row below it, so two files that
insert at one place both change that predecessor, and every such pair of inserts
conflicts.  A run leaves the rows around it as they were, so position is a tree
with its own conflict rule, stated to match.  Move conflicts still form chains
of anchors as long as the file, and the print walk keeps its own stack for them
(`acr_dm.depth`, rule cpp.recursion).  The print walk of the anchor tree drops
the rows of a cycle from the result, which is why a cycle is a conflict
(`acr_dm.cycle`).  A table is order-dependent when acr prints `acr.rowid` for it
(`acr_dm.order`).

Anchoring each row on the row directly above it fails the same way.  It reads
naturally and keeps a branch's additions together, but a file that one branch
adds whole shares no row with the base, so every row anchors on the row above
it.

Two files that add one row state its place once each, and the test compares
the nearest row above it that both files show.  Rows only one of the two has
stay out of the comparison, so a file that adds rows around the shared one
agrees with the other.  Comparing the immediate predecessor instead conflicts
whenever one file adds a second row next to the shared one.  On a conflict the
row hangs alone off the place whose key sorts first, as a move conflict does.

### Invariants
<a href="#invariants"></a>

- Every statement a file makes about a row, the value or absence of each
  attribute, the text above the row and its place, ends in the result as made,
  as agreed by every file that made one, or between markers with a nonzero
  exit, with one exception: another file's delete of the row revokes an
  attribute new to the row, text added above it and a move of it, which go
  with the delete and exit 0 (comptests acr_dm.DeleteAdd, MoveDelete), unless
  a rename carries the attribute onto the row under the new key.
- The result is the same whichever argument slot holds a branch
  (`acr_dm.symmetry`), except one gap (`acr_dm.gap`, comptest `acr_dm.Symmetry`):
  when one file adds rows before a row that both files add at one place, those
  rows print after it in one slot order.  Runs at one anchor order by their first
  key, and the shared row opens the run of the file read first.  The rows either
  file adds after the shared row hang off it, so they order by key, and move
  with it on a move conflict, in either slot order.
- A row whose attributes no file changed prints its attributes in the order the
  base file wrote them, and an attribute a file added stands where that file put
  it.

### Driver and inputs
<a href="#driver-and-inputs"></a>

- `acr_dm.visible`: git keeps the ours file a failed driver leaves; in a rebase
  that file is upstream's, unmarked and missing the branch's rows.
- `acr_dm.missing`: a missing input would read as a file that deletes every row;
  apm merges an empty one for a package that dropped every record.
- `acr_dm.driver`: the script builds acr_dm in the tree it sits in, which in the
  code checkout is the work tree's own during a merge; `bin/gitconfig-setup`
  installs the code checkout's line, and every rebase gli makes runs it first.
- `acr_dm.schema`: git runs the driver at the top of the checkout, which in a
  dataset holds no `data/`, so the script passes `-in` its own tree's `data/`.

Two checkouts keep their tables as ssimfiles: the code checkout, and a
dataset checkout, a clone of a repository of tables that a tool keeps beside the code.
Every git merge in either merges its ssimfiles row by row through
`bin/acr_dm-merge`.  The script finds `acr_dm`, `bin/abt` and the schema in
`data/` under the tree it sits in, not under the working directory, so it runs
from any checkout git starts it in.

- The code checkout takes the attribute from its committed `.gitattributes` and
  the line from `bin/gitconfig-setup`, which names `bin/acr_dm-merge` relative to
  the checkout's top.
- A dataset checkout holds no `bin/` and no `data/`.  Every tool step that merges
  there (the merge and the landing of a dataset branch, a pull, the carry of
  rows after an update) first calls
  `lib_git::InstallMergeDriver`, which writes the attribute
  `*.ssim merge=acr_dm` to the dataset's `info/attributes` and a line naming the
  code checkout the tool runs from by its absolute path.  That checkout's schema
  reads the dataset branch that follows its branch by name.
- The attribute lives in `info/attributes`, not in a committed `.gitattributes`
  of the dataset: git reads attributes from the work tree it merges into, so a
  dataset branch forked before such a commit would still merge as text.
  `info/` sits in the common git directory, so one write serves every worktree
  of the dataset.
- Each key is written only when its value differs, since worktrees share one
  config file and its lock.  A linked dataset serves several code worktrees, and
  its line names the one that last ran a tool.  A line whose checkout is gone
  merges as text, prints `acr_dm-merge.missing` and reports a conflict; the next
  tool run names its own checkout.
