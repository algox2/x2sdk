## amc - Algo Model Compiler: generate code under include/gen and cpp/gen
<a href="#amc"></a>

`amc` reads the ssim tables under `data/` and writes the C++ that implements
them under `cpp/gen/` and `include/gen/`.  Every executable in the repo is built
from that output, `amc` included.  Run it with no arguments after any change to
the schema, and it brings the generated tree back in line with the tables.

### Syntax
<a href="#syntax"></a>
```usage
amc: Algo Model Compiler: generate code under include/gen and cpp/gen
Usage: amc [[-query:]<string>] [options]
    OPTION        TYPE    DFLT    COMMENT
    -in_dir       string  "data"  Input ssim: a directory, one file, or - for stdin
    [query]       string  ""      Query mode: generate code for specified object
    -out_dir      string  "."     Root of output cpp dir
    -proto                        Print prototype
    -showcomment          Y       Show generated comments
    -report               Y       Final report
    -e                            Open matching records in editor
    -derive                       Derive and write the amc-owned tables; generate no source
    -fixpad                       Print field rows in the order that packs each struct; generate no source
    -verbose      flag            Verbosity level (0..255); alias -v; cumulative
    -debug        flag            Debug level (0..255); alias -d; cumulative
    -trace        string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                         Print help and exit; alias -h
    -version                      Print version and exit
    -signature                    Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

#### Regenerating the tree
<a href="#regenerating-the-tree"></a>

A plain `amc` loads every ssimfile under `data/` and generates code for every
namespace.  Each namespace gets three files: `cpp/gen/<ns>_gen.cpp` holds the
function bodies, `include/gen/<ns>_gen.h` the declarations, and
`include/gen/<ns>_gen.inl.h` the inline bodies.

A large namespace compiles faster as several `.cpp` files built in parallel.
Each row of ssimfile:dmmeta.cppsplit, keyed `<ns>.<prefix>`, adds a split
point: the ctypes whose names sort, in byte order, from that prefix up to the
next split point go into `cpp/gen/<ns>_gen_<prefix>.cpp`, and the ctypes whose
names sort below the first prefix stay in `cpp/gen/<ns>_gen.cpp` with the code
the whole namespace shares.  Inside each file the ctypes keep their namespace
order.  Every file opens with the same includes and the prototypes of the
namespace's private functions, which in a split namespace are neither static
nor inline.  A ctype's file depends on its name and the split points alone, so
a change to one ctype changes one `.cpp` file, and git diffs stay small.  Each
split point needs its `dev.gitfile` row, which `acr -check -x` requires, and a
`dev.targsrc` row under the target that compiles `<ns>_gen.cpp`, which the
`gitfile` citest of `atf_ci` requires of every tracked `.cpp` file.  `acr dmmeta.cppsplit` lists the split points; move
one when its file grows far past the others.

A namespace that holds a
projected ctype also gets a file in each language it is projected into, such as
`ts/gen/<ns>_gen.ts` (see [foreign-language projection](/txt/exe/amc/lang.md)).  `amc` writes a file only
when its contents changed, so an up-to-date tree comes out of a run untouched.

The same run rewrites a set of tables that `amc` owns: `gendb.ctypelen`,
`gendb.dispsig`, `gendb.payloadhdr`, `gendb.msg`, `gendb.msgfield`,
`gendb.tracefld`, `gendb.tracerec` and `gendb.cppsym`.  `amc` computes
their rows from the rest of the schema and writes them through `acr`.  Never
edit these tables by hand, since the next run puts them back.

The run ends with a `report.amc` line that counts what it generated and wrote.
A full run over this tree generates ~2M lines in ~630 files, and
`n_filemod:0` means the tree was already current.  The generated output is
committed, so `git diff` after a run shows what a schema change did to the code.
[acr_ed](/txt/exe/acr_ed/README.md) runs `amc` itself after every `-write`, so a
schema edit made through it needs no separate run.

#### Printing the code for one ctype or function
<a href="#printing-the-code-for-one-ctype-or-function"></a>

Give `amc` a query and it prints generated code to stdout and writes nothing.
The query is `ctype:<regx>`, `func:<regx>`, or a bare regx that searches both.
A ctype prints as its struct declaration, with its constants when it has any.
A function prints as its body, or as its prototype under `-proto`.  A regx with
no dot in it names a namespace, so `amc algo_lib` means `amc algo_lib.%`.

A generated function's key is `<ctype>.<field>.<name>` for a field's function
and `<ctype>..<name>` for the ctype's own.  The `// func:` comment above each
function prints its key, so a broad query shows the keys a narrow one can ask for.

#### Editing the records before a run
<a href="#editing-the-records-before-a-run"></a>

`amc -e <query>` opens the records the query names in `$EDITOR`, through
`acr -e`, together with their whole cross-reference tree.  A bare regx
selects the `ns`, `ctype`, `field` and `dispatch` records it matches.  When you
save and quit, `amc` runs a normal regeneration over the edited tables.  A
failed edit stops `amc` before it generates anything.

