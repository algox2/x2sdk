## X2 Path Namespace
<a href="#x2-path-namespace"></a>

X2 organizes every named entity — streams, directories, links,
cuts, topics — into a single hierarchical namespace
rooted at `/`.  The `x2db.path` table holds it, and every change to
it is a record on `/sys/cmd`.

### Concepts
<a href="#concepts"></a>

- **Path** — an entry in `x2db.path`: its name, its type, its owner
  and a comment.  Every entry lives in a directory that exists.  Its
  types:
  - `dir` — container; may have children.  A directory's attributes,
    the sticky bit today, are its `x2db.pathdir` row, and a directory
    with no row has none of them.
  - `stream` — the name of a stream.  Its `x2db.pathstream` row binds
    it to the stream's id.
  - `link` — pointer to another path, or to a message.  Its
    `x2db.pathlink` row holds the link's `target`.  A cut is a link of
    the second kind: it points at the cut it stands on (*proposed*).
  - `cap` — a capability target; it has no attributes and no row of
    its own.
- **Stream** — a row of `x2db.stream`: its id and its flags.  A stream
  exists apart from any name, and a path names it from below.
- **Stream ID** — `x2.StreamId`, the cluster-wide handle.
  Stable for the lifetime of the underlying data; **independent
  of the name** in `x2db.path`.  See *stream-ID persistence*
  below.
- **cwd** — current working directory on a session.  Survives
  reconnects (it lives on the session, not the connection).  At login it
  is the user's home directory: `/home/<user>` for an ordinary user,
  `/public` for `anon`, and the namespace root for `root`.  A `cd` with
  no argument returns there.

### Path syntax
<a href="#path-syntax"></a>

- Absolute paths start with `/`.
- Relative paths resolve against `session.cwd`.
- `.` is the current directory and `..` the parent, as in a shell.
  The parent of `/a/b/c` is `/a/b`, and the parent of `/` is `/`, so
  `..` at the root stays there.  Paths are normalized at the boundary
  (cd, stream lookup, ACL evaluation), and a name that merely contains
  dots — `a.b`, `...` — is an ordinary name.
- Path components cannot contain `/`, `:`, `%`, `@`.  The last
  is position syntax — `stream@seq` names a message and
  `stream@key` a value — so a path carrying one could not be
  told from a position.
- A **trailing** `/` asks for what an entry holds rather than for
  the entry itself.  On a directory the two are the same thing,
  which is why `ls /sys` and `ls /sys/` agree; on a link they are
  not, and the slash is what follows it
  ([checkpoint.md](/txt/x2/checkpoint.md)).

### Pre-populated paths
<a href="#pre-populated-paths"></a>

Every cluster boots with the following baseline:

| Path       | Role   | Purpose |
| ---------- | ------ | ------- |
| `/`        | dir    | root |
| `/public`  | dir    | publicly writable streams (`+rwc` for `all`, sticky) |
| `/home`    | dir    | home directories, one per user (`-wc` for `all`, sticky) |
| `/sys`     | dir    | internal control streams (`+r` for `all`, `+rwc` for `root`) |
| `/sys/cmd` | stream | the cluster-wide command stream |
| `/sys/req` | stream | cluster-wide command request channel |
| `/sys/txn` | dir    | partition streams (`/sys/txn/part-<P>`) |
| `/cut`     | dir    | cuts: consumer positions and operator pins (`+rwc` for `all`, sticky) |
| `/topic`   | dir    | Kafka topic alias root (`+rwc` for `all`, sticky) |

Additional user-created paths populate organically under
`/public`, `/cut`, `/topic`, and any other directories the user
has create-permission on.

### Visibility rules
<a href="#visibility-rules"></a>

ACL evaluation is the tree walk described in [acl.md](acl.md):
starting at `/`, every ancestor of the target path contributes
to the running permission bitmask (`r`/`w`/`c`).  An explicit
deny anywhere in the chain stops the walk and the result is
"deny".  The leaf row is just the last ancestor — there is no
special "exact match" rule.

For the purposes of *visibility* (listing, `ls`, `stream`
listing, the `parent` column shown in stream output):

- A path is **visible** to a principal iff the principal has
  any effective permission (`r`, `w`, or `c`) on the path
  itself (i.e. the tree walk to that path produces a non-zero
  permission).
