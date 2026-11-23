## Cut and checkpoint: what retention may not free
<a href="#cut-and-checkpoint-what-retention-may-not-free"></a>
**Status: partly implemented.**  The cut, the message link that references
one, and the retention rule they bind are in the tree.  Recording a cut creates
the entry that references it.  A link target that carries a position references
an existing cut.  Each component is a hold on the partition it names, and the
cluster frees no message at or above a hold.  A checkpoint request names the
entry to move: the gateway authorizes it, and the cluster records the cut and
points the entry at it.  The reference open resolves a cut into its positions,
answers each component with where it may start, and refuses the whole open when
one of them sits below the history that the stream still holds.
`x2.SnapBegMsg` and `x2.SnapEndMsg` bracket a snapshot.  The opening message
carries the writer's first output position, and one `x2.SnapOutMsg` after it
carries each further output's.  One `x2.SnapInMsg` per input names where the
input had been read to.  `lib_x2cli` runs the whole client-side sequence —
resume, snapshot, append opens, checkpoint, cut — so a reading program supplies
only its own read.  A cut of several members is assembled from the maps its
members write, each a KV entry on the member's own state stream.  The cluster
refuses any move of a reference below where it stands.

A matcher opens an order stream at its beginning, reads every message
into its own state — positions, user capital — and keeps that state in
memory.  It runs for a month.  The stream's oldest messages pass the
partition's configured retention budget and are freed.  The matcher
restarts, opens the stream at the beginning again, and receives as its
first message one that is no longer the first message ever written.  It
reads what survives into a state that is missing a month of history,
reports no error, and serves wrong numbers from then on.

The insight: the platform freed the last copy of history a consumer's
correctness depended on, and nothing in the cluster recorded that
dependency.  Retention decides from a byte budget, which a reader's state never
enters.  Making the trimmed prefix *detectable* converts the silent
corruption into a refusal to start, which is a strict improvement but still
an outage.  Making the prefix *redundant* removes the failure: if the reader's
state is itself recorded in the cluster, and the cluster knows which prefix
that state replaces, then freeing the prefix loses nothing.

Recording the dependency and recording what replaces the prefix turn out
to be one mechanism, and it is small.

That mechanism needs two words, and they are worth separating before the
rest of the chapter uses them.  A **snapshot** is a point-in-time copy of
state.  The topology snapshot is one, an EBS snapshot is one, an `@..eof`
read is one, and so is the run of records the matcher above would write its
state as.  What every snapshot has in common is the thing it cannot
tell you: which input it accounts for.  The matcher's state is a snapshot,
and a snapshot alone would not have saved it, because nothing in it says
where in the order stream the reader had reached.

A **checkpoint** is a cut pointing at a snapshot, and the cut is exactly
that missing fact — the position on each input stream that the snapshot
accounts for.  With both, freeing the prefix below the cut loses nothing,
because the snapshot stands in for it.  Taking a checkpoint is the verb; the
snapshot is what gets written while it is taken.

### The cut
<a href="#the-cut"></a>
A **cut** is a message address, or the address of a message that
contains a list of message addresses.

A **checkpoint** is a cut pointing at a snapshot.  What makes a cut a
checkpoint is that a reader's state sits at one of its addresses, accounting
for the history below the others.

The rule that gives a cut its force is one sentence:

> No message at or above any element of the closure of `X` may be freed,
> for any cut `X` referenced by an entry in the filesystem.

The closure of X is X together with every address reachable from it.  A
cut naming an ordinary message is the leaf case, where the closure is
just `{X}`; a cut whose message is a list expands to that list, and to
the lists those name in turn.  The rule therefore needs no recursion
qualifier, no separate mention of X itself, and no case analysis over
the two shapes a cut can take.

Only a cut record is expanded: a record that the cluster wrote on `/sys/cmd`
when it recorded a cut.  An address anywhere else is a leaf whatever is stored
at it, so a tenant that writes a list-shaped payload lengthens no one's
closure.

The closure is a property of an address, not a notation an operator
types.  What an operator types is a trailing `/`, and it takes one step:
the address an entry references.  The closure is what repeating that
step reaches, which is why the rule can quantify over it without the
notation having to mean it.

The closure terminates.  A cut names only acked positions, and an acked
position precedes in the commit order the cut that names it.  The reference
graph is therefore acyclic.

### A cut is named by its own address
<a href="#a-cut-is-named-by-its-own-address"></a>
A cut over several streams is a list of `x2.Cutcomp` components, one per
stream, sorted by stream id.

A stream appears at most once, so a cut over streams is a map from
stream to position and a reader never has to deduplicate one.

A component states two positions of one record: its position on the stream,
which is where a consumer resumes, and its position on the stream's partition,
which is where retention acts.  A consumer naming its own cut has seen that
record, so it states both from what it read.  A cut taken at `@eof` names a
position that the client has not read, so the cluster states both.  Either way
a cut may name only acked positions.

The record carries no name of its own, because a message already has
one: its address.  A checkpoint is therefore called `/sys/cmd@57`.
Addresses are ordered, so "the cut's latest checkpoint" is a maximum
over addresses, with no separate sequence number or timestamp to keep
consistent with it.

The record does not say whose cut it is either.  What depends on a cut is
whatever names it durably, which is also what makes the retention rule
bind — an unnamed cut record is an ordinary message, and retention may
free it like any other.  A filesystem entry is the reference this chapter
mostly discusses; a live KV value is the other one, and *A live map is a
hold* is where it earns the same standing.

The record says nothing about state.  A cut's state stream is an
address in the list like the rest: retention may not free a checkpoint's
state, and the consumer resumes reading that state at that address,
which is what an address in a cut already means.  Where a snapshot
*ends* is recorded in the run, by an `x2.SnapEndMsg` closing it, so the
extent is self-describing and a run whose terminator is missing is
visibly incomplete rather than silently short.  The platform does not
parse a reader's state, and the end of a snapshot is a fact about that
state.

The platform is therefore never told which address is the state, because
it never needs to know.  A consumer distinguishes its own state from its
inputs — it is the one that wrote the state — and nothing else has to
tell them apart.

### A message link is the reference
<a href="#a-message-link-is-the-reference"></a>
A link's target names another path.  A link whose target carries a
position — `target:/sys/cmd@57` — names a message instead, and that is a
**message link**.  No new path role is needed: `@` cannot appear in a
path name, so a target containing one is unambiguous.

