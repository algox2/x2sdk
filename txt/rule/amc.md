## amc: Rules
<a href="#amc-rules"></a>

`amc` reads the ssim database and writes the generated C++ under `cpp/gen` and
`include/gen`, and the projections into other languages.  Its rules are `dev.llrule`
rows (`llrule amc`) and the comments of `cpp/amc/`.  Its output is committed, so a
rebuilt `amc` that regenerates the tree byte for byte is the check over every rule.
What follows is the design that the source does not state.

### Decisions
<a href="#decisions"></a>

**amc reads no table it writes.**  A table that amc both read and wrote would make one
run's output depend on the previous run's.  A table that amc wrote outside `gendb` would
read to every other tool as input.  So every table amc writes is in `gendb`, and an edit
to a `gendb` row lasts until the next run.

**A side table the input lacks fails the run.**  Read as zero rows, a missing table would
generate an empty enum, registry or symbol block and exit 0.  An empty table file is how a
directory says that a table is present and empty.  A file input has no row that says it,
so a test universe that needs an empty side table is a directory.  Stdin reads once, so
under `-in_dir:-` side tables come from `data`, and the `amc.sideload` notice says so.  Side tables are a gconst's values, a
gstatic's or gfunc source's rows and a gsymbol's table (`amc.sidetable`).

**A library's policy reaches generated code as a call.**  Every tool reads `-help`,
`-version`, `-debug` and the other common options, and what each one does is algo_lib's
choice.  Emitted into each tool's `ReadArgv`, that choice would be algo_lib's code edited
in amc, copied into every program, and selected by a test on a field name.  So algo_lib
writes `cmdline_OnArgv`, a `dmmeta.ffunc` row with `extrn:Y` declares it, and amc emits
the call.  A library whose hook binds commands through a gfuncargv writes `<hook>_OnArgv`
the same way.

**A function that runs hand-written code may throw.**  Clang reads `nothrow` as
`noexcept`, so an exception that reaches such a function ends the process before any
`catch` sees it; GCC lets it through.  A step and a hook run between two transactions,
and a `vrfy` there has to reach the caller that reports it.  `OnXref`, `OnUnref` and
`Userinit` run in the middle of an insert, a remove or an allocation, where unwinding
would leave a half-updated table, so they stay leaves.

