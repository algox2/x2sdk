## X2 Gateway: stream open and publish
<a href="#x2-gateway-stream-open-and-publish"></a>

`x2gw` is the client edge of the cluster.  A client connects over one of the
gateway protocols (x2-native, Kafka, MQTT, NATS, RESP, HTTP/REST), opens
streams by path, and then reads or writes them.  This document describes the
**open modes** and the **publish contract** for the x2-native path — in
particular the ephemeral write handle and the sequenced-publish seqno check,
which are easy to misread.

Each client connection gets one **session**, with an id
`<gw-proc>@<counter>` that is unique per connection.  Opening a stream
registers the session's role on the stream, and the `x2db.openstream` table
lists who has each stream open and in what role.

### Open modes
<a href="#open-modes"></a>

`UGOpenStreamMsg` carries a path and an `x2.Openmode`.  The cluster answers an
open after every stream create and ACL change that preceded it, so an open
issued after a `path -create` response succeeds through *any* gateway.  The open
resolves the path and registers a role on each matched stream:

| Mode      | Role registered   | Handle returned                                        | Concurrency |
| --------- | ----------------- | ------------------------------------------------------ | ----------- |
| `read`    | `read`            | real stream id                                         | shared |
| `lane`    | `read` + `lane`   | **ephemeral** id (lane axis set to the gateway's node) | shared — many writers, the cluster merges their records |
| `append`  | `read` + `append` | real stream id                                         | producer-sequenced — a same-replica reopen preempts; distinct replicas coexist |
| `held`    | `read` + `append` | real stream id                                         | as `append`, but a same-replica open by another session is refused while the hold stands |
| `standby` | `read` + `append` | real stream id                                         | as `held`, but a later open waits for the hold to end instead of being refused |

`UGOpenStreamMsg` also carries a `replica` tag (a single char, `A` by
convention) that distinguishes redundant append copies.  The open response
(`GUOpenStreamResponseMsg`) returns the handle id and the stream's current
`eof_seq`.  For a writer that `eof_seq` is the first seqno it must publish
(see below).  The response also names the stream's native gateway and the one
the gateway judges best for this client, which a writer may reconnect to before
it publishes, or open the stream on while keeping its own connection
([x2 protocol](/txt/protocol/x2/README.md#open-a-stream)).

`append`, `held` and `standby` take a name that selects exactly one stream on
the answering gateway, and a name that selects several is refused.  Preempting
through a pattern would silently preempt every matching stream, and a pattern
that matches one stream selects just that one.

### Lane mode: the ephemeral handle
<a href="#lane-mode-the-ephemeral-handle"></a>

A `lane` open hands back an **ephemeral** stream id: the real id with the
lane axis set to the gateway's node.  It exists only for that session's write
handle and never names a real stream.  Many sessions can hold a `lane` handle
on the same stream at once; each handle is independent because it belongs to
its connection's session.

The gateway keeps a per-connection `next_seq` on the write handle, seeded with
the stream eof at open.  The client publishes a bare `Seqmsg` per message,
carrying the handle id and a seqno that **starts at that eof and increments by
exactly one**.  The gateway validates each publish against the handle's
`next_seq`:

```bash
handle = the session's write handle on the stream (append role, else lane)
  no handle              -> reject Bad_stream_identifier
  stream not writable    -> reject Unsupported_operation
  msg.seq <  next_seq    -> ignore (already sent on this connection): no-op success
  msg.seq >  next_seq    -> reject Future_seqno
  payload above allowance-> reject Message_too_large, next_seq unchanged
  keyed payload wraps two-> reject Bad_message_shape, next_seq unchanged
  msg.seq == next_seq    -> accept: forward payload, next_seq++
```

The two payload tests come last, after the two seqno tests, so a publish the
connection has already made is still the no-op it was: a duplicate is judged on
its seqno and never on its payload.  They are also the rejects that leave
`next_seq` alone, because a position is consumed by a record and never by an
attempt — the producer may re-send that same seqno with a payload the cluster
carries, and it is in sequence.

On accept the cluster assigns the message its position in the stream.  A
payload above the deployment's payload allowance is refused at intake.  An
oversize record from another protocol is refused with that protocol's own error,
and the publishes behind it proceed.  A lane handle's seqno is only a
per-connection gap/duplicate detector — it is *not* the message's position in
the stream.  Because each session's handle has its own `next_seq` line,
concurrent lane writers do not contend: N writers on one stream each publish a
private 0,1,2,… line, and the cluster interleaves their payloads onto the real
stream.

A reject does **not** close the handle; it only tells the producer the write
was not taken.  The producer can re-send from `next_seq`.

### Append: producer-sequenced, deduped
<a href="#append-producer-sequenced-deduped"></a>

An `append` open returns the **real** stream id and registers the session as
an appender under its `replica` tag.  The same per-connection gate applies
(ignore a seq below `next_seq`, reject one above), and the cluster keeps one
record per position and drops a co-replica's copy.  An open that finds any
*other* session holding the `append` role on the stream **with the same replica
tag** — the same logical producer reconnecting — preempts it.  The gateway sends
the old session `GUCloseStreamMsg{reason:preempted}`, and a later publish from
the evicted session is rejected with `Bad_stream_identifier`.  Append opens
carrying *distinct* replica tags are redundant copies and coexist; the cluster
collapses their identical output to one record per seq.  A single appender (one
replica) behaves as an exclusive idempotent writer: a retry after a disconnect
does not double-write.  See [idempotency.md](idempotency.md) for the hot-hot
producer contract.

### Held append: a single writer that keeps the stream
<a href="#held-append-a-single-writer-that-keeps-the-stream"></a>

Picture a log with one writer at a time, where writers take turns.  A writer
stalls, its lease on the log runs out, and a second writer opens the stream.
With `append`, the second open preempts the first, which is right when the two
are the same producer reconnecting.  When they are two different writers, the
stalled one wakes and opens the stream again, and now it preempts the rightful
writer.  Each open undoes the one before it, and whoever opened last writes.

A single-writer log wants the opposite rule: the first writer keeps the stream,
and a later open is refused until the first one lets go.  That is the `held`
mode.  A `held` open takes the same `append` role under the same replica tag.
While the hold stands, an `append` or `held` open of that stream under that tag
by another session is answered `Stream_held` and registers nothing.  A plain
`append` is refused as well, since a hold that any legacy client could break
would be advisory.  The holder's own re-open is a no-op, readers are
unaffected, and distinct replica tags coexist as they do for `append`.  A plain
appender holds nothing, so a `held` open preempts it.

A `lane` open by another session is refused `Stream_held` under any tag, and a
`held` open takes the lane role from every lane writer already open on the
stream, which keeps its read role.  A lane writer's records take the next free
position, and the holder's next record asserts that same position, so the
holder's record would be dropped as a copy that had already landed.  A NATS,
JetStream, RESP or MQTT publish writes as a lane writer does, so a publish to a
held stream is refused with that front end's own error.

Records already on their way when a hold is granted are judged by the cluster.
A preempted plain appender lands none of its records still in flight, and a
record under another tag is a co-replica's copy and lands.

The hold is the `held` field of the holder's `x2db.openstream` row.  It ends
when that row goes: the holder closes the stream, or its session ends.  A
session ends with the gateway it lives on, so a hold taken through a gateway
that dies ends a few seconds after the cluster records that gateway offline,
or when the gateway starts again, whichever comes first.
An operator breaks a hold with `stream <path> -unhold` (root only), and the
holder hears `GUCloseStreamMsg{reason:preempted}`.

The refusal is the same through every gateway.  Of several `append` or `held`
opens that contend for one stream, the first to reach the cluster wins on every
gateway.

A `held` open's name has to resolve to one stream on the answering gateway when
the request arrives, and a name that does not is refused `Bad_stream_name`.  A
stream created a moment ago through another gateway can meet this refusal, and a
retry a few milliseconds later succeeds.  Two plain `append` opens of one stream
through two gateways inside one round trip can both be granted; a writer that
needs one appender opens `held`.

### Standby append: a writer that takes over
<a href="#standby-append-a-writer-that-takes-over"></a>

Picture a writer that must not stop for long, and a standby kept warm on
another node to replace it.  The standby has to start writing the moment the
first writer dies, and never while it lives, since two writers on one log
interleave.  With `held` the standby is refused and must poll, and it learns of
the death one poll late.  A `standby` open is a `held` open that waits.  The
gateway leaves the open unanswered while the holder holds the stream.  When the
holder lets go, the gateway answers the open with the eof the holder left.  The
waiting opens are answered one at a time, in the order the cluster recorded
them.

The hold ends only when the holder closes, its session ends, the cluster records
its gateway offline, or root runs `stream -unhold`.  A holder that is alive but
slow keeps the stream.

```
# the hot writer, through node 0
x2write -stream:/public/hotwarm -mode:held -gw:0 < hot.input
# the warm standby, through node 1: waits, then writes from where the hot one stopped
x2write -stream:/public/hotwarm -mode:standby -gw:1 < warm.input
```

A writer recorded gone may still be running, behind a network partition, and
its gateway may still have writes on their way.  Once the standby's open is
answered, the cluster refuses every such write `Stream_held`.  So the standby's
first record lands right after the last record of the old writer that the
cluster kept.

A holder that opens its stream again is a new open.  Its writes still on their
way under the previous open are refused `Stream_held`, as a client whose session
moved would be.

### Acks
<a href="#acks"></a>

`GUAckMsg` is the single inbound ack channel; its `reason` field carries the
outcome:

- **Unsequenced publish** (`UGPubMsg`): always acked with a `Reason_Success`
  `GUAckMsg`.
- **Sequenced publish** (`Seqmsg`): success is **silent**, and so is an
  ignored duplicate (a seq below `next_seq`).  A `GUAckMsg` arrives only to
  *reject*, carrying the rejected `(stream_id, seq)` and the reason.
  Confirmation of an accepted sequenced publish is a read-back at the desired
  ack level, not an ack message — this keeps the steady-state publish path
  one-way.

So a non-`Success` `GUAckMsg` on a sequenced stream means one of
`Future_seqno`, `Bad_stream_identifier`, or `Unsupported_operation`; the
reason distinguishes a skip in the producer's numbering (`Future_seqno`) from
a revoked handle (`Bad_stream_identifier`) from a write to a non-writable
stream (`Unsupported_operation`).

### Backpressure on a client that outruns its acks
<a href="#backpressure-on-a-client-that-outruns-its-acks"></a>

A client can publish faster than its confirmations return.  The gateway holds
state for each publish that asks for confirmation until the confirmation comes
back, so it bounds the un-answered publishing that it takes from a session.  It
can neither drop the publishes nor buffer them without bound.  It stops reading
the client's connection, and bytes left unread in the kernel buffer stop the
client's next write, which is backpressure the client already knows how to feel.

So each protocol stops consuming its connection once the session's un-answered
publishes cross a bound — 128 records, or 128KB of payload, whichever comes
first.  The x2 framing can recognize a publish before it consumes it, so only
publishes wait there and control traffic on the same connection stays
responsive.  RESP and MQTT know a message's kind only after parsing it, so the
bound holds the whole connection; that delays new requests from the client and
does not touch delivery to it, which flows out the other way.  Kafka reaches the
same end through its own rule of one request group in flight per session.

This bound is per session.  Each partition that a connection writes also has a
byte limit, the producer's pubcredit, which does not scale with the number of
connections ([x2 protocol](/txt/protocol/x2/README.md#pubcredit)).

### Reads
<a href="#reads"></a>

A `read` open registers the `read` role and returns the real id and current
`eof`.  The client then issues `UGFetchMsg`s for message ranges
([x2 protocol](/txt/protocol/x2/README.md#fetch)).  A fetch that catches up to
the live tail becomes a subscription, and new messages arrive as they are
published.  One connection may hold many independent read requests (e.g. a
gateway serving several users reading different ranges of one stream).