#### Deriving the amc-owned tables only
<a href="#deriving-the-amc-owned-tables-only"></a>

`amc -derive` rewrites the tables listed above and generates no source.  A
namespace that compiles one of those tables into its code, as a `gstatic`, reads
the table's file at the start of the run.  A run whose derivation changes the
table therefore generates that namespace from the old rows.  Run `amc -derive`
first and a plain `amc` after it, and the second run reads the new rows.

### See also
<a href="#see-also"></a>

- [Code generation](/txt/openacr/codegen.md) sets `amc` in the pipeline from
  ssim to binary, and [the amc intro](/txt/exe/amc/intro.md) explains why the
  generator exists.
- [The reftype index](/txt/exe/amc/reftype.md) lists every reftype a field can
  have, with one page each for its options and the functions it generates.
- The feature pages describe each kind of code `amc` produces:
  [pools](/txt/exe/amc/pool.md), [xrefs](/txt/exe/amc/xref.md),
  [inheritance](/txt/exe/amc/inheritance.md), [I/O](/txt/exe/amc/io.md),
  [runtime](/txt/exe/amc/runtime.md), [reflection](/txt/exe/amc/reflection.md),
  [command lines](/txt/exe/amc/cmdline.md), [strings](/txt/exe/amc/string.md),
  [enums](/txt/exe/amc/enum.md), [decimals](/txt/exe/amc/decimal.md),
  [bitsets](/txt/exe/amc/bitset.md), [charsets](/txt/exe/amc/charset.md),
  [regular expressions](/txt/exe/amc/regx.md),
  [big-endian fields](/txt/exe/amc/bigendian.md),
  [size assertions](/txt/exe/amc/csize.md), [protocols](/txt/exe/amc/proto.md),
  [dispatches](/txt/exe/amc/dispatch.md), [presence masks](/txt/exe/amc/pmask.md),
  [varlen fields](/txt/exe/amc/varlen.md), [FAST](/txt/exe/amc/fast.md),
  [protobuf](/txt/exe/amc/pbuf.md), [Thrift](/txt/exe/amc/thrift.md), [Kafka](/txt/exe/amc/kafka.md),
  [subprocesses](/txt/exe/amc/exec.md), [byte buffers](/txt/exe/amc/fbuf.md),
  [hooks](/txt/exe/amc/hook.md), [trace counters](/txt/exe/amc/trace.md),
  [TypeScript](/txt/exe/amc/js.md) and
  [foreign-language projection](/txt/exe/amc/lang.md).
- The backend pages cover `amc`'s own internals: the
  [pipeline](/txt/exe/amc/backend/pipeline.md), the
  [tclass and tfunc model](/txt/exe/amc/backend/tclass-tfunc.md), the
  [output layout](/txt/exe/amc/backend/output.md),
  [extending amc](/txt/exe/amc/backend/extending.md) and the
  [data model](/txt/exe/amc/backend/data-model.md).
- [amc_vis](/txt/exe/amc_vis/README.md) draws the access paths `amc` generates,
  [amc_gc](/txt/exe/amc_gc/README.md) finds records a target can do without,
  and [atf_amc](/txt/exe/atf_amc/README.md) tests the generated code.

### Examples
<a href="#examples"></a>

```bash
amc                                     # regenerate everything that changed
amc dmmeta.Ctype                        # print the generated struct for dmmeta.Ctype
amc dmmeta.Ns..Print                    # print the body of one generated function
amc 'amc.FDb.ind_ctype.%' -proto        # list the functions of one index, with comments
amc 'func:dmmeta.Ctype..%' -proto -showcomment:N   # bare prototypes, one per line
amc -e ctype:dmmeta.Ns                  # edit a ctype and its fields, then regenerate
amc -out_dir:                           # load and generate without writing, to check the schema
sandbox amc -reset -diff -- amc         # run amc in the amc sandbox and show the diff
```

A query prints the code and then the report line:

```
$ amc 'amc.FDb.ind_ctype.%' -proto -showcomment:N
inline bool amc::ind_ctype_EmptyQ() __attribute__((nothrow));
amc::FCtype* amc::ind_ctype_Find(const algo::strptr& key) __attribute__((__warn_unused_result__, nothrow));
amc::FCtype& amc::ind_ctype_FindX(const algo::strptr& key);
amc::FCtype& amc::ind_ctype_GetOrCreate(const algo::strptr& key) __attribute__((nothrow));
...
report.amc  n_cppfile:0  n_cppline:9  n_ctype:5135  n_func:165827  n_xref:2547  n_filemod:0
```

### Caveats
<a href="#caveats"></a>

- Nothing under `cpp/gen`, `include/gen` or `ts/gen` survives the next run, so
  change the record the code came from, or change `amc`.
- `amc` reads `data/` strictly.  An attribute that names no field of its ctype
  stops the run with `unrecognized attr` and the file and line that carry it.
- A generation error suppresses all output, so a failed run leaves the tree as
  it was.  The run then prints `amc.no_output` and exits non-zero.
