## Idempotency and exactly-once delivery
<a href="#idempotency-and-exactly-once-delivery"></a>
X2 gives a producer exactly-once publishing into a stream, and its
native producers get it without a request-id table, a dedup time window,
or a transaction protocol.  The mechanism is positional: every record has exactly one
place in its stream, the producer names that place, and every gate on
the path accepts each place once.  This chapter describes the scheme
end to end — the open, the publish gate, the recovery story, and the
confirmation — and then compares it with how Kafka, NATS JetStream,
Redis Streams, Pravega, and IBM MQ approach the same problem.

### The problem
<a href="#the-problem"></a>
A client publishes a message; the broker commits it; the ack is lost
on the wire or the client dies before reading it.  On reconnect the
client must choose: drop the write (lose data), retry (risk a
duplicate), or query the broker — but query *by* what?  A
per-connection request id vanished with the connection.

X2's answer is sequence-position dedup over an append stream.  A
producer opens its stream in `append` mode; the open response carries
the stream's committed `eof_seq`, which becomes the producer's next
sequence number.  Every record is numbered from that eof, so a record's
`(stream_id, seq)` is a permanent, reconstructible identity rather than a
per-connection handle.  A retry after a lost ack carries the same seq,
and the cluster recognizes it as already present.

### Append open
<a href="#append-open"></a>
`x2.UGOpenStreamMsg` carries a `mode` (`x2.Openmode`): `read` (the
default), `lane` (many writers, which the cluster merges), and
`append` (the producer owns sequencing).  An append open also carries a
`replica` tag (a single char, `A` by convention).  On an `append` open
the gateway makes the caller the stream's writer for that replica tag
and replies with the current `eof_seq`.  The producer seeds its publish
cursor from that eof and numbers its records `eof, eof+1, …`.

A `lane` open hands back a **write handle** instead of the stream id.  The
handle names the client's write channel, and its sequence numbers are
per-connection gap detection, not stream positions.  Read and append opens
return the real id.  [gw.md](/txt/x2/gw.md) describes the open modes and the
handle in gateway terms.

### Sequenced publish and the eof rule
<a href="#sequenced-publish-and-the-eof-rule"></a>
Once its open succeeds, the producer publishes records as bare
`x2.Seqmsg`s — no produce-request wrapper — each carrying the next
sequence number.  The gateway keeps a per-connection `next_seq` on the
write handle, seeded with the open eof, and compares each incoming seq
against it:

```text
seq <  next_seq  → already sent on this connection: ignore (no-op success)
seq == next_seq  → accept and forward; advance next_seq
seq >  next_seq  → reject: GUAckMsg reason Future_seqno
```

That is the whole gate.  A `GUAckMsg` is sent only to reject: an
accepted publish and an ignored duplicate are both silent, so the
steady-state publish path stays one-way.  A duplicate is treated as
success — the record is already at that position, so the retry is a
no-op.  `seq > next_seq` means the producer skipped a position (its
numbering has a gap) and is rejected.  A publish with no write open is
rejected with reason `Bad stream identifier`, and a write to a
non-writable stream with `Unsupported operation`; a reject never closes
the handle — it only tells the producer that one write was not taken.

Acceptance forwards the record into the cluster, which assigns the real
stream seq.  Confirmation is a read-back at an ack
level (see below), never a per-message ack.

### A stream on a specific partition
<a href="#a-stream-on-a-specific-partition"></a>
The partition that a stream is embedded in sequences the stream's writes.  For
the eof rule to dedup against one authoritative position, all of a stream's
writes must sequence through one partition.  A stream is created against a
chosen partition at creation time — `path <path> -create -parent:<partition>`,
which names the parent partition directly in the create message.  The stream
embeds into that partition, and every write, along with the single eof the
producer dedups against, sequences through it.

When the create names no partition, the cluster picks the least-loaded one.
Naming it explicitly is what lets a set of related streams share a single
partition on purpose.

### Isolating a partition for fan-in
<a href="#isolating-a-partition-for-fan-in"></a>
`isolpart` — a topology option, `-topo_opts:isolpart:<regex>` — marks
every bootstrap partition whose number matches the acr-style
regex as reserved (`2` for one, `2|4` for several).  Each is a full
partition kept out of automatic stream assignment, so nothing lands on it
except streams that name it explicitly.  Partition 0 carries
`/sys/cmd` and is never isolated, so automatic placement always has a
free partition to fall back on.