**A child's memory limit is `RLIMIT_DATA`.**  On Linux 4.7 and later it counts private
writable mappings (the heap, malloc's arenas once written, thread stacks) and leaves out
the shared segments, so the rings and boards of a node cost the child nothing.  An older
kernel caps only the `brk` heap.  `RLIMIT_AS` counts each mapping in full, and a child
that maps a segment larger than its limit would fail to map it.

**A generated reader skips an unknown attribute.**  A row on disk or on a durable log
outlives the build that wrote it, and a field removed from the schema leaves its attribute
on every older row.  A finput with `strict:N` skips a row it fails to read, so a reader
that refused the row would drop it silently.  A parser of typed input (amc's own load, the
`gli` `-filter` and `-set` attributes, the `acr_compl` request line) sets
`algo_lib::_db.strict_attr`, so a typo in `data/` still stops amc at its row.  `acr.rowid` is skipped by
`_ReadFieldMaybe` with or without `strict_attr` (amctest ReadTupleUnknownAttr)
(`amc.readattr`).

**A finput's update refuses the field it fails to copy.**  The process that answered the
command mutates its own row before it publishes the change.  An update that left a field
behind would report success there, and every other process would go on enforcing the old
value.  The update puts the row back through `InsertMaybe` on a hash and
`Insert` on a Bheap or Atree (`amc.finputupdate`).

**A write buffer closes at its ceiling.**  Say a gateway answers a client that keeps
asking and stops reading.  The backlog then only grows, while a client that reads drains
it whatever size of answer it asked for.  Every answer is a reserve write whose caller
never checks the result, so refusing one write would hand the client a stream with a hole
in it.  The buffer therefore closes, and one answer of any size goes to a buffer below
the ceiling.  The congestion marks are fractions of the reserve, so a buffer that grew
keeps its threshold.

**A connection ends after the last message its peer sent.**  Say a NATS client writes
95KB of publishes and closes.  The gateway reads 64KB per pass, so the hangup arrives
while two thirds of the burst wait in the read buffer.  The read side therefore treats the
hangup as one more read event, and the end reaches the handler after the last message.

**A message prints by its schema.**  The cases live in the generated
`<Header>Msgs_PrintFmt`, so a generic library stays tied to no protocol, and a new message
prints correctly by being declared.  A fixed field of a message that header stripping
keeps (a file chunk's offset, a ssim record's verb) looks to the schema like a header, so
the `strip` flag says which messages are layers.  A nested print passes the nested
message's own length, so a forged record prints as its bytes and no printer reads
past its message (`amc.printbound`).  Varlens share one area at the message's
full size; a `gendb.msgfield` row's offset, width and aux mean what its fldtype
says (`amc.varlen`).

**A dispatch is projected by a `displang` row.**  Deriving it from "every message is
projected" would select every executable's `In`, `Shm` and `Syscmd` dispatch the moment a
protocol namespace is projected, about thirty in a large tree.  A client's dispatch also
lives in a library namespace, which an `nslang` row does not project.

**The access list above a struct leaves Base out.**  Every message of a protocol embeds
the header, each in its own author's namespace.  A header's list would name the few
messages beside it and none of the hundred elsewhere, and read as the whole answer.

**A delete keeps the stack flat whatever the tree's depth.**  A row whose ctype holds
rows of its own ctype through a cascdel index (`lib_json.FNode.c_child`) is a
tree that input can make deep, such as a JSON document.  A cascade delete that recursed once per level ran out of stack near 100K
levels.  So the Uninit of such a ctype first deletes the rows under the row in a
loop.  The loop steps down through any Ptr, Ptrary, Llist, Bheap or Atree index of
the ctype to a child whose Upptr names the row.  It deletes a row that holds no such
child, and climbs back through that row's Upptr.  The cascdel calls that follow
find those indexes empty, so each level of the walk costs two stack frames, and the
delete allocates nothing (atf_amc `CascdelDeepChain`).  A child reached through a
Thash or Blkhash index, or through an index whose parent is found other than by an
Upptr on the child, still costs one frame per level.  Neither hash gives a row in
O(1), and only atf_amc's `FCascdel` has such an index.

**A replace leaves the indexes as an insert would.**  `UpdateMaybe` copies the new
values into the row it finds by the primary key.  Before the copy it takes the row
out of every other keyed index (Thash, Blkhash, Bheap, Atree).  After the copy it
puts the row back in each such index, and in each index whose xref has an insert
condition, exactly where the condition holds now.  It also removes the row from a
conditioned index whose condition no longer holds.  A list keeps the row's place
when the row stays in it, and a Ptrary that is neither unique nor heaplike gets
the row through `ScanInsertMaybe`, so it holds the row once.  So a replace that turns a row's insert condition false
takes the row out of a Ptr that holds it.  An index filled by hand
(`inscond:false`) keeps the row as it is.  A Thash, Blkhash or Ptr that another
row holds under the new values refuses the row, as it refuses an insert.  Then
the replace puts back the old values and indexes, sets `algo_lib::_db.errtext`
to the `duplicate_key` message of `XrefMaybe`, counts the refusal in
`algo_lib::_db.trace.tot_update_err`, and returns NULL, so the input function of
the table refuses the row.

**A key longer than a Smallstr hash field names no row.**  A Smallstr field stores at
most its width, and an assignment clips a longer value.  So a Thash keyed by a stored
Smallstr returns NULL from `Find` and `FindRemove` for a key over the width, and its
`GetOrCreate` refuses such a key (NULL, or the `create_error` throw).  Two keys that
share their first width chars therefore never find each other's row, and a caller
whose key can run long fits it to the width itself, for instance as a head of the
key and a hash of the whole key.  A substr hash field stores no value: it is a view of
its source field, so its lookups compare the whole key (atf_amc
`ThashSmallstrKey`).

### Steps, namespaces and bookkeeping
<a href="#steps-namespaces-and-bookkeeping"></a>

- `amc.nsfile`: a generated file opens with its namespace's license, and
  `gen_ns_write` writes it in that namespace's turn.
- `amc.cppsym`: `gendb.cppsym` registers ctype structs, fconst and gconst
  constants, pnew constructors, gsymbol strings, gstatic references and `extrn:Y`
  functions; `apm.mixedfile` and `src_ed` read it.
- `amc.armbit`: a library step gets a tree-wide bit at the top of its band's mask;
  an executable numbers its own steps from the bottom, in `Steps()` order.
- `amc.memcheck`: the memory checker marks through `MemcheckedPoolQ` and
  `MarkElemQ` (cpp/amc/tpool.cpp).
- `amc.gfunc`: with a gfuncsrc, amc declares each function in the row's namespace
  and assigns it at the end of that namespace's `FDb_Init`.
- `amc.passorder`: a step that composes a message (heartbeat, serve) is in band
  work, one that moves buffered bytes out is in output; only work and idle have a
  time hook heap.
- `amc.projlayout`: `CountStructField` records each member's offset on
  `amc.FField.offset` as it writes that member's `algo_assert`.
- `amc.langstep`: Rust has one crate root, the namespace holding a projected
  dispatch, so `lang_rs` walks every namespace.
- `amc.scanzero`: a scanner that holds a valid length of 0 is a refused command
  that waits its turn; the `Fbuf` ceiling check is `amc.fbuf_ceiling`.

### Naming a record in generated code
<a href="#naming-a-record-in-generated-code"></a>

A generated function names the container that it reaches a record through `parent`, and
the record that it acts on `row`.  `c_ssimfile_InsertMaybe(FCtype& parent, FSsimfile& row)`
reads as: reach into this container, act on that record.  Three functions produce the
names around them:

- `Instname(ctype)`: what the ctype contributes to an identifier, its name in lower_under
  with the leading `F` dropped.
- `Varname(ctype)`: the variable that holds a record of it, `_db` for a global and the
  instname otherwise.
- `Refname(ctype)`: what a body calls the container, the Varname for a global and
  `parent` otherwise.

#### Why the parameter is a fixed word
<a href="#why-the-parameter-is-a-fixed-word"></a>

A parameter named after its ctype collides with the locals amc emits.  Every generated
body that aliases its argument calls it `row`, so a ctype whose derived name is `row`
shadows the alias.  About thirty ctypes in the tree collide the same way against locals
such as `ctype`, `msg`, `cmd`, `err`, `child` and `base`.  A reserved word never collides.
It also lets two generators agree on one argument's name by construction: the Atree child
`Init` writes into the function that the ctype's own `Init` declares.  The Atree
generator's tree-parent identifier is `up`, since `parent` is reserved.

#### An identifier that names a variable keeps the underscore
<a href="#an-identifier-that-names-a-variable-keeps-the-underscore"></a>

A trace counter is `_db.trace.alloc__db_malloc`, with the double underscore, because the
counter names the variable that holds the pool, and for a global that variable is `_db`.
`lib_ams` recovers a pool's metric name by stripping the three leading components of that
spelling.  A counter built from the instname reads `alloc_db_malloc`; it compiles and
passes, and every metric name is wrong.  A hook's generated ctype takes the Varname too;
static hook functions, ptrary membership fields, `CopyIn`, `CopyOut` and the `$xfname`
prefix name a type and take the Instname.

#### Init and Uninit name their record `parent`
<a href="#init-and-uninit-name-their-record-parent-"></a>

Around a hundred field-level generator sites splice text into `Init` and `Uninit`, and in
their scope the enclosing record is the container, `$parname`.  Two fixes fail.  Rewriting
the splice sites misses the replvars whose values carry `$parname` (`$Root`, `$NElem`,
`$parelems`, `$lenexpr`), which resolve at the point of use.  Rebinding `$parname` for an
`Init` tfunc corrupts the standalone functions the same tfunc declares on the container
(`$name_EmptyQ($Parent)`).  Naming the argument `row` needs an emission layer that knows
each target function's argument name, and `Ins` takes a buffer.

### Writing a generator
<a href="#writing-a-generator"></a>

A generator is read for the code it writes.  Consider the line that binds a command's
function in `FDb_Init`, built with stream operators:

```c++
init->body << ns_Get(*index->p_field) << "::" << name_Get(*index->p_field) << "_Find(" << keylit << ")->"
           << name_Get(hook) << " = " << bound << "; // gfunc:" << gfunc.field << eol;
```

The reader runs the expression in their head to see what it prints, and a missing `::`
stays invisible until the generated tree fails to compile.  The same line written as a
template shows its output:

```c++
Set(R, "$index", tempstr() << ns_Get(*index->p_field) << "::" << name_Get(*index->p_field));
Set(R, "$keylit", keylit);
Set(R, "$hookname", name_Get(hook));
Ins(&R, init->body, "$index_Find($keylit)->$hookname = $bound; // gfunc:$gfunc");
```

`cpp/amc/gfunc.cpp` and the tfunc generators in `cpp/amc/hook.cpp` follow the
generator rules (`llrule amc`: `replscope`, `funchelper`, `varprefix`).  A `$`-expression takes
the shortest key that matches: with `$hook` defined, `$hookname` reads as `$hook`
then `name`.
