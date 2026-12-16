---
order: 1
---

## OpenACR: the framework under X2
<a href="#openacr-the-framework-under-x2"></a>

You never need OpenACR to use X2.  Every tutorial and guide before this page
works without it, in the language you already write.  This page is for the
reader who wants to know what X2 itself is built with, and who may want to
build programs the same way.

[OpenACR](https://github.com/alexeilebedev/openacr) is an open-source framework
for writing programs whose state is a database.  X2 is written in it: the
gateways, the sequencers, the storage, the command-line tools and the samples.
So is most of the other code that AlgoX2 writes.  The same framework was used
to build the Pillar exchange platform, and it has more than fifteen years of
production use in systems that handle hundreds of billions of messages a day
at microsecond latencies.

This page explains the idea from the start, then shows the tools, then points
at worked examples.

### The state of a program is a database
<a href="#the-state-of-a-program-is-a-database"></a>

Take a program that matches orders.  It holds orders, users and symbols.  Each
order belongs to one user and one symbol.  The program needs to find an order
by its id, to walk a user's orders, and to take the best-priced order of a
symbol.

Most programs scatter this state: a map here, a vector of pointers there, a
field that caches a count.  Each structure is correct alone.  The bugs live
between them: an order removed from the map and still in the vector, a count
that missed one path.

OpenACR asks you to describe that state the way you would describe a database:

- A **table** for each kind of record: orders, users, symbols.
- **Fields** for each record, with their types.
- A **key** for each table, and a **reference** wherever one record names
  another: an order names its user and its symbol.
- An **index** for each way the program finds records: a hash of orders by
  id, a list of a user's orders, a heap of a symbol's orders by price.

From that description, OpenACR generates the C++: the structs, the memory
pools that hold them, each index, and the functions that insert, find, walk
and remove.  The generated code keeps the indexes in step with the records.
Removing an order takes it out of the hash, the user's list and the symbol's
heap, because the description says the order is in all three.

The program's whole state then sits in one place, and has one shape that you
can read.  A question such as "which structures can hold an order?" is
answered by a query, not by reading the code.

### The description is a database too
<a href="#the-description-is-a-database-too"></a>

The description is not written in a new language.  It is rows in text tables,
one record per line.  This row says that a program named `samp_hello` has a
global field `next_request_id` of type `x2.RequestId`:

```
dmmeta.field  field:samp_hello.FDb.next_request_id  arg:x2.RequestId  reftype:Val  dflt:""  comment:"Id of the next request"
```

These tables live under `data/` and are kept in git.  They describe more than
data structures: a program's command-line options are rows, the messages it
handles are rows, and the files and libraries of its build are rows.  Because
everything is rows, one query tool reads and edits all of it, a schema change
is a small diff, and tools can check the whole description for consistency
before any code is compiled.

OpenACR is built this way itself.  More than 95% of its own source is
generated from these tables.

### A program runs in small steps
<a href="#a-program-runs-in-small-steps"></a>

The second half of the idea is how the program moves.

An OpenACR program is one thread running a loop.  Each turn of the loop takes
one input, such as a message, a timer or a record that became ready, and runs
one **step** for it.  A step is a short function.  It reads the state, changes
it, and returns.  It never blocks and it never waits for another step.

So the program is a state machine in the plain sense: a state (the database)
and a set of small transitions (the steps).  The state is consistent before
each step and consistent after it, and nothing else runs in between.  Computer
science calls this style
[small-step semantics](https://en.wikipedia.org/wiki/Operational_semantics#Small-step_semantics):
the meaning of a program is given as a sequence of small transitions from one
whole state to the next, and you reason about one transition at a time.

That is where the practical benefits come from:

- **Correctness.**  An invariant, such as "every open order is in its
  symbol's heap", needs to hold only at step boundaries, and every step can
  be checked against it alone.  No lock is needed, because no two steps run at
  once.
- **Replay.**  The same inputs in the same order give the same states.  A
  program that reads its inputs from a stream can be stopped, restarted and
  run again from a checkpoint, and it writes the same output.  X2's
  checkpoints rest on this
  ([Tutorial 4](/txt/x2sdk/tutorials/tut04.md)).
- **Performance.**  One thread with no locks, records in pools laid out for
  the cache, and steps of bounded size give throughput and latency that can
  be predicted.  This is the reason the model comes from exchanges.
- **Testing.**  A test feeds inputs and compares outputs, and a failure
  repeats exactly.

The X2 clients in every language follow the same shape without OpenACR: a
library that holds the client's state, and an event loop that feeds it one
input at a time ([How X2 clients are built](/txt/x2sdk/README.md#apps-on-x2)).
OpenACR is that discipline applied to a whole program, with the code written
for you.

### The tools
<a href="#the-tools"></a>

Four tools cover the daily work.  Each has a reference page.

| tool                                | what it does |
| ----------------------------------- | ------------ |
| [acr](/txt/exe/acr/README.md)       | queries and edits the tables under `data/` |
| [acr_ed](/txt/exe/acr_ed/README.md) | makes common edits in one command: a new program, a new field, a new handler |
| [amc](/txt/exe/amc/README.md)       | generates the C++ from the tables |
| [abt](/txt/exe/abt/README.md)       | builds programs; the list of files and libraries is in the tables |

The cycle is: describe a change with `acr` or `acr_ed`, run `amc`, write the
step functions by hand in C++, and build with `abt`.  You write the logic, and
the generated code does the bookkeeping around it.

### Written by agents, checked by tests
<a href="#written-by-agents-checked-by-tests"></a>

C++ has a reputation: memory errors, slow builds, and bugs that show up in
production.  Two properties of OpenACR take away much of that risk, and they
are also what make it a good fit for coding agents.

**The risky code is generated.**  Allocation, pointers between records,
indexes, parsing and printing are where C++ programs go wrong, and in an
OpenACR program `amc` writes all of it from the tables.  The hand-written part
is short step functions that call generated functions.  An agent, or a person,
writes the logic and never writes a memory pool or a linked list.

**Everything can be queried and checked.**  Because the program is described
in tables, a tool can answer questions that otherwise need a reading of the
whole source:

- `acr` answers "which fields does this record have?" or "which programs link
  this library?" in one command, so an agent looks things up and does not
  guess.
- `acr -check` finds a reference to a record that does not exist before
  anything is compiled.
- [src_ed](/txt/exe/src_ed/README.md) reads and edits source one function at a
  time, by name.
- The rules of the codebase are rows too.  The tree's
  [AGENTS.md](/AGENTS.md) is generated from them, and an agent session loads
  the rules for the files it touches.

**Tests are part of the toolchain.**
[atf_unit](/txt/exe/atf_unit/README.md) runs unit tests.
[atf_comp](/txt/exe/atf_comp/README.md) runs a program with a scripted input
and compares its output with a stored one, and because a step-driven program
gives the same output for the same input, a difference is always a real
change.  [atf_ci](/txt/exe/atf_ci/README.md) runs the gate that every change
passes: the tests, a memory-checker run and a coverage run among them.

### Should you use it
<a href="#should-you-use-it"></a>

OpenACR is always optional.  An X2 client in Go, Rust, Python, TypeScript or
Java is a first-class client, and nothing in X2 works better because the
program on the other end was generated.

It is worth a look when:

- you write C++ and the program holds a lot of related state in memory, such
  as a matching engine, a risk check or a router;
- latency and throughput matter enough that you would otherwise hand-tune
  pools and indexes;
- you want the tools that X2's own developers use, and the samples as they
  were first written.

It costs time to learn.  The model is unlike most frameworks, and the
generated API has its own vocabulary.  If the list above does not describe
your program, use the client for your language.

### Where to go from here
<a href="#where-to-go-from-here"></a>

- [A client in C++ with OpenACR](/txt/x2sdk/advanced/openacr-client.md) builds
  the program of [Tutorial 3](/txt/x2sdk/tutorials/tut03.md) again as an
  OpenACR program: a new target, its options, its state and its message
  handlers, command by command.
- [The OpenACR tutorials](/txt/tut/README.md) teach the framework on its own,
  from a first program with two tables up to scheduling, command lines and
  tests.
- [The OpenACR overview](/txt/openacr/README.md) is the reference: the table
  format, code generation and the runtime.
- The [samples](/txt/x2sdk/getting-started.md#samples) are OpenACR programs.
  Each one's tool reference, `txt/exe/<tool>/README.md`, lists its tables.

### Making your own program from a sample
<a href="#making-your-own-program-from-a-sample"></a>

A sample is an ordinary OpenACR target, so your program starts the way any
target does.  The [first OpenACR tutorial](/txt/tut/tut01.md) shows each step.

1. Create the target with `acr_ed -create -target:<name> -write`.
2. Link the libraries that the sample links.  `acr targdep:samp_agg.%` lists
   them.  Add a `dev.targdep` row for each with `acr -insert -write`.
3. Give your command line the options that the sample's has.  `acr
   field:command.samp_agg.%` lists them.
4. Copy the sample's state and the messages it formats: its `FDb` fields and
   its `pnew` rows.  `(acr field:samp_agg.FDb.%; acr pnew:samp_agg/%) | sed
   's/samp_agg/<name>/g' | acr -merge -write` copies them.
5. Copy the sample's source file into `cpp/<name>/` and rename its namespace.

A new target reads ssim tuples from the directory that its `-in` names.  A
reader that names its input stream with `-in`, as the samples do, drops that
load with `acr floadtuples:command.<name>.in -del -write`.  Then run `amc`,
and build the program with `abt -target:<name>`.

Each sample's walk-through ends with the changes that turn it into a program of your own.