This is what makes a clean fan-in.  Many per-session writer streams,
each created against the reserved partition and each opened `append`,
sequence through that one partition in submission order.  A consumer
reading the partition sees one ordered log containing exactly those
writers' records and nothing else.  Each writer dedups independently
against its own stream's eof; the partition merges them in submission
order.  `samp_exch` is the worked reference: `/public/exch/in/u<k>`
session streams embed into a reserved partition behind
`/public/exch/order`, and the matchers read the fanned-in order log.

### Recovery and preemption
<a href="#recovery-and-preemption"></a>
Recovery is a reopen.  A producer that crashed reconnects, opens its
stream `append` again under the same replica tag, reads back the eof,
and resumes from there.  Records already committed sit below the eof and
are not rewritten, so there is no gap and no duplicate — the stream
itself is the producer's committed submission log; no external state is
needed.  `samp_cat` (native-api mode) and `x2write -mode:append` are the
worked examples: each streams input into a stream and survives restart
by resuming from the read-back eof.

A producer that never saw an ack re-presents the record under the same
`(stream, seq)` through any gateway, and the gates recognize what is already
present.  A record that never entered the cluster is covered the same way,
because the producer holds no ack for it.

A second `append` open *with the same replica* preempts the first — it
is the same logical producer reconnecting.  The gateway sends
`x2.GUCloseStreamMsg{reason:preempted}` to the prior holder over its
connection, evicts it, and installs the new writer; the evicted
writer's next publish is rejected.  This models a session reconnecting
on a new connection while the old one is still half-open.  If the prior
holder's session is already gone, there is nothing to evict and the new
open just succeeds.  Append opens carrying *distinct* replica tags are
not preempting copies of one producer — they coexist (see below).

### Hot-hot dedup: concurrent appenders on one stream
<a href="#hot-hot-dedup-concurrent-appenders-on-one-stream"></a>
A single producer opens `append` with one replica tag, so a reopen
preempts it.  Two producers that open the same stream `append` under
A single producer opens `append` with one replica tag, so a reopen
preempts it.  Two producers that open the same stream `append` under
*distinct* replica tags (`A` and `B`) preempt neither each other nor
themselves: they are redundant copies and run side by side.  Each is
gated independently at its own connection (its own `next_seq` line at
the gateway, seeded from the eof at its open), and the partition
dedups the two copies positionally against its append cursor:

```text
seq <  cursor  → a co-replica already landed this position: drop silently
seq == cursor  → accept and sequence
seq >  cursor  → cannot occur (the per-connection gate already rejected the skip)
```

The two gates do different jobs.  The per-connection gate (at the
gateway) catches one producer's own numbering errors and rejects a
future synchronously on its connection.  The positional dedup (at the
partition) is the only point that sees both copies merged, so it is where
a duplicate across copies is dropped.  A lone producer never reaches
the drop branch — there is only one copy — so the same code path serves
both cases.