- A path is **listable as a child** iff the principal has `+r`
  on the parent directory.  Children with no effective
  permission at all are skipped from the listing — the listing
  shows only children the caller has some permission on.
- A path is **creatable** under a parent iff the principal has
  `+c` on the parent.  `+c` and `+w` are separate bits: a user
  can be allowed to publish into existing streams (`+w`)
  without being allowed to create new ones (`+c`).

### Kafka namespace
<a href="#kafka-namespace"></a>

`/topic` is the alias root that Kafka clients (and any consumer
that thinks in topic-names) see.  Topic names are not stored
in a separate registry — they're directory entries:

```bash
/topic/<name>
```

Each `/topic/<name>` is itself a `link`, not a directory —
every pre-populated `/topic/*` row is a `link`.  The link
resolves to a backing target path.  A target that is a stream
is a one-partition topic.  A target that is a directory is a
multi-partition topic whose partitions are its `part-<N>` child
streams.  For example:

```text
/topic/orders             ← link, target:/public/orders
/public/orders            ← dir
  /public/orders/part-0   ← stream
  /public/orders/part-1   ← stream
  /public/orders/part-2   ← stream
```

When a Kafka producer addresses `orders`, the Kafka adapter
resolves `/topic/orders` to its target and routes each
partition to the target's `part-<N>` child stream.  A Kafka
consumer subscribed to `orders` expands the target's partitions
into individual stream subscriptions the same way.

Decoupling the topic name from the underlying streams via
links means a topic can be **renamed, re-partitioned, or
re-pointed to different storage streams** without breaking
references — the Kafka-visible name is one indirection above
the data.

### Containers: by path and by embedding
<a href="#containers-by-path-and-by-embedding"></a>

Two kinds of path contain streams.  A **directory** contains
them by path: its children are the streams.  A **partition**
contains them by embedding: every message of every stream
embedded in it falls in its one order, and its embedded
children live wherever the namespace puts them.