- After a rebase, checkout or pull across a commit that changed `amc`'s own
  source, an `amc` built before it refuses with `amc.stale_binary` and writes
  nothing, since it would drop that change from every file it writes.  Run
  `abt amc -build -install`, then `amc`.  An uncommitted edit to `amc` passes
  the test ([txt/rule/openacr.md](/txt/rule/openacr.md) has the bootstrap for a
  build that fails).
- When you change `amc` itself, run the new binary in the `amc` sandbox with
  `sandbox amc -reset -diff -- amc`.  A broken generator run in the main tree
  overwrites its own generated source, and it can then no longer rebuild
  itself.

### Options
<a href="#options"></a>
#### -in_dir -- Input ssim: a directory, one file, or - for stdin
<a href="#-in_dir"></a>

Where `amc` loads the ssim tables from, `data` by default.  Point it at another
dataset to generate from that schema.  The input is one of three things:

- a directory, which holds one file per table;
- one file, which holds the rows of every table in dependency order;
- `-`, which reads the same rows from stdin.

Some tables `amc` reads a second time, apart from the schema: the value table of
a `gconst`, the rows of a `gstatic` or of a `gfunc` source, and the table of a
`gsymbol`.  It reads them
from the table's file under a directory input, and from the lines of the input
file under a file input.  Stdin is read once, so under `-in_dir:-` these tables
come from `data` of the current directory, and `amc` prints `amc.sideload` with
the first file it reads that way.

#### -query -- Query mode: generate code for specified object
<a href="#-query"></a>

Print the generated code for the ctypes and functions the query names, and
write no files.  The query is `ctype:<regx>`, `func:<regx>` or a bare regx; see
[Printing the code](#printing-the-code-for-one-ctype-or-function).

#### -out_dir -- Root of output cpp dir
<a href="#-out_dir"></a>

The root the generated files and the amc-owned tables are written under, the
current directory by default.  An empty value, `-out_dir:`, writes nothing at
all, which makes a full run a check that the schema generates cleanly.

#### -proto -- Print prototype
<a href="#-proto"></a>

With a query, print each matching function's prototype and leave out its body.
Add `-showcomment:N` for one bare prototype per line.

#### -showcomment -- Show generated comments
<a href="#-showcomment"></a>

With a query, print the comment above each function along with its `// func:`
key.  It is on by default, and `-showcomment:N` strips the comments from the
output.

#### -report -- Final report
<a href="#-report"></a>

Print the `report.amc` line at the end of the run, on by default.  It counts the
C++ files and lines written, the ctypes, functions and xrefs in the model, and
`n_filemod`, the files the run changed.  `-report:N` leaves it out.

#### -e -- Open matching records in editor
<a href="#-e"></a>

Open the records the query names in `$EDITOR`, then regenerate.  A failed edit
stops the run before any code is generated; see
[Editing the records](#editing-the-records-before-a-run).

#### -derive -- Derive and write the amc-owned tables; generate no source
<a href="#-derive"></a>

Rewrite `gendb.ctypelen`, `gendb.dispsig` and the other amc-owned tables, and
write no source.  Run it before a plain `amc` when a namespace compiles one of
those tables into its code; see
[Deriving the tables](#deriving-the-amc-owned-tables-only).

#### -fixpad -- Print field rows in the order that packs each struct; generate no source
<a href="#-fixpad"></a>

Print the `dmmeta.field` rows of each in-memory record in the order that packs
its struct, as key and `acr.rowid`, for `acr -merge -write`, and write nothing.
The normalize citest `amc` runs `amc -fixpad | acr -merge -write` before it
generates, so a new field takes its place in the layout at the next normalize,
and the rows of a record read in its layout order.

```
amc -fixpad | acr -merge -write    # reorder the rows, then run amc
```

A struct's own members follow its field rows.  The members that fields of other
ctypes add (list and index links, a pool's free-list pointer) go in front of
the first own member whose alignment is at most their own, so 8-byte links
lead and a 4-byte hash value fills the gap where the own members drop to 4
bytes.  `-fixpad` sorts the rows by the alignment of the members each adds,
larger first; within one alignment a group whose size is not a multiple of it
goes last, and otherwise the rows keep their order.  The first row stays first,
as the ctype's primary key.  A field amc makes from a row (a Base copy, a hook's
context) moves with it.  Init and Uninit follow the new row order, so a record's
cleanups hold in any order ([Ctype](/txt/exe/amc/reftype/Ctype.md#pitfalls)).
Init calls a row's Userinit at that row, and the Userinit may set the rows
before it (`algo_lib.FDb._db`), so no row crosses a Userinit row: `-fixpad`
packs the rows on each side of it separately.

It moves the rows of a record named `F` and a capital, and keeps the rows of
one whose field order something reads: an ssimfile, a message header, `pack`,
`csize`, `cextern`, `fldoffset`, a language projection, a JSON, protobuf, Kafka,
FAST or command-line codec, a comparison or hash (`ccmp`, `chash`), a string
type, a varlen tail, a ctype used as a `Base`, or one held by value in a ctype
that is no in-memory record.