The use case is a hot-hot redundant producer: two processes that consume
the same input and, being deterministic, emit the identical sequenced
output.  Both open one output stream `append` under `A` and `B`; the
partition keeps the first record at each seq and drops its twin, so the
consolidated stream holds each record exactly once however the two
interleave, and either producer alone keeps the stream complete across
the other's failure.  An exchange runs its matcher this way — two
matchers, one trade tape, no gap when one dies — pairing with the fan-in
above, which delivers both matchers the same ordered order log.
[samp_exch](/txt/exe/samp_exch/README.md#the-matchers) is the worked
reference: `meng_a` and `meng_b` read the reserved fan-in partition and
co-append `/public/exch/orderout`.

### The hot-hot producer contract
<a href="#the-hot-hot-producer-contract"></a>
The two copies never coordinate with each other, and they do not
synchronize on the output stream either.  There is no way to
synchronize on the output eof: it is an unstable point by definition —
while one copy is appending, the value the other reads at its open is
already stale, and it corresponds to no particular point in the
reader's input.  The contract that makes co-appending safe rests on
determinism alone:

1. **Both copies are deterministic transformers of one input stream.**
   For each message of the input stream, starting at position 0, each
   copy emits the same zero or more output records, with the same
   content and therefore the same output numbering.  The output
   position is a function of the input position, so two such
   transformers are valid co-appenders with nothing to exchange.  The
   platform does not check the determinism: if the two disagree on
   which record seq K is, the dedup silently corrupts the stream.  The
   event timestamp is part of the deterministic output — the winning
   copy's timestamp is the one that lands, so a copy that wants a
   deterministic tape supplies its own timestamp rather than leaning
   on the gateway's zero-fill.

   Nothing checks the agreement, and the output stream cannot: the
   partition keeps a copy by position, never by contents, so two copies
   that disagreed still leave a stream of the right length with one
   record per position.  What can show it is whatever each copy writes
   *alone* — for a checkpointing copy, its snapshot stream, which
   carries the state the output is computed from at read positions both
   copies share, so two copies that agree write identical snapshots
   ([samp_exch](/txt/exe/samp_exch/README.md#the-matchers) does this).
   Equal snapshots do not compare emitted records;
   comparing those takes copies that do *not* co-append, one output
   stream each, which is what step `userproc_app.outage/mengkill` does.

2. **The open eof is ignored.**  A copy opens the output stream and
   writes from whatever position its own computation calls for, paying
   no attention to the eof the open returned.  The positional gates
   are what make that safe: every record at a position the stream
   already holds is absorbed as a duplicate — the gateway ignores what
   is below its connection's line, and the partition's cursor drops the
   twin — and the first genuinely new record lands exactly at the
   cursor.  What the copy writes merges seamlessly with its previous
   output, as if the restart had never happened.  That is a property
   of any deterministic stream transform, not of any protocol.

3. **Restart is a replay, not a negotiation.**  A copy that supports
   checkpoints restarts from a checkpoint plus the input position the
   checkpoint was taken at; determinism regenerates the identical output
   from there.  A copy without a checkpoint replays its input from
   position 0.  Either way the regenerated prefix is dropped by the
   gates and the continuation lands.  The one discipline a checkpoint
   must keep is to never record output the cluster has not confirmed
   (the ack-level read-back below): a checkpoint ahead of the committed
   output would make the restarted copy skip positions, and its first
   publish would be rejected as a future.

A copy's death needs no coordination.  The survivor keeps
producing its own contiguous stream; its records below the partition's
cursor are dropped as duplicates until it reaches the cursor, then land
— no gap, nothing held.  A rejected future is therefore never a normal
recovery case but evidence of broken discipline — a checkpoint that ran
ahead of the committed output, or two copies that disagree on the
numbering — and the repair is to restart from an earlier checkpoint and
replay, not to adopt the eof.

This contract is also X2's end-to-end exactly-once story.  A
deterministic transformer that numbers its output from its input
position is exactly-once from input stream to output stream with no
transaction protocol: a crash and replay produce the same records at
the same positions, and the gates drop what already landed.

#### What is tested, and by which test
<a href="#what-is-tested-and-by-which-test"></a>
The contract has three parts that fail independently — the platform's
dedup, a producer's determinism, and a real pair's behavior when one
half dies — and three tests, none of which subsumes another.

| Test                                | The producers are                                                     | What it pins                                                                                                                                          | The failure it models |
| ----------------------------------- | --------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------- | --------------------- |
| step `part_appender.outage/hothot`  | two `x2write` processes fed byte-identical canned tapes               | the platform's positional dedup exactly: the tape holds each position once, and the duplicate count advances by the precise number of twin copies fed | a producer that stops producing and exits cleanly |
| step `userproc_app.outage/mengkill` | two matching engines over one order log, **one output stream each**   | that a real producer is deterministic across a resume: the two tapes are required equal byte for byte                                                 | repeated SIGKILL and supervisor restart |
| `samp_exch.Hothot` comptest         | two matching engines **co-appending one stream**, in a whole exchange | that a real pair converges on one stream without doubling it, and that the survivor carries it                                                        | `userproc -kill`, waited for on the fleet's notification channel |

`hothot` assumes determinism rather than demonstrating it — both
writers are handed the same bytes — and its stopped producer exits
zero, so a producer killed mid-publish is covered only by `mengkill`,
on producers that do not co-append.

### One rule at every point
<a href="#one-rule-at-every-point"></a>
Dedup runs at two points on a producer's publish path, and both are positional:
a record is compared against the next expected position in a sequence space,
never against a table of request ids.

1. **The gateway's per-connection gate.**  The gateway seeds a
   per-connection line from the stream eof at open, absorbs everything
   below the line as already present, and rejects a skip above it; a
   retry after a lost ack carries the same `(stream, seq)` and is
   ignored.  This gate catches one connection's own duplicates and
   numbering gaps.
2. **The partition's stream cursor.**  Hot-hot co-replicas of one
   producer merge at the partition, which keeps the first record
   at each stream position and drops the twin.  This gate is the only
   point that sees all copies of a stream's writes merged.

The two gates share one property worth stating: the dedup state is
the stream itself.  There is no side table with its own lifetime,
expiry, or recovery procedure — the positions being compared are the
positions the committed records occupy, so the dedup state is committed
exactly when the data is, and recovers with it.

### The key window: dedup for a client that names no position
<a href="#the-key-window-dedup-for-a-client-that-names-no-position"></a>

A JetStream client publishes with a `Nats-Msg-Id` and names no position.
Its gateway dies before the ack, and the client retries the same msgid
through another gateway.  Neither gateway saw both publishes, so neither
can tell the second is a retry, and neither gate applies,
since the publish carries no position.

Both publishes reach the same partition, which sequences them one after the
other.  So X2 keeps the key window there.
A directory declares a window with an `x2db.dedup` row and names its key
field with an `x2db.dedupfld` row.  A JetStream gateway writes both rows
for a stream with a `duplicate_window`, naming the msgid of
`x2.NatsRecord`.  The rows that declare an OTLP sink declare both rows for its
stream, naming the record's header block, `x2.HeadersMsg.hdr`, which a `:msgid`
pair makes one per message ([otlp.md](/txt/x2/otlp.md#delivery)).  The Kafka
broker writes both rows for each partition stream an idempotent producer
writes, naming the stored batch, `x2.KafkaBatchMsg.batch`, which holds the
producer id, epoch and base sequence; a batch stored record by record heads
each produce with such a batch of no records.  So a resend
through another gateway, or after a restart, is answered with the original's
offset.  A Kafka partition stream gets its own window, which takes precedence
over a parent directory's, because a shared window would mix the keys of
partitions, so the parent's window no longer covers that stream.  The partition
stores a 128-bit digest of the key of every record it sequences under the
directory, with the record's position, so each key costs the same whatever its
field.  A publish
flagged dedup whose key the window holds stores nothing, and its ack
names the first held record's stream and partition positions with the
reason `Duplicate`.  A key
leaves the window once its window has passed since its record was
sequenced.

The window's state is still the stream, so a retry after the partition's
sequencing moves to another node is still a duplicate.  The window is
time-boxed as nats-server's is: a retry after the window stores a second
record.

The window is also bounded in memory.  The cluster holds the keys of every
window within the topology's `dedupmb`, which defaults to an eighth of
`rxcachemb`.  A stream whose msgid rate times its window outgrows that
memory loses its oldest keys early, so its window covers a shorter span
than it declares, and a retry older than that span stores a second
record.  The `dedup_cut` alarm names the stream and how far its window
falls short.  `txn -dedup` lists each window with the span it covers now.
The other windows keep every key, since the cluster drops keys from the
window that holds the most.

Each principal that owns directories gets an equal share of `dedupmb`, and a
key past the budget leaves the most charged window of the most charged owner.
So the windows of one owner spend one share: a busy OTLP stream and a JetStream
stream under one owner evict each other's keys, and a NATS retry older than the
span its window still covers stores a second record.  An OTLP window therefore
spans five minutes, the OpenTelemetry Collector's default retry span, and no
more.  Give a busy OTLP stream an owner of its own to keep its keys off the
other windows.

### Crossing a failover or a partition move
<a href="#crossing-a-failover-or-a-partition-move"></a>
The producer contract holds across partition moves and node failures:
**every write is either rejected back to the producer by id or
committed.**  The producer-visible behavior is:

- **A graceful move** (`part -update -prefer`) is exact.  Nothing is lost or
  duplicated; producers observe at most a brief parking of in-flight
  publishes.
- **A deliberate close** (`part -update -target:close`) is producer-visible.  The gateway
  rejects the publishes it has not yet handed to the cluster — each by its
  id, with reason `Partition closed` — closes the write roles, and
  refuses new write opens until the partition is reopened.  Reads are
  untouched.
- **A node failure** is bounded.  Re-delivery is absorbed by position, so only
  messages that were in flight and never acknowledged can be lost, and the
  producer holds no ack for those — a reconnecting producer reads back the eof
  and finds exactly where the stream ends.
- **A partition in transition** — a failover, a move in progress — does not
  reject a publish: publishes park losslessly and release when the partition
  opens.

### Reading back at an ack level
<a href="#reading-back-at-an-ack-level"></a>
A native publish carries no positive ack, so a producer that wants
commit confirmation reads its own stream back at an ack level.  A
read with `acklevel:K` returns a `(stream, seq)` only once that seq is
held on at least K nodes, and `acklevel:1` or less degenerates to the
plain sequenced eof.  "I read my own record back at `acklevel:2`" means
it is committed on two nodes — the read-back confirmation that replaces
a loss-prone ack message.  Confirmation-by-read has a property an ack
channel lacks: it cannot disagree with the data, because it *is* the
data.

### How other systems do it
<a href="#how-other-systems-do-it"></a>
The same lost-ack problem is solved differently across the industry,
and the differences reduce to three questions: what identifies a retry
(a producer-supplied id looked up in a table, or a position in the
stream); how long the dedup state lives (a time window, a producer
session, or the life of the data); and what "exactly once" ends up
meaning at the system boundary.  The summaries below reflect each
system's documentation as of early 2026.

#### Kafka
<a href="#kafka"></a>

Kafka's idempotent producer (on by default since 3.0) is positional,
like X2's gates, but the position lives in a per-producer table with
its own lifetime.  Each producer session obtains a producer id (PID)
and an epoch; every batch carries a per-partition sequence number, and
the broker accepts a batch only when its sequence is exactly
last-persisted-plus-one for that PID and partition.  The broker retains
metadata for the last five batches per PID per partition — the origin
of the five-in-flight limit — so a retry inside that window is
recognized and re-acked with the original offset, while an older
duplicate gets an error the client treats as success without metadata.
The dedup state is session-scoped: a restarted producer gets a new PID
and the broker cannot connect it to the old one, and an idle PID's
state expires after `producer.id.expiration.ms` (a day by default).

Cross-restart guarantees come from transactions, a second mechanism
layered on top.  A `transactional.id` maps to a stable PID at a
transaction coordinator, which fences zombies by epoch and drives a
two-phase commit: data goes to the partitions, consumed offsets ride
the same transaction, and commit/abort markers (control records) make
the outcome visible to `read_committed` consumers.  The machinery has
needed repeated reinforcement — KIP-447 re-based fencing on consumer
group generations, and KIP-890 (Kafka 4.0) added server-side partition
verification and a per-transaction epoch bump specifically to eliminate
hanging transactions, which stall every `read_committed` consumer of
the partition at the last stable offset.  Exactly-once holds within a
Kafka-to-Kafka pipeline; side effects outside Kafka are at-least-once.

#### NATS JetStream
<a href="#nats-jetstream"></a>

JetStream dedups on a producer-supplied id, not a position.  A publish
may carry a `Nats-Msg-Id` header; the server remembers ids for the
stream's duplicate window (two minutes by default) and answers a
duplicate with the original sequence and a duplicate flag.  The
guarantee is therefore time-boxed: a retry that arrives after the
window — a producer that took three minutes to restart — is stored
again as a new message.  NATS's documented workaround for unbounded
dedup is structural: one subject per message with a one-message
per-subject cap, so the subject space becomes the dedup table.
Positional checks exist as compare-and-set headers
(`Nats-Expected-Last-Sequence`, `Nats-Expected-Last-Subject-Sequence`),
but they reject rather than absorb: a lost-ack retry fails the
comparison and the producer must read the stream to learn whether its
own write is the one that advanced it.  Consumption is at-least-once
with acks and redelivery; what NATS calls exactly-once is the
dedup window plus a double-acked consumer ack, and its own
documentation defers the rest to idempotent processing.

#### Redis Streams
<a href="#redis-streams"></a>

A stream entry's id must exceed the stream's current top id, so a
producer that derives explicit ids from its own counter gets a form of
positional dedup — but a duplicate is an error reply, not an idempotent
ack, so the producer must interpret the rejection as "already written".
Redis 8.6 added first-class producer dedup (`XADD … IDMP`): a
per-stream map of (producer id, idempotent id) that answers a duplicate
with the original entry's id.  Like the NATS window it is bounded — one
hundred seconds and one hundred ids per producer by default — so it
covers the lost-reply retry, not an arbitrary-delay reconnect.
Consumer groups are at-least-once: delivered-but-unacked entries sit in
the pending entries list, crashes are recovered by claiming another
consumer's pending entries, and a delivery counter supports poison
handling.  The documentation claims at-least-once or at-most-once, and
nothing stronger.

#### Pravega
<a href="#pravega"></a>

Pravega's design is the closest relative of X2's.  Every writer has an
id, and the segment store durably records, per segment, the last event
number each writer appended — as a segment attribute, updated
atomically with the append itself.  Every append is conditional on that
attribute: a reconnecting writer asks the server for its last recorded
event number, retransmits its in-flight events, and a retransmission of
an already-persisted event fails the condition and is treated as
success.  That is the same shape as X2's gates — the dedup
state commits in the same operation as the data, and recovery
is a read-back of a position rather than a negotiation.  On top of it
Pravega layers transactions for multi-segment atomicity: events write
into shadow transaction segments, and a controller-driven two-phase
commit merges them into the parent segments with idempotent retries.

The differences from X2 are of accounting.  Pravega keys dedup state by
writer id, one attribute per writer per segment, so the state is a
per-writer table stored beside the data; X2 keys it by the stream
position itself, so there is no per-producer state at all — two
producers (hot-hot replicas) can even share one position space and
dedup against each other, which the per-writer scheme cannot express.
Pravega confirms by ack over the writer's connection; X2 confirms by
reading the stream back at an ack level.

#### IBM MQ
<a href="#ibm-mq"></a>

MQ predates the id-table designs and answers with transactions all the
way down.  A persistent message put or got under syncpoint is a
resource in a unit of work; the queue manager is an XA resource manager
(and can be the transaction manager), so the consuming get and the
downstream update commit or roll back together — "once and once only"
delivery.  The network hop between queue managers is itself
transactional: message channel agents move messages in batches, each
batch identified by a logical unit of work id plus per-message sequence
numbers, and at most one batch can be in doubt on a channel.  On
reconnect the two ends compare records — if the receiver committed the
batch, the sender discards it; if not, the sender resends — so neither
loss nor duplication survives a channel failure.  The application still
owns request-reply correlation (MsgId/CorrelId) and poison-message
policy (backout counts), and a manual in-doubt override exists that can
force loss or duplication, which the documentation marks as the
dangerous last resort it is.

#### Where X2 sits
<a href="#where-x2-sits"></a>

X2 and Pravega form one family: dedup by a committed position, checked
where the data commits.  Kafka is positional but session-scoped, and reaches for a
transaction protocol to cross restarts; NATS and Redis dedup by
producer-supplied ids in bounded windows, which covers the common retry
and not the long outage; MQ makes every hop a transaction and pays for
it in protocol weight.  Within the family, X2's distinguishing choices
are that the position is the stream's own numbering (no per-producer
state, which is what lets hot-hot replicas dedup against each other),
that one positional rule serves every dedup point on the publish path, and
that confirmation is a read
of the stream at an ack level rather than an ack channel that can
disagree with it.  The corresponding obligation falls on the producer:
it must number deterministically from a committed anchor — a raw producer
resumes from the read-back eof, and a stream transformer derives its
output numbering from its input position — because the platform dedups
positions, and a producer that cannot reproduce its numbering after a
crash gets the at-least-once behavior it built.