A third container holds streams by reference: a **cut**
contains the streams it names
([below](#cuts)).

Opening any of the three for reading delivers its streams, and
each has its own expansion:

| Container | Opening it delivers |
| --------- | ------------------- |
| `dir`     | its child streams |
| `part`    | every stream embedded in it, in the partition's order |
| `cut`     | the streams it names, each from the position it gives that stream |

A matcher that must see one total order over many streams opens
the partition.  A reader that must see an arbitrary set of
streams opens the cut that names them.

### Cuts
<a href="#cuts"></a>

**Status: partly implemented.**  The registry that used to hold
consumer groups — its own tables, its own name syntax, its own
mutation verbs — is deleted, and so is the word: what a consumer
stands on is a cut, and this section describes the path form it
takes.  In the tree: the entry, recording its cut at `@eof`,
listing what it holds, and opening it to resume.  Design only:
`@beg`, the union of a repeated `-linkto:` and the subtraction
`-unlink:` performs, and the driver that assigns a cut's streams
across its members.  The cut itself is designed in
[checkpoint.md](/txt/x2/checkpoint.md).

A cut is a map from stream to position, carried as a single
message and named by that message's own address.  An entry under
`/cut` references one, and that entry is the whole of what a set
of cooperating readers shares — there is no second object beside
it recording who they are or what they read.

Its **members** are the readers that opened it, which is who
reads as against what is read.  Two readers naming the same cut
divide its streams between them: the cluster parcels the streams
across the live members, and reassigns them when a member joins or
dies.  Each member reads only what it holds.

```text
$ ls -l /cut
l  xyz  → /sys/cmd@57
```

What that entry has to express is which streams are consumed and
where the consumers stand on each, and a cut is exactly a map from
stream to position, so nothing is left over to store beside it.  Adding an input, dropping one, and committing
progress are then the same act — record a new cut, point the
entry at it — and the act is atomic because it is one link
update.  No member ever sees half an edit.

Listing the entry and listing what the entry holds are two
questions, and a trailing `/` asks the second one:

```text
$ ls -l /cut/xyz
l  xyz  → /sys/cmd@57

$ ls -l /cut/xyz/
/a/b/c@123      eof:229  lag:106  member:meng-0
/t/r@324        eof:324  lag:0    member:meng-0
/public/anon@0  eof:0    lag:0    member:
```

The columns are the cut's: where the cut stands, where the
stream now ends, and the distance between the two.  `member`
names the reader currently assigned that stream, and is empty
when none is connected — a liveness fact, where the positions
beside it are durable ones.

A member joins by opening the same thing:

```text
x2read /cut/xyz/
```

One open resolves one cut, so every stream a member reads comes
from a single recorded position.  That is the whole of joining:
no member carries a list, and there is nothing for two members to
disagree about.

Every edit states the cut the cut should have next.

```text
path /cut/xyz -create -linkto:/public/orders/%@eof   consume from now on
path /cut/xyz -create -linkto:/public/orders/%@beg   replay what survives
path /cut/xyz -linkto:/cut/xyz/ -linkto:/x/y@eof   one more input
path /cut/xyz -linkto:/cut/xyz/ -unlink:/x/y       one fewer
path /cut/xyz -linkto:/cut/xyz/@eof                drop the backlog
path /cut/abc -create -linkto:/cut/xyz/            a second cut, same point
path /cut/xyz -del                                   release everything
```

NOTE: The `@beg`, union and `-unlink:` lines are design only: the command refuses a
position other than `@eof`, and `path` has no `-unlink:` option.  A replay reads the stream from position 0
or from a range (`x2read '<stream>@<a>..<b>'`), and holds nothing while it reads.

`-linkto:` may be given more than once, and the sources union
with the later one winning where two name the same stream.  So
`/cut/xyz/` — the cut's own components — is the base an edit
builds on, and every line above is one repoint rather than a
read-modify-write.  `-unlink:` subtracts, after the union.

`@eof` and `@beg` are the two endpoints of a cut
([checkpoint.md](/txt/x2/checkpoint.md)).  `@eof` is the acked end,
so the cut skips no acked record.  `@beg`, design only, is the earliest
position the stream still holds, so the cut would replay the history
that is left.

Three consequences:

- **A cut's stream set is declared, never discovered.**  Every
  stream the cut will read, and the position each starts at,
  are in the cut before a member connects.  An operator can
  size a cluster for a cut that has not started yet, where a
  Kafka consumer group learns its partitions only as members
  join.  The price is
  that a cut does not grow by itself: a topic that gains a
  partition needs a cut edit.  That edit is one command, and it
  is in the log.
- **An entry becomes a cut by pointing at a cut record.**  No
  path type marks it and nothing declares it; `/cut` gives the
  entry its meaning, exactly as `/topic` does for a topic.
  Creating one checks `+c` on `/cut`, which `all` holds, so any
  user may make a cut.  Moving it checks `+w` on the entry, which
  is the right to advance the cut and the right to reconfigure
  it — and since `/cut` is sticky, removing one is restricted to
  whoever owns it, so an open create right does not become an
  open right to discard another user's history.
- **The cut's ACL governs the cut, not its streams.**  The
  streams keep their own, and an open refuses a component the
  caller may not read rather than skipping it, so joining a cut
  never grants access to a stream the caller could not already
  read.

A cut and a topic are therefore the same shape — a single entry
under a conventional parent, the parent supplying the meaning —
and they differ only in what the entry points at.  A topic points
at a path; a cut points at a message that lists positions.

A Kafka client declares no set: it sends a `group.id` and
subscribes to topics.  The front-end turns a subscribe naming a
stream the cut does not carry into a cut edit, at the
position `auto.offset.reset` asks for.  What Kafka keeps in a
coordinator's memory is therefore recorded here as an edit, which
is what leaves the set declared even for a client that never
declares it.

### Topics as directories
<a href="#topics-as-directories"></a>

A *topic* in X2 is a `link` under `/topic/` that resolves to a
backing target.  The only thing that makes something a "topic"
is that the convention places the link under `/topic/`.  When
the target is a directory, subscribing to the topic expands its
`part-<N>` child streams, because a directory open expands its
children whatever the directory holds.  A Kafka `group.id` is
the cut path the subscribe names.

Producers write to topics by writing to the backing stream the
topic resolves to.  Topic-aware producers (e.g. the Kafka
adapter) resolve `/topic/<name>` to its target and pick a
partition by the producer's normal rules (round-robin or hashed
key); the target's `part-<N>` child stream is where the write
lands.

### Creating an entry
<a href="#creating-an-entry"></a>

An entry is created by naming it and saying what kind of entry it is:

```bash
path /public/orders -create
path /public/lb     -create -npart:8 -parent:/sys/txn/part-%
path /topic/orders  -create -linkto:/public/lb
path /cut/xyz     -create -linkto:/public/lb/%@eof
```

The kind is a value rather than part of the verb, and the reason is that
the kinds are already a table.  `x2db.pathtype` has four rows — `dir`,
`stream`, `link`, `cap` — so a command per kind would be that table
written out as a switch, with the table sitting right beside it.  One
command over the table says the same thing once, and a fifth kind would
need no new command.

`-t` names the kind.  Left out, it is inferred from the rest of the
invocation: `-linkto` says what a link points at, so it means a link;
`-npart` fills a directory with partition streams, so it means a
directory; and what remains is a stream, which is the common case.  An
explicit `-t` that contradicts one of those options is refused rather
than resolved in the caller's favor, because a caller who wrote both
believes two things at once.

Every name resolves against the session cwd, and creating an entry needs
the create bit on the directory that will hold it.  `-p` creates the
missing directories above the entry, each one checked against its own
parent.  A name that is already there is left alone, so a create can be
repeated; a name that is refused fails the whole command, and the caller
reads that verdict from the command's status rather than from the
absence of an entry it never learns about.

The command answers once its records have been read back from
`/sys/cmd`, so a stream created by one command is open to the next one
the caller issues.  No client sees a stream's name without the stream.
The cluster refuses an entry whose directory is missing or is not a
directory, and an entry that changes its type other than by its removal
and a new create.

`path` has no listing form.  `ls` reads the namespace and `path` writes
it, which is the whole of the division between them; `stream` reports
what a stream *is* — its id, message count, size, members and settlement
— which is a different question from what the namespace holds.

### Removing an entry
<a href="#removing-an-entry"></a>

A cut is finished with.  It is one entry, and while that
entry references its cut the partitions the cut names retain everything
above it, past the configured budget, and a hold is never forfeited
under pressure ([checkpoint.md](/txt/x2/checkpoint.md)).  So the entry
has to be removable, or nothing in the namespace could ever be taken
back out.

Adding a name and taking one out are the same authority over a
directory: which names are in it.  That authority is the directory's
create bit, so `path -del` checks `+c` on the directory holding the entry —
the bit `path -create` already checks there.  It is not
the write bit on the entry: an ACL walk follows a link, so that bit
reports the *target's* permissions, and dropping a link to a stream
one may only read has to stay possible.

```bash
path /cut/xyz /topic/orders -del
```

Each operand is one entry.  A pattern is refused, though every other
path command accepts one, because a query that matches more than the
caller meant costs a re-run while a namespace edit that does cannot be
taken back.  One rejected operand fails the whole command and nothing
is removed, so a caller reading one status is never left to guess which
half of its request went through.

A directory whose create bit is granted broadly hands each holder the
power to remove what the others put there, which for `/public` is every
user.  Where that is not wanted the directory carries the **sticky
bit**, and then an entry is removed only by the principal who
administers it: the entry's owner, the directory's owner, or root
([acl.md](/txt/x2/acl.md#the-sticky-bit)).  `/public`, `/cut` and `/topic`
carry it.  Pointing an existing link at another stream answers to the same
rule, since it changes which stream a name stands for.

A link, a user's stream and a directory may be removed.  Removing a
stream's entry unlinks the stream: the name goes, and the stream keeps its
id and its records until retention takes them.  A directory is removed
once it is empty, and one command may empty it by naming its entries
beside it, which is how a topic goes
(*[Removing a stream or a directory](#removing-a-stream-or-a-directory)*).

Removal releases what the entry was holding.  A message link at a cut
is a hold on every partition carrying a stream the cut names; removing
the entry drops the cut, the holds go with it, and retention resumes
under those partitions at the budget alone.

### Broken links
<a href="#broken-links"></a>

A link is an entry that names another path, and nothing requires that
path to exist.  Removing `/public/orders` while `/topic/orders` still
points at it leaves the topic entry in place, naming something that is
not there: a **broken link**.

Removal could instead be refused while a link still points at the
entry, and that is the worse answer.  Creating a link needs create
permission on the link's own parent and nothing at all on the target,
so any user who may create a link anywhere could pin an entry they do
not own — and under strict visibility the entry's owner cannot see the
link doing the pinning, so the refusal could not even be explained
without disclosing it.  Unix breaks soft links for the same reason.
So does X2, and no index records who points where.

A broken link behaves as the absence it names:

- Opening it answers `Bad stream name`, exactly as a path that was
  never there does.  A link resolves by following its target, and a
  chain that ends nowhere resolves to nothing.
- `ls` reads its type character as `?` rather than `l`, colored red.
  The entry is there; what kind of thing it stands for is precisely
  what cannot be answered.  The target column still names what it
  points at, so the operator can see what went missing.
- A broken *message* link references no message, so it holds nothing
  and binds no retention.

Because a target may name nothing, `x2db.Pathlink.target` is deliberately
not a foreign key.  It could not be one in any case: a message link's
target carries a position and is not a path.

### Removing a stream or a directory
<a href="#removing-a-stream-or-a-directory"></a>

A topic is a directory of `part-<N>` streams, and a benchmark creates and
removes topics as it runs.  Removing one has to free the name, so the
same topic can be created again.

**A directory is removed only when it is empty.**  Taking out
`/public/box` whole would take out everything under it, and the sticky
rule that protects `/public/box/alice_kept` from a stranger is stated
about that entry's own removal.  So a directory goes once it holds
nothing, and the same command may empty it by naming its entries beside
it, each of which is then judged under its own rule:

```bash
path /topic/orders/part-0 /topic/orders/part-1 /topic/orders -del
```

The entries go first and the directory after.  A directory holding an entry the
command does not name refuses the whole command, and the refusal names that
entry when the caller may see it.  `-r` names every entry below each named
directory, each judged as if named, so `path /topic/orders -del -r` removes
the same three entries.  A refused entry below that the caller may not see
stays unnamed: the command refuses once, naming the directory it lies below.
STREAM.DELETE removes a JetStream stream's anchor this way.

**Removing a stream's entry unlinks the stream.**  This is what removing
an inode's last name does: the name is gone, and the stream keeps its id,
its records, its members and its index until retention takes the records
under the partition's budget
(*[Stream-ID persistence](#stream-id-persistence)*).  A cut naming the
stream keeps holding what it held.  The gateway drops every open on the
entry as it goes: a writer is told the stream was deleted (close reason
`deleted`); a reader is told nothing, and keeps its fetch, which is by
stream id.

The stream has to be one a user made.  A partition and a system
or device stream are the platform's own and are refused.  An entry whose
stream has not been created yet is refused too: the create in flight
would put the name back.

Creating the same name again makes a new stream with a new id.  A reader
that opens the name reads the new stream from its start.  The old stream
is reached by nothing but its id, and a stream id is never reused, so a
client that still holds the old id never reads the new stream.

Group teardown reaches exactly as far as the entry: the cut goes with it
and the holds go with the cut, while the streams the cut was reading, and
any stream a member wrote its state to, stay where they are.

### Stream-ID persistence
<a href="#stream-id-persistence"></a>

The `x2db.pathstream` table maps **names to stream_ids**, but the
stream_ids themselves are stable for the lifetime of the
underlying committed data.  This decoupling has a useful
consequence for the lifecycle of names:

- Renaming a path (delete `/old`, create `/new` linked to the
  same stream_id) doesn't move any committed data.
- Deleting a path detaches the name from the stream_id but
  doesn't delete the underlying data.  The stream's records
  stay, and the data is still readable by stream_id until
  retention drops it.
- Re-creating a path with the same name acquires a **new**
  stream_id by default.  Two streams that briefly shared a
  name are distinguishable by their stream_id, so consumers
  that recorded the stream_id at subscribe time keep reading
  the correct data even after a name re-bind.

Every change to a name is a record on `/sys/cmd`, in order.  A
reader of an old `/sys/cmd` can reconstruct the historical name
bindings, find the stream_ids active at any past time, and
read the committed messages for those stream_ids regardless of
whether the names still exist.

In other words: **names are mutable, stream_ids are not.**  A
name is a label that may move from one stream to another and
back; a stream_id is a permanent address that, once the
underlying data is written, can always be read.