The message link is how a cut acquires its force, and it makes three
operations disappear into ones that already exist.  Placing a reference
is creating a link.  Moving it is updating a link, an ACL'd mutation like every
other namespace edit.  The cluster refuses a move whose stream positions are not
all at or above the old target's.  A client that sealed hears the outcome on its
own request: an end when the entry moved, `Reason:Checkpoint_refused` with the
cluster's wording when it did not, so a reader whose checkpoints have stopped
landing sees it in its own log and counter.  Releasing it is deleting a link —
which is why nothing needs a release verb, and deleting a path already keeps its
data alive under its stream id.

Recording a cut is the same operation once more.  One verb creates an
entry, and a few independent modifiers on the target say what the entry
points at.  `%` makes the target plural; `@` turns a path into a position,
or into a key on that path's stream; a trailing `/` takes one step from
whatever precedes it.  None of the three may appear in a path name, so
the combinations are told apart by inspection:

```bash
path in -create     -linkto:/public/orders    a path      alias it
path -create        -linkto:/public/%         paths       one link each, here
path pin -create    -linkto:/sys/cmd@57       a position  reference that message
path cut -create    -linkto:/public/%@eof     positions   a cut over them
path cut2 -create   -linkto:/cut/abc/         positions   a cut over what it holds
```

The last two lines are what record a cut, and they fall out of the others
rather than being cases of their own: a cut *is* a set of message
addresses, which is exactly what a plural target with positions
denotes.  Stating `@eof` also states the position the cut is taken at,
where a bare pattern would have to default to one silently.  That position
is each partition's acked end, and a cut that no node answers for is refused
(*The two ends a cut is taken at*).

The two plural forms differ in what they leave behind, and the model
forces the difference.  A set of addresses has an object that holds it
— the cut — so the entry points at that one object.  A set of paths has
no such object, so it can only be one link per path, which is why the
plural path form takes no name and lands them in the current directory
under their own.

Two things are refused rather than guessed at.  A plural path target
with a name given would put many streams behind one entry, and a cut is
taken at a stream's ends and nowhere else — a restriction of the command
rather than of the model, and the subject of the next section.

Every reference lives in one directory, `/cut`, which every filesystem
has ([path.md](/txt/x2/path.md)).  An entry at `/cut/<name>` references a
cut, and since the cut is what a consumer stands on, that entry *is* the
consumer's position — there is no second object beside it.  The same
directory holds the pins that exist for no other reason than to pin: an
operator holding a stream while investigating, and the cluster's own
bookkeeping.

One directory for both looks like it should fail on permissions, and it
is worth saying why it does not.  Moving a reference releases the history
below it, so the right to move one is the right to discard data.  That
right must belong to whoever owns the particular cut, never to everyone
who may create a cut — otherwise one tenant's commit could release
another tenant's unread messages.

The sticky bit is what separates the two rights.  `/cut` is sticky, so
creating an entry there is open to anyone the directory grants `create`,
while removing or replacing one is restricted to the principal who
administers it — the entry's owner, the directory's owner, or root
([acl.md](/txt/x2/acl.md)).  Ownership is stamped at creation, so the
tenant that created a cut is the tenant that may move it, and no grant on
the directory widens that.  The alternative — a directory per owner —
would encode the same fact in the path instead of in the entry, and then
seeing every reference at once would stop being a listing.

### The two ends a cut is taken at
<a href="#the-two-ends-a-cut-is-taken-at"></a>
A component states two positions, so whoever writes one has to know both.  A
cut is taken at one of a stream's two ends.

`@eof` is the acked end.  Each partition is taken at the position where a
publish on it is acked, and each stream at the position that falls there.  A cut
taken at `@eof` consumes what is written from that point on.  Records above the
acked end stay above the cut, because a failover could still cancel them.  A
component is a position and not a message: it holds everything written at or
above itself, and a consumer resuming there starts with the next record.  The
floor pin is the same component over partitions rather than streams (*The floor
pin*).

`@beg` is the other end: the earliest position that the stream still holds.  A
cut taken there replays the history that is left.  The command takes `@eof`
only, and it refuses an operator that names any other position.  A reading
consumer needs no other, because it has seen the records it names and states
both positions from what it read.  That is why the checkpoint is a message from
the consumer (*Taking a checkpoint*).

Below the acked end every record is held on a second node, so a cut and the
acked records below it are lost only together, by a second failure.  A cut that
no node answers for in time is refused.  A cut over a partition whose nodes
have not reported yet waits for them.

A cut taken at `@eof` stops where acked publishes stop.  That happens when every
live copy of the partition sits on one node, and a strict acklevel-2 publish ack
and reader stop there too.  The cut then names the position where
they stopped.  The cluster keeps the history above it for as long as the cut
holds it, and the `ret_hold` alarm reports that.  A cut also stops while every
live holder of the partition stalls, even if another node keeps acking
publishes.  It stays there until a holder moves.

### Pinning a cut a consumer is standing on
<a href="#pinning-a-cut-a-consumer-is-standing-on"></a>
An operator wants to keep the checkpoint a cut is resuming from today,
so it stays readable after the cut has moved on — a dated pin, say
`/cut/abc_20260601`.  The obvious spelling is a link to the cut,
and it is wrong: links are soft, so an entry naming `/cut/abc` would
resolve through it and follow the cut forward at its next commit.  A
pin must hold still, which is the one thing that spelling cannot do.

What is wanted is not the cut but what the cut holds, which is what
the trailing slash says:

```bash
path /cut/abc_20260601 -create -linkto:/cut/abc/
```

The pin is a cut over the same components, recorded as its own message
and referenced by its own entry, and nothing thereafter connects the two
entries.  Two records over the same addresses are interchangeable, so
copying the content rather than sharing the record costs nothing and
buys the property the pin is for: the cut advancing deletes the cut
*it* referenced, and the pin's own record and holds are untouched.
Doing it in one command is what makes the pin exact — reading the target
and writing it back as two steps can pin a different cut than the one
the operator read.

The slash is not cut-specific.  It resolves whatever an entry holds,
following a chain of path links to the message link that ends one, and
an entry that holds no message has nothing to resolve, which the command
says rather than guesses at.  Applied to a message address instead of to
an entry it takes the same single step, to the addresses that message
lists.  Both readings are one step of the closure, and which applies is
decided by what precedes the slash: an entry holds one address, a
message holds the addresses in it.

Nothing parses a name under `/cut`; the date in `abc_20260601` is
for the operator.

### A cut with no state
<a href="#a-cut-with-no-state"></a>
Consider a cut of three readers over a directory of order streams.
Each member is assigned some of the streams and commits how far it has
consumed.  Nothing is computed from the messages, so the cut is just the assembled set of its members' consume
watermarks.

The temptation is to treat those positions as bookkeeping — progress the
platform notes but need not respect, which is what a log-retention
broker does when it drops a lagging cut's unread messages at the
budget.  That is the wrong reading here, and the difference from the
checkpoint case is worth stating exactly.  A checkpoint's cut protects
history that has a *replacement*: the reader's state stands in for the
prefix, so releasing the prefix costs nothing.  A cut protects
history that has *no replacement*: the messages above the cut have never
been processed by anyone, and releasing them means the cut will never
see them.  Dropping them automatically is precisely the failure the platform
rules out: data loss is an operator decision or provably safe.

So the rule does not care whether a cut carries state, and it does not
depend on anyone being connected.  A cut whose members have all exited
still holds its streams, because the reference is a filesystem entry and
not a liveness fact.

A member publishes a cut naming only the streams it was assigned, and
the cut is the assembly of those claims, one per stream from the
member holding it (*Several members of one cut*).  This is safe
here for the reason the checkpoint's cut must be
atomic and this one need not be: members hold disjoint streams and
nothing correlates their positions, so there is no cross-stream
consistency to preserve.  The one-member case is a checkpoint: that
member holds every stream and publishes all its addresses at once,
together with the state that matches them.

The converse is worth stating, because it removes a mechanism instead of
adding one.  Such a cut computes nothing from its messages, but its
positions are the one thing it must write down in order to resume, so it
is the reader whose state is nothing but those positions.  A cut is already
a map from stream to position, so that state needs no representation of
its own: what a member writes down is a cut.  Consumer offsets are
therefore not a second subsystem to design — they are the state of a
cut in the sense this chapter has already defined, and the sections
below treat them as that.

### Several members of one cut
<a href="#several-members-of-one-cut"></a>
A cut with several members stays one object.  `/cut/abc` is one address an
operator can pin, one open that a resuming member resolves, and one record whose
components are the whole cut's holds, while the members write their maps without
coordinating.  A map names exactly the streams its writer holds when it is
written, so a member that loses a stream drops that component at its next write.

How many members a cut runs is a separate question from which member reads what.
Each member is a userproc with a definition of its own, started and stopped one
at a time ([userproc.md](/txt/x2/userproc.md)).  A cut with one member is the
simplest case, and the rest of this chapter shows it.

A templated userproc is the case of several members that the tree runs today.
`userproc meng -create -cut:/cut/exch` makes one child per stream of the cut and
assigns each stream to its child's state stream, once, at the create
([userproc.md](/txt/x2/userproc.md#running-one-child-per-stream-of-a-cut)).  The
assignment never moves, because each child's snapshot holds the state of its own
stream alone, and a stream handed to another member would resume there with none
of it.  The cut carries each child's snapshot beside its input, so a child
resumes from the one cut and finds both.

### A member's state stream
<a href="#a-member-s-state-stream"></a>
A cut is one entry and holds nothing else, so a member that
reads a stream into state writes that state to a stream of its own:

```bash
stream /userproc/meng-0/state -create -parent:/sys/txn/part-1
```

Where that stream lives is the member's affair and not the cut's.  The
cut names it by stream id like every other component, nothing resolves
its name, and a member writes only its own — so nothing about writing
state is coordinated between members.  For a userproc the natural home
is the directory the operator created for that instance, which
[userproc.md](/txt/x2/userproc.md) settles.

Twins, two copies of one reader, share one state stream as they share their
output, and the cluster keeps one copy of each position.  That works only if
the twins write the same bytes at the same positions, so every record on the
state stream follows from the input.  A snapshot is taken only at an input
position.  The write cursor starts from the snapshot the resume restored, two
past its terminator so the map behind it is skipped, or at 0 on a cold start.
The map follows its snapshot at once.  A twin that joins late, or a reader
replaying what its predecessor wrote, writes the same records again, and the
cluster drops the copies.  The reader's inputs ride one partition, because
records of two partitions arrive in an order nothing records, and a reader
whose inputs span partitions is refused.  A take from anywhere but the input
hook ends the reader (`ckpt_take_outside_input`), since a timer fires at an
input position nothing records.

The cluster keeps the first copy of a position and compares no bytes, so a
snapshot written at positions another writer filled vanishes in silence.  Say
a reader's cut entry is reset while its state stream is kept, and the reader
starts again with another `-ckpt_every`.  Its cut then names its predecessor's
snapshot beside its own input positions.  The `x2.SnapInMsg` rows let a
restore tell: a reader that seals its own cut refuses a snapshot whose inputs
stood elsewhere than the cut says (`ckpt_snap_foreign`), and the remedy is to
reset the state stream with the cut entry.

Twins whose snapshots differ in bytes cannot share a stream, so each holds one
of its own (`state_held`, as `lib_rocksdb` sets it).  So does a reader whose
state depends on more than its input, as samp_vod's ingest does when it reads
a playlist poll.  A held stream has one writer, whose cursor starts at the
stream's end.  The cut names the stream
of the twin that sealed it last, so a twin resuming from it restores from the
other twin's state stream and goes on writing its own.  A reader whose cut
names a snapshot it cannot place, neither its own state stream nor one other,
refuses to resume.

Two further properties follow from the arrangement rather than from
anything written for it.  Compaction is not a policy anybody has to run,
because a member's positions are a KV entry and a KV stream keeps one record
per key — which is the subject of *Taking one on a timer*.  And the partition
each state stream is embedded in is an argument to the command that
creates it, so a chatty cut is kept off `part-0` without a mechanism for
doing so.

A cut may name only positions at or below the acked end, because a failover can
cancel a record above it.  A checkpoint naming state that a rollback removes is
worse than no checkpoint.

Two partitions share no commit order, so the sender of a cut orders the cut
behind its snapshot itself.  The client library therefore holds every cut until
the snapshot it names is acked.  It watches its own state stream at the
cluster's promised acklevel, and each report says how far the stream is acked.
A held cut goes out on the first report that covers its snapshot's terminator,
or at once when the last report already covers it, as it does for a reader that
writes again what the stream holds.  A member of a cut of several sends no cut:
its map goes out right behind its snapshot, and the cluster takes a map only
once its snapshot is acked.  This is the same gate that a reader at the promise
reads through, so a cut never names a snapshot that a reader at the promise
could not yet read.  The library holds the cut the same way whichever partition
carries the state stream.

`path -create` without `-parent` spreads streams across the partitions, and
keeps them off `part-0` whenever another partition exists.  `part-0` carries
`/sys/cmd`, so `-parent` refuses it to every principal except root while
another partition exists.  An
isolated partition takes a stream only from a login that holds c on the
partition's path.

### How often a cut has to move
<a href="#how-often-a-cut-has-to-move"></a>
A cut of readers commits its progress a hundred times a second, which
is an ordinary rate for a consumer that wants little redelivery after a
crash.  Taking at that rate would put a hundred cut records a second on
`/sys/cmd`, the one stream every process in the cluster applies, and that
stream's budget does not survive a handful of such cuts.  Kafka meets
the same arithmetic and answers it by partitioning `__consumer_offsets`.

Two different facts have been conflated, and only one of them is
frequent.  A checkpoint advances a *floor*: it states what retention may now
free, and a floor below the position a consumer has actually reached
retains more history than necessary, which is safe.  A resume *position*
is the other fact, and it wants to be current, because the distance
between it and the consumer's real progress is the redelivery a crash
costs.  Kafka carries both on one record because an offset commit is the
only durable statement of progress a broker has.  Here the floor is a
filesystem reference and the position is a record on the cut's own
stream, so the two are free to move at rates that differ by orders of
magnitude.

A member therefore writes its map as often as it likes to its own state
stream, where the cost falls on that stream's partition and nowhere else,
and the checkpoint restates the newest map on `/sys/cmd` as often as disk
pressure demands.  Neither rate has to be guessed: the checkpoint is driven by
the reference holding more than its budget, which is the request the next
section describes, and a timer covers a cut under no pressure at all.
What each rate buys is worth stating plainly, because a cut is choosing
between two costs and nothing else changes with either.  Writing the map
more often shortens replay after a crash.  Taking more often frees disk
sooner.

The two things a member writes are written differently, because they are
different kinds of fact.  A reader's state is history, so it is a run of
records appended to the member's state stream.  A member's **map** — the
cut over the boundary that state was read up to — is one value whose newest
version is the only one that means anything, so it is a KV entry on that
same stream, replaced in place.  What the distinction buys is the subject
of *Taking one on a timer*.

The checkpoint restates the map rather than pointing at it.  The components
have to appear on `/sys/cmd` for the retention rule to bind, and one record per
checkpoint keeps the checkpoint the rare act.

Writing the map down also decides who may checkpoint.  A consumer holding its
position only in memory is the only party that can state it, so it has to
be alive at the moment of the checkpoint and it has to implement the checkpoint
itself.  A consumer that has written that position to a stream has made it
a fact anything with the ACL can read, so a timer — the platform's, an
operator's, a cron job's — checkpoints without knowing what the consumer
computes, and checkpoints while the consumer is down.  That agrees with what a
reference already is: an entry in the filesystem, and not a statement
about anyone being connected.

### Taking a checkpoint
<a href="#taking-a-checkpoint"></a>
A checkpoint is taken at an input position: on the consumer's own
schedule, which counts input positions, or on request.  The request is a
record of the consumer's input, an `x2.SnapReqMsg`, and an operator writes
one into the input to checkpoint on demand.  Every copy of the reader meets
the request at one position, and so does a replay after a restart, so each
of them takes the same checkpoint at the same place.  No signal takes a
checkpoint, because the moment a signal arrives is recorded nowhere, and a
twin or a replay would take its snapshot at another input.  The request
stays advisory -- the platform never waits on an answer, for the reason
below.

What a member executes:

1. Take its current read positions as the boundary.
2. Write the state read up to that boundary to its own state stream as a
   run: an `x2.SnapBegMsg` opens it, the member's own state records
   follow as one message or several, and an `x2.SnapEndMsg` closes it.
   The brackets are what let a reader tell a complete run from a torn one,
   by the terminator rather than by guessing at a length.  The opening
   records carry the one fact the member's own state cannot: the position
   each of this member's outputs stood at when the run began, which is what
   a resume restores its write cursors from.  The `x2.SnapBegMsg` carries
   the first output's, and an `x2.SnapOutMsg` after it carries each further
   output's under its stream id.  An `x2.SnapInMsg` per input names the
   position the input had been read to.
3. Set its map — the `x2.Cutcomp` list over that boundary — as the KV entry
   `offset` on the same stream, right behind the run: one component per
   input stream at the position consumption resumes, and, when there is a
   reader's state, one for the state stream at the first record of the run
   just written.

The map is what makes a boundary legible to someone other than the member
that read up to it.  It names both halves of what a resume needs — where
each input continues, and where the state accounting for the history below
it begins — and a member whose state is nothing but its positions writes
the map alone, with no run to precede it.

Steps 1 through 3 are every member's, and the checkpoint is one act for the
cut: point `/cut/abc` at the assembly of the newest map from each
member's state stream.  A member cannot perform that act for itself in a
cut of several, since pointing the entry at its own map alone would drop
the other members' components; in a cut of one the two collapse, and the
member checkpoints directly.

The checkpoint is one message, `x2.UGCutMsg`, carrying the entry and the
components.  It goes to the gateway, because a consumer is a client, and a
client's authority is a fact its connection holds.  The gateway checks the
principal against the entry: the write verb to move a reference that exists, the
create bit on the directory to place one that does not.

The cluster then records the cut and points the entry at the record's address,
which is the checkpoint's name.  Two requests over the same addresses are
interchangeable, because either record is an equally good name for that
content.  Because the request names the entry, recording a cut and referencing
it are one operation, so a cut that no entry references is an ordinary message
that retention may free.

The cluster records the cut before it moves the entry.  An interrupted
checkpoint is therefore safe: a lost move leaves the reference where it was,
holding more history than needed and never less.

The platform requires only that the state written match the cut
published.  Whether the consumer pauses to achieve that, or copies its
state at the boundary and keeps consuming, is its own affair.

The consumer announces; the platform never depends on asking.  A platform
that had to poll consumers for their positions would have to decide what
to do about one that does not answer, and every answer to that question
is either a stall or a guess.  Pressure on a reference is reported the
other way, as an escalating alarm against the operator's budget, which
leaves data loss an operator decision.

### Taking one on a timer
<a href="#taking-one-on-a-timer"></a>
Because each member's boundary is written down, the checkpoint needs nobody's
cooperation at the moment it happens.  An hourly checkpoint reads the newest map
of each member, assembles the components, and issues the same
`x2.UGCutMsg` a lone member would have issued.  A cut under no disk
pressure wants nothing more than that, and a cut under pressure gets the
same act sooner, asked for by the budget alarm (`ret_hold`).

The party running the timer is a client like any other.  Its authority is
its connection's principal checked against the entry, so an operator's
cron job and the platform's own timer take the same path, and there is no
privileged second way to move a reference.

A dead member is not a special case.  Its newest map is stale, so the
assembly names its inputs where it left them and those streams stay held,
which is the outcome wanted — the messages it never read have no
replacement.  A member with no map yet contributes nothing, and its inputs
are then unnamed, which is the same condition as a cut with no
checkpoint: what a cut does not name starts at its beginning.

The whole checkpoint is then one command, because a map is addressed by key:

```bash
path /cut/abc -linkto:/userproc/meng-%/state@offset/
```

The pattern names the members' state streams, `@offset` names the map on
each, and the trailing `/` takes the step from a map to the addresses it
lists.  The result is a plural target of positions, which is the form
that records a cut — the same fourth line of the table in *A message link
is the reference*, with the plurality arriving from the maps' contents
instead of from a pattern over streams.

Addressing the map by *key* rather than by position is what makes the
command possible, and the reason is worth stating because it decided the
shape of the map.  A key names a value's current record by definition, so
there is nothing to look up and nothing to keep current; the alternative,
a position on the state stream, has to be found by scanning back for the
newest map and is different for every member, so no pattern could carry
it.  `@eof` is the closest a pattern gets and it is wrong twice over: a
stream's end is the position *after* the newest map rather than the map
itself, so nothing is there to step from, and the record a resume has to
read is precisely the one such a cut would leave retention free to drop.
`@eof` remains right over an input stream, where the position wanted
really is the end — that is the floor pin — and wrong over a state stream,
because a checkpoint states where a consumer got to.

A KV entry stays readable for as long as it is current, however old the record
that established it.  A map addressed by key therefore outlives the retention of
its record, and the cut assembled from it needs a component for the state stream
only when there is a run of state to keep.

Three characters may not appear in a key, and two of them already could
not appear in a path name: `@`, which separates the stream from what
follows it, and `/`, which is the step taken after.  The third is a
restriction the key form introduces — a key may not read as a position, so
it may not be all digits and may not be one of the symbolic positions such
as `eof`.  Both forms stay available on one stream, since a run of state is
addressed by position while the map that names it is addressed by key.

What the KV form gives up is a history of maps.  Only the newest value
under a key is kept, so a consumer wanting to checkpoint a generation behind
what it has written — the case *Previous checkpoints* describes — keeps a
key per generation rather than relying on old records surviving in a
stream.

### A live map is a hold
<a href="#a-live-map-is-a-hold"></a>
A KV value that names addresses whose data was freed is readable and false.  So
a **live** map — the record that a key currently points at, as against a
**dead** one it has superseded — binds retention the way a referenced cut does.
The checkpoint carries that force: it restates the maps of a cut's members as the
cut that the entry references, which is the command above.

A map that no checkpoint has restated yet needs no hold of its own.  A member
writes its map behind the cut that its entry already references: every position
it names is at or above that cut, and the cut holds everything at or above
itself.  The history a fresh map depends on is therefore held already.  A late
checkpoint costs retained history and no more.

Placing a hold consumes disk that a budget was supposed to govern, so the
right to do it needs an account, and the account is one the namespace
already keeps.  `/cut` is writable by root alone, so a cut exists
because an operator created it, and handing a consumer a cut under it is
the agreement that the consumer may hold history back.  Nothing further is
checked at the KV write, and no rule reads the type of a value: what gives
a map force is being restated by a checkpoint, and only a cut's map is.  A
tenant writing an `x2.Cutcomp` list into a KV entry on a stream of its own
therefore holds nothing, which is the same statement the chapter already
makes about a cut record nobody references.

The agreement has a remedy on the operator's side, and the remedy is
deleting the cut.  The entry goes, the cut goes with the entry, and the
holds go with the cut, so a cut that has fallen too far behind is
disowned by one command and the disk comes back.

What that command does not do is stop the consumer, and the separation is
deliberate.  Releasing disk and stopping a computation are two decisions,
and an operator arriving with one of them in mind is surprised by the
other.  So each is its own act on its own object: the cut is deleted
here, and the process that was reading it is stopped where processes are
stopped.  A member left running against a deleted cut has no cut to
resume from and holds nothing, which is the harmless half of the pair
rather than a state to guard against.

The data the cut was reading survives either way.  A component names a
stream by id, and deleting the entry that referenced it takes no name off
any stream.

### What the path tree shows
<a href="#what-the-path-tree-shows"></a>
A cut is one entry, and what a link shows is its target, so nothing is
fetched to print it:

```bash
$ ls /cut
abc  → /sys/cmd@57
```

Every reference in the cluster is a filesystem entry, so listing the
pins is listing a directory:

```text
$ ls /cut
genesis  → /sys/cmd@0
floor    → /sys/cmd@912
```

Listing an entry shows the entry; what the entry *holds* is the other
question, and the trailing slash is what asks it:

```bash
$ ls -l /cut/abc/
/a/b/c@123                  eof:229  lag:106  member:meng-0
/t/r@324                    eof:324  lag:0    member:meng-0
/public/anon@0              eof:0    lag:0    member:
/userproc/meng-0/state@123  eof:126  lag:3    member:
```

Keeping the two questions apart is what lets one rule serve a cut and a
pin alike: a pin under `/cut` has no members and no inputs, and its
listing is this listing with the same columns.

`eof` is where the stream now ends, and `lag` is the number of messages
between the position shown and that end — so `lag` is the history the
reference is holding.  A hold row reads the same way wherever it is
printed, which is why `part -hold` carries the pair too.

The position shown is the taken one and deliberately not the reader's
live cursor.  A cursor runs ahead of the last checkpoint, and everything
in that lead is progress a crash takes back, so a listing that showed it
would overstate what the cut has consumed by exactly the amount a
restart is about to re-read.  The cut is what a resuming member actually
starts from, which makes it the honest answer to "how far has this cut
got".

`member` names the reader currently assigned that stream.  It is the
glossary's word, neutral between a userproc and an external process
arriving through a gateway — a distinction the column must not prejudge —
and it is empty when none is connected: a liveness fact, where the
positions beside it are durable ones.  The column belongs to the cut's
component and not to the stream, which is what keeps a second cut over
the same streams from being a question about display at all.  A stream's
own listing shows no member column, because a stream does not know which
cuts read it.

A member that is a userproc shows the name that the operator chose for it.
Any other member shows the ext-proc-id that keys its member row.  The listing
reads only the opens that came through the cut, and opening `/cut/abc/` is such
an open, the only one that a reading member makes.

The slash means one thing everywhere a path is accepted: what the entry
holds, following a chain of path links to the message link that ends one.
That is the step the pin takes (`-linkto:/cut/abc/`) and the step a read
takes — `read /cut/abc/` resolves the cut and reads every stream it
names, because reading a cut means reading what it names.

Naming the entry *without* the slash is the other reading, and it is not
the same question.  The entry holds one address, and an address with no
`..` after it is a single message wherever the range grammar accepts one,
so `read /cut/abc` delivers the cut record itself — the entry is a
bookmark, and reading a bookmark reads what it bookmarks.  That is the
useful reading for an entry pointing into a data stream (`path audit
-create -linkto:/public/orders@1000`), and for a cut it is how the
record is examined rather than acted on.
A bookmark holds no history, so pinning a position means recording a cut over
it.  A window starting at a bookmarked position is asked for by naming the
stream and the position, since the range belongs to a stream name and the entry
names a message.

The closure — everything reachable by repeating that step — is what the
retention rule quantifies over.  It is a property of an address rather
than a syntax: an operator writes one slash to take one step, and the
rule speaks of where repeating it leads.

### Retention and references
<a href="#retention-and-references"></a>
A referenced cut is one more term in the rule that decides what retention may
free, and two properties set it apart from the other terms.

A reference does not depend on a process.  A cut's whole purpose is to be there
when its consumer comes back, so it is attached to a path, and a process that
stops heartbeating does not release it.

A reference gives way to no budget.  Releasing a referenced cut's history would
drop the last copy of what something depends on, whether that is the prefix a
checkpoint replaced or the messages a consumer has not read yet.  So the data
stays, the `ret_hold` alarm is raised on the partition, and the operator
decides: raise the budget, move the link, delete it, or delete the cut it
belongs to, which is the coarse remedy *A live map is a hold* describes.

A component of a referenced cut is a **hold** on the partition that carries the
stream it names: the cluster frees no message at or above it.  A hold is placed
when a cut acquires a reference and removed when it loses one.  Replacing a
reference deletes the cut it pointed at, and the holds go with the cut, so the
release of history is one deletion.

A client that names a cut states both positions of every component from what it
read.  The one stream it never reads is its own snapshot, and for that stream
the client keeps an eof watch: each report carries the hosting partition's eof,
a position at or below where the next snapshot lands.  The snapshot's component
then holds its partition at a position that rises with every checkpoint instead
of at the beginning.

A hold below what its partition still retains holds nothing.  Retention
cannot keep a message that is already gone, so a partition whose binding
hold names a freed position evicts to its budget as if nothing held it,
and the entry that was meant to be protecting history is inert.  What a
reference does is stop the freeing that has not happened yet, which is
also all it can do.  Whether the history a cut names is still there is a
separate question, and it is asked of the process that is about to read
that history into its state rather than of the entry.

Two commands report holds.  A partition's row names the position it is
held at and one cut doing the holding, which is the operator's answer to
why a store is over budget; `part -hold` lists every hold on it, since a
partition held far behind is usually held by one cut among several and
the operator needs to see which before moving or dropping a reference.

### The floor pin
<a href="#the-floor-pin"></a>
A cluster is configured with a retention budget, and an operator is about
to bring up a consumer that will read a stream from its beginning.  The
consumer has read nothing yet, so it has no cut to reference, and its
first cut cannot exist until it has consumed something.  Until then the
prefix it is going to need is protected by nothing at all, and a
publisher running ahead of it can push the oldest messages past the
budget while the consumer is still starting.

The reference does not have to belong to the consumer.  A reference is a
filesystem entry, and the retention rule asks nothing about who placed it
or why — a pin under `/cut` binds retention exactly as a cut's own
cut does.  Retention also acts on the partition rather than on the
stream, so a cut naming the partition streams themselves holds every
stream those partitions carry, including the streams that do not exist
yet:

```bash
stream /cut/floor -create -linkto:/sys/txn/part-%@eof
```

The end is the position to name, and naming it is what makes the pin
useful.  The pin takes the acked end, so every record above it was
written after the pin or could still be canceled by one failure.  A
later cut at `@eof` sits at or above the pin.  Such a cut is valid by
construction: the check a consumer makes at start cannot fail for history
written after the pin.
Naming zero instead would additionally protect the history already
written, and it is only sound while that history is still there — a pin
at a freed position holds nothing, silently, which is the one failure a
bootstrap idiom must not have.  On a cluster that has published nothing
the two positions are the same command.

The pin is released like any other reference.  Pointing the entry at the
current end again deletes the cut it held and takes the holds with it, so
retention resumes below the new position; removing the entry releases it
altogether, and retention then acts on the budget alone.

What the pin costs is disk.  While it is in place the partitions retain
everything above it, so the store grows past its configured budget and
the growth is bounded by the volume rather than by the budget — a hold is
never forfeited under pressure, which is the whole point of it and also
the hazard of leaving one behind.

### What a reading program writes
<a href="#what-a-reading-program-writes"></a>
Read back through what a reading program has to do, and none of it turns out
to depend on what the program computes from what it reads.

Resuming is the same three steps every time: open what the cut's entry
holds, read the snapshot in before any input record, and take append opens
for the streams this incarnation will write.  Taking a checkpoint is the same
two steps every time: write the snapshot between an opening and a closing
record, then name that boundary in a cut.  And a restart always numbers the
output from the count of what was read rather than from the output stream's
eof.

A matcher and a router differ in none of that.  So none of it is the
program's to write: `lib_x2cli` owns the whole sequence, and a reading
program declares its streams and supplies three answers.

- **Restore one state record.**  A record of the run arrives; the program
  reads its own value back out of it.
- **Read one input record.**  A record arrives; the program updates its
  value and emits whatever output that record calls for.
- **Publish the state a checkpoint asks for.**  A checkpoint is under way; the program
  writes its value as one record or several.  A large value, such as a RocksDB
  store, goes out over several passes about 10 ms apart, and the program reads
  input between them.  The cut stays the one taken when the checkpoint began.

What the program never does is decide where its output records land.  The
position comes from the count of what it has emitted, which the library
keeps because the library is what publishes them, and it travels across a
restart in the snapshot: the first output's in the `x2.SnapBegMsg` that opens
it, and each further output's in an `x2.SnapOutMsg` under its stream id.  This is the one number in the
whole sequence that a program cannot get wrong by hand, because the eof is
the obvious wrong answer and it is only wrong after a restart: the eof is
higher than the count of records read whenever the previous incarnation wrote past
its last checkpoint, so a cursor seeded from it places the record accounting for
input 102 at the position holding the record for input 120.  Nothing
diagnoses that.  The overlap the correct cursor produces is harmless by
comparison — the connection's gate ignores a publish below the eof it was
seeded with, so records the predecessor already committed are dropped and
the run continues where history actually ends.

`samp_ckpt` is the worked example, and its whole source is the three
answers above plus its hash.

A program may keep its keyed state in a local RocksDB instead of memory, by
linking `lib_rocksdb`.  The library then gives the first and the last answer
itself, and `samp_state` is the worked example
([rocksdb-state.md](/txt/x2/rocksdb-state.md)).

### Which processes can be checkpointed
<a href="#which-processes-can-be-checkpointed"></a>
An operator has three programs to run as userprocs and wants each to
survive a restart.  The first is a `grep` filtering one stream into
another.  The second is a matcher reading one order stream into a book.
The third is a router merging several feeds into one.  Two of the three
can be checkpointed and one cannot, and the one that cannot is the one
holding no state at all — which is the opposite of what the amount of
state would predict.

What a restart needs is not the process's state.  It is the
*correspondence* between where the process stood on its input and where it
stood on its output, because that pair is what says which of its output
records already exist and which are still owed.  A checkpoint records
exactly that pair: the cut names the input positions, and the snapshot
accounts for them.  A process that cannot state the pair has nothing to
record, whether it holds a megabyte of state or none.

The `grep` cannot state it.  It is a program the platform did not write,
so nothing can ask it where it stands; having fed it input, the platform
never learns what its output is.  The one moment the pair becomes known is
the end: close the input, drain what comes out, and input-eof corresponds
to output-eof.  So a generic filter is restartable only from a run that
completed, and a run cut short leaves a correspondence nobody can
reconstruct.  Note what this is *not* about — it is not the statelessness
and not the single input.  It is that the process is opaque.

The other two are **native**: they link `lib_x2cli`, so the platform can
ask.  A checkpoint request reaches such a program as an `x2.SnapReqMsg` in
its input, it answers by writing a snapshot at that position, and the cut
recorded beside that run is the correspondence made durable.  Its own command line names the cut it
resumes from, since only a program that reads into state knows that it does.  This
is the case `samp_ckpt` demonstrates, and the case a matcher is.

The router is native too, and it checkpoints by the same mechanism, but it
differs in one respect that matters elsewhere: it is not deterministic.
Its inputs arrive in an order nothing determines, so two copies fed the
same feeds do not produce the same output.  The checkpoint argument is
untouched by that — a cut names a position per input, and the state
accounts for whatever was read from each, however the arrivals
interleaved.

Determinism decides a different question, which is whether a second copy
can run beside the first.  A deterministic process may publish its output
`append`, because a twin computing the same records at the same positions
is absorbed by the stream's positional dedup — that is the hot-hot
producer contract in [idempotency.md](idempotency.md).  A
non-deterministic one may not: its twin's record at a given position is a
different record, and the dedup would keep whichever landed first and
silently corrupt the stream.  So checkpointing and output dedup are
separate properties, and the router has the first without the second.

One shape recovers determinism for a multi-input process.  When every
output record is a function of one input record alone, and each input's
outputs stand in their own correspondence, the process is N independent
transforms sharing one address space rather than one transform of a merged
stream — N `grep`s in a single native program.  The interleaving then
cannot reach any output record's content or the position it belongs at, so
such a process is deterministic in the sense the dedup requires.  What
makes a merge non-deterministic is a computation that spans its inputs, not
the fact of having several.

### Resuming a userproc from a checkpoint
<a href="#resuming-a-userproc-from-a-checkpoint"></a>
A reading child is given its **cut's entry**, and never the address of the
cut that entry currently holds:

```bash
userproc matcher -t:native-api -create -cmd:'samp_ckpt -cut:/cut/abc …'
```

The cut is the operator's to state, on the child's own command line,
because it is the child's own affair: only the program that reads into state knows
that it does, which of the cut's streams is its state, and what to do
with the value it reads back.  The platform carries the definition and
starts the process; what the process makes of the streams it opens is not
something the platform interprets.

What matters is which of the two the child is given, and the difference is
one step of indirection rather than a difference in kind.  The cut *is* the
cut — its components are the streams consumed and the position standing
on each — but the entry and the cut are not one object.  `/cut/abc` is a
name that stays put; the cut it references is one immutable record, and
every checkpoint records a new one and repoints the entry at it.

So a cut handed over at fork time is one instant's positions, frozen at the
moment somebody typed the command, and a child that respawned an hour later
would resume from an hour-old boundary and replay everything since.  The
entry is a name in the filesystem, and what it currently references is a
question the child can ask whenever it needs the answer.

The child then opens what the cut holds, and that one open is the
resume:

```bash
open /cut/abc/
```

Three properties of a reference open are the whole mechanism.

**It resolves once.**  The slash takes one step — the address the entry
holds — and the open expands that single cut into its components, so
every stream the child resumes comes from one checkpoint.  Resolving the
*entry* once per stream instead would let two opens straddle two cuts: a
link may move between them, and the child would assemble a boundary no
consumer ever taken.  The open is serialized against every link move, so it
sees the entry either before a move or after it.

**It says where each stream starts.**  One response per component,
naming the stream and the position the cut named for it — the field an
ordinary open leaves at zero, since an ordinary open starts at the
beginning.  Opening and fetching are separate steps in this protocol, so
the child holds every position before it asks for a single message.

**It leaves the order of the fetches to the child.**  The snapshot must
be read before the first input message is applied, and only the child
knows which component is its state, having written it.  So the child
fetches the snapshot first, reads it to its `x2.SnapEndMsg`, and only then fetches
each input from the position the same cut named.  The platform is never
told which address is the state, and an open that delivered everything
at once would have had to be.

A member that is coming back opens its own map instead, and that is the
frequency split rather than a second mechanism.  The cut is a
floor which may be an hour old; the member's map is where it actually got
to:

```bash
open /userproc/meng-0/state@offset/
```

Resolving a map is atomic for the same reason resolving a reference is —
it is one record listing every position at once — and a map is at or above
the cut for the streams it names, because the cut was restated
from the map.  So the two openings differ in how current they are and in
nothing else, and the refusals below apply to both.  The cut is
what an operator pins, what a member joining for the first time starts
from, and what holds the history in the meantime; a returning member's own
map is what makes its replay short.

The cut says where to resume; the child's own configuration says what to
read.  A child therefore opens by name whatever the cut did not name,
which is one rule covering two cases: a cut with no checkpoint yet,
where nothing is named and every input starts at its beginning, and an
input added since the last checkpoint, which starts at its beginning
while the older inputs resume where they were.

Nobody supplies a cut on a restart, and nothing has to be stored to make
that so.  The cut is a name in the filesystem and the reference under
it is current by construction, so a respawn resolves whatever the cut
had taken by then, and a reconnect resolves it again.  What the
incarnation resumed from is auditable because the child logs the cut its
open resolved to — its own statement, rather than its launcher's guess at
fork time.

Several processes can resume from the same checkpoint at the same time.
Reading a checkpoint takes nothing from it: the record is immutable, the
snapshot is immutable, and the reference that keeps both readable
belongs to the cut, not to the reader.  So a shadow instance beside the
live one ([Shadowing a reader](#shadowing-a-reader)), an A/B pair of two builds
fed identical state, and a rebuilt
replica after a node loss are all the same operation with the same
argument.

A reference open refuses to resume from history that is gone.  Every component
must be at or above the earliest position that the stream still holds.  A
component below that means the history between the checkpoint and the surviving
messages is gone, so the open fails and the process does not read a partial
prefix into its state.  The refusal covers the whole cut, and the gateway makes
it, so no reading program carries the check.  An unauthorized component fails
the open too, where a pattern open skips one, since a partial resume is worse
than a refusal.

A refusal says which of two things happened, because the reader acts on the
difference.  An entry holding no address is `Reason:No_checkpoint`: nothing has
been written down yet, so the reader starts empty at the beginning of every
input.  A reference naming a cut the log no longer carries is
`Reason:History_gone`, and it stops the reader.  A reader that took the second
for the first would replay its whole input over state it had already built, and
would say nothing while it did.

The check and the reference are two views of one position.  The reference says
where a stream may still be freed from, and the check asks whether it was freed
above the checkpoint.  In steady state the reference makes the check pass.  The
check earns its place for the cases a reference could not cover: a checkpoint
older than the reference, and a cut whose reference was never established.

### Shadowing a reader
<a href="#shadowing-a-reader"></a>

A team has a new build of a matcher and wants to know whether it matches last
Tuesday's orders into the same trades the running build did.  Replaying the
orders is the easy half.  The hard half is starting the new build where the old
one stood, with the same book, and then lining the two outputs up when one of
them has a record the other lacks.

A checkpointed reader already solves the start.  Its cut names every input
position and a snapshot of its state, and the snapshot says how far its output
had got.  So a second copy started from the same cut reads the same input in the
same order, restores the same state, and writes what the first one wrote unless
its behavior changed.  A diff of what it writes against what is stored then
lines the two outputs up.

That diff is built into every checkpointed reader.  Run the reader's own command
line with `shadow:Y` in its `-proc`, and it resumes from the cut, replays the
input, and writes nothing.  It puts the stored output and its own output in two
files, one record per line, and when it has replayed the input to where it ended
it diffs them and prints both paths.  It takes no checkpoint and needs read
grants only, so it can run from a laptop over TCP:

```bash
path /cut/agg_tue -create -linkto:/cut/agg/     # pin Tuesday's checkpoint
samp_agg -in:/public/clicks -out:/public/clickcount -cut:/cut/agg_tue \
  -snap:/public/agg_state -proc:gw:gw1:9000,shadow:Y
```

The diff is `git diff --no-index --word-diff`, so a record the new run no
longer writes is marked `[-...-]`, one it adds is marked `{+...+}`, and a record
it changes shows the changed words.  Run a candidate build's binary with the
same arguments to compare it with production.

A shadow's diff is only as good as the reader's determinism.  A reader that
stamps its output from the wall clock differs at its first stamp, which is itself
worth knowing, and a candidate whose snapshot format changed cannot restore the
old state and has to shadow from an empty cut.  Output production had not yet
written when the shadow started shows as insertions at the end.  A shadow replays
once: if its connection drops it diffs what it has, says the replay was cut
short, and exits nonzero.

### Previous checkpoints
<a href="#previous-checkpoints"></a>
Previous checkpoints are not registered anywhere.  Each one's name is its
own address on `/sys/cmd`, so the history of a cut's checkpoints is
`/sys/cmd` history, available to audit for as long as that stream retains
it.  Only the cut a link currently points at has any effect.

A consumer that wants a fallback — because the newest state might
be the one that is wrong — does not keep a list of checkpoints.  Nothing
obliges it to checkpoint the newest snapshot it has written: the checkpoint is its
statement of what it is prepared to resume from, and it may lag what it
has written by a generation or more.  A consumer that has written state
runs up to generation `N` and taken generation `N-1` holds its inputs
from `N-1`'s cut, and holds its state stream from where `N-1`'s run
begins, which keeps `N` as well because `N` lies above it on the same
stream.  How many generations a cut keeps is expressed as how far
behind its writing the checkpoint sits, and needs no policy of its own.

### The size of a cut
<a href="#the-size-of-a-cut"></a>
One cut record holds as many components as the deployment's payload
allowance admits: twenty-four bytes each — a stream, its position, and the
same position on the partition axis — against that allowance less the cut's
own envelope, so about 150 at the 4096-byte allowance and forty thousand at a
megabyte.  The bound is the allowance and not a datagram size.

What the command refuses is a selection too wide for one record.
