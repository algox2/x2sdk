## x2 - X2 protocol
<a href="#x2"></a>

The x2 protocol is the binary protocol that a client speaks to a gateway
(`x2gw`).  `x2cli`, `x2read`, `x2write`, `x2bench`, the `lib_x2cli` library and
x2ui all speak it.  This page covers the messages that cross a client
connection.

For each message, this page says when it is sent, what answers it, what may
follow it, and how it fails.  The other front ends of the gateway (Kafka, MQTT,
NATS, RESP, HTTP) are described in [protocols.md](/txt/x2/protocols.md), and
[gw.md](/txt/x2/gw.md) describes the gateway.

### Framing
<a href="#framing"></a>

Every message is a packed struct that begins with an 8-byte `ams.MsgHeader`:
a `type` (u32) and a `length` (u32) that counts the header itself.  Every
multi-byte field is little-endian.  A message ends with its variable-length
fields, such as a stream name or a payload, and `length` covers those too.  A message
that carries records, such as `UGPubMsg`, `Seqmsg` or `Txnmsg`, nests one or more
`ams.MsgHeader`-framed messages after its fixed fields.

The gateway assembles a frame of up to 1 MiB, or up to the topology's payload
allowance plus an envelope when that is larger.  It refuses a larger frame by
its head and discards the rest of its bytes as they arrive:

| Frame too large | Gateway's answer |
| --------------- | ---------------- |
| `UGPubMsg`      | `GUAckMsg` with `Message_too_large`, `beg_seq` and `end_seq` 0 |
| `Seqmsg`        | `GUAckMsg` with `Message_too_large`, both positions the frame's `seq` |
| any other type  | none; the gateway counts it and logs `x2gw.frame_toobig` |

The connection survives each of these.  A `length` below 8 names no frame.  The
gateway closes that connection and sends nothing that names the cause.  It
skips a message of an unknown type, and a message shorter than its fixed
fields, without an answer.  It counts each one in `n_frame_unknown`, which it
reports as the metric `<gateway>.n_frame_unknown`.

### Transports
<a href="#transports"></a>

Every transport carries the same byte stream of messages.

| Transport  | Port                       | Principal before authentication |
| ---------- | -------------------------- | ------------------------------- |
| TCP        | `x2`, 8850                 | anon |
| TLS        | `x2s`, 8851                | anon, or the certificate's user under mTLS |
| Unix       | `x2l`, a socket in initdir | anon |
| WebSocket  | the `http` or `https` port | the HTTP-authenticated user, or anon |
| shm bridge | shared memory              | the user the userproc's bridge row names |

- A WebSocket client asks for the protocol with `Sec-WebSocket-Protocol: x2`,
  or by the URI `/.well-known/x2`.  The messages run across WebSocket frames as
  one byte stream: a frame may hold several messages; a message may span
  frames.  The gateway answers in binary frames of at most 64 KiB.
- A userproc launched as `native-api` reaches its gateway over a shm bridge,
  one message at a time.
- A gateway at its connection bound (`maxconn`, 1000 by default) closes each
  new socket at once, before any message.

### Kinds of message
<a href="#kinds-of-message"></a>

A client names each request by a request id that it picks, an `x2.RequestId`.
The gateway copies that id into the messages that answer the request, and
attaches no meaning to it.  The messages fall into seven kinds:

| Kind        | Meaning |
| ----------- | ------- |
| request     | a client message that the gateway answers |
| answer      | a gateway message that a request caused |
| end         | `GUEndRequestMsg`, the last answer of a request |
| watch       | a request that stands until the client ends it, answered by reports |
| report      | a message that a watch sends as the fact it watches changes |
| one-way     | a client message with no answer on success |
| unsolicited | a gateway message that no request caused |

`GUErrorMsg` refuses a request.  Whether an end follows the error depends on
the request ([How each request ends](#how-each-request-ends)).

### Message index
<a href="#message-index"></a>

From the client to the gateway:

| Message                    | Type | Kind    | Answered by |
| -------------------------- | ---- | ------- | ----------- |
| `UGConnectMsg`             | 559  | request | `GUConnectMsg`, `GUGatewayMsg` |
| `UGAuthMsg`                | 550  | request | `GUAuthMsg` |
| `HbMsg`                    | 2012 | one-way | nothing |
| `UGOpenStreamMsg`          | 551  | request | `GUOpenStreamResponseMsg` per stream, end |
| `UGCloseStreamMsg`         | 706  | request | `GUCloseStreamMsg` |
| `UGPubMsg`                 | 552  | request | `GUAckMsg` |
| `Seqmsg`                   | 622  | one-way | `GUAckMsg` on a reject only |
| `UGSyncMsg`                | 701  | request | `GUSyncMsg` |
| `UGPubcreditMsg`           | 3121 | one-way | `GUPubcreditMsg` once the limit rises |
| `UGStampMsg`               | 3118 | one-way | nothing |
| `UGCutMsg`                 | 743  | request | end |
| `UGFetchMsg`               | 554  | request | `Txnmsg` and `GapMsg` in order, end |
| `UGFetchSuspendMsg`        | 555  | one-way | nothing |
| `UGSetInorderMsg`          | 553  | one-way | nothing |
| `UGEndRequestMsg`          | 723  | request | end |
| `UGQueryKeyMsg`            | 609  | request | `GUQueryRecMsg` per key, end |
| `UGQueryRangeMsg`          | 3125 | request | `GUQueryRecMsg` per key, end |
| `UGQueryIndexRecMsg`       | 3003 | request | `Indexrec`, `GUQueryRecMsg` per record, end |
| `UGQueryIndexTimeMsg`      | 3008 | request | `Indexrec`, `GUQueryRecMsg` per record, end |
| `UGCmdMsg`                 | 558  | request | `GUCmdOutputMsg`, end |
| `UGWatchMsg`               | 762  | watch   | `GUWatchMsg`, `GUEofMsg`, `GUMemberMsg`, `GUSsimMsg`, `GUWatchEndMsg` |
| `UGSetWatchRateMsg`        | 763  | one-way | nothing |
| `UGSubscribeMetricRegxMsg` | 556  | watch   | `GUDefMetricMsg`, `GUUpdateMetricMsg`, `GUUndefMetricMsg` |
| `UGSubscribeMetricIdMsg`   | 760  | one-way | nothing |
| `UGBoostMetricMsg`         | 3104 | one-way | nothing |
| `UGDefMetricMsg`           | 3140 | one-way | `GUErrorMsg` on a refusal only |
| `UGPubMetricMsg`           | 3141 | one-way | nothing |
| `UGUndefMetricMsg`         | 3139 | one-way | nothing |

From the gateway to the client:

| Message                   | Type | Kind                | Cause |
| ------------------------- | ---- | ------------------- | ----- |
| `GUConnectMsg`            | 560  | answer              | `UGConnectMsg` |
| `GUGatewayMsg`            | 754  | answer, unsolicited | `UGConnectMsg`; a node's state moved |
| `GUAuthMsg`               | 658  | answer              | `UGAuthMsg` |
| `HbMsg`                   | 2012 | unsolicited         | once a second, when the client asked |
| `GUOpenStreamResponseMsg` | 637  | answer              | `UGOpenStreamMsg` |
| `GUCloseStreamMsg`        | 720  | answer, unsolicited | `UGCloseStreamMsg`; the gateway ended a role |
| `GUAckMsg`                | 620  | answer              | `UGPubMsg`; a refused `Seqmsg` |
| `GUSyncMsg`               | 714  | answer              | `UGSyncMsg` |
| `GUPubcreditMsg`          | 3122 | answer, unsolicited | a write open; the limit rose |
| `Txnmsg`                  | 732  | answer              | `UGFetchMsg` |
| `GapMsg`                  | 3006 | answer              | `UGFetchMsg` |
| `Indexrec`                | 750  | answer              | `UGQueryIndexRecMsg`, `UGQueryIndexTimeMsg` |
| `GUQueryRecMsg`           | 751  | answer              | the four queries |
| `GUCmdOutputMsg`          | 715  | answer              | `UGCmdMsg` |
| `GUWatchMsg`              | 765  | report              | an eof or member watch |
| `GUWatchEndMsg`           | 3116 | report              | a watch's snapshot ended |
| `GUEofMsg`                | 747  | report              | an eof watch |
| `GUMemberMsg`             | 753  | report              | a member watch |
| `GUSsimMsg`               | 755  | report              | an ssim watch |
| `GUDefMetricMsg`          | 757  | report              | the metric subscription |
| `GUUpdateMetricMsg`       | 758  | report              | the metric subscription |
| `GUUndefMetricMsg`        | 767  | report              | the metric subscription |
| `GUErrorMsg`              | 638  | answer              | any request it refuses |
| `GUEndRequestMsg`         | 722  | answer              | the end of a request |

### Connection lifecycle
<a href="#connection-lifecycle"></a>

A connection starts on the pre-login session `anon`, which every
unauthenticated connection of the gateway shares.  The first successful
`UGAuthMsg` gives the connection a client session of its own, keyed
`<gateway>@<n>`.  A client session holds exactly one connection.  It ends when
that connection ends.  A WebSocket connection gets its client session at
the upgrade, under the user that HTTP authenticated.

```text
client                                         gateway
  | --- UGConnectMsg ------------------------->  |
  | <-- GUConnectMsg --------------------------  |   refused: GUErrorMsg, then close
  | <-- GUGatewayMsg --------------------------  |
  | --- UGAuthMsg ---------------------------->  |
  | <-- GUAuthMsg -----------------------------  |   refused: GUAuthMsg, then close
  |                                              |
  | --- UGOpenStreamMsg ---------------------->  |
  | <-- GUOpenStreamResponseMsg (per stream) --  |
  | <-- GUEndRequestMsg -----------------------  |
  |                                              |
  |   publish, fetch, query, watch, command      |
  |   HbMsg both ways, when the client asked     |
```

The gateway enforces no order among these messages.  It answers each message in
whatever state the connection is in.  `lib_x2cli` sends `UGConnectMsg`, then
`UGAuthMsg` once `GUConnectMsg` arrives.  A gateway table can arrive before
`GUConnectMsg`, when a node's state moves first.

Before the first successful `UGAuthMsg`, the gateway handles each request as
follows:

| Request                                 | Before login |
| --------------------------------------- | ------------ |
| `UGConnectMsg`, `UGAuthMsg`, `HbMsg`    | as always |
| `UGCmdMsg`                              | runs as anon |
| `UGOpenStreamMsg`                       | `Unauthorized`, "no session", then an end |
| `UGCutMsg`                              | `Unauthorized`, "no session", then an end |
| `UGFetchMsg`, `UGQueryKeyMsg`           | refused: the session holds no open |
| `UGQueryRangeMsg`, `UGQueryIndexRecMsg` | `Unauthorized`, "not a reader", then an end |
| `UGQueryIndexTimeMsg`                   | `Unauthorized`, "not a reader", then an end |
| `UGPubMsg`, `Seqmsg`, `UGSyncMsg`       | refused: the session holds no write role |
| `UGCloseStreamMsg`                      | answered `userreq` |
| `UGEndRequestMsg`                       | answered with retcode 0 |
| watch and metric messages               | `Unauthorized`, "no session" |
| `UGSetWatchRateMsg`, `UGStampMsg`       | ignored |

The gateway ends a connection on its own in these cases:

| Cause                                  | What the client gets first |
| -------------------------------------- | -------------------------- |
| `UGConnectMsg` refused                 | the `GUErrorMsg`, then a close |
| `UGAuthMsg` refused                    | the `GUAuthMsg`, then a close |
| a frame `length` below 8               | a close |
| silence past the deadline              | a reset; queued output is lost |
| `conn -kill` or `session -kill`        | a reset |
| the runlevel falls below `multiuser`   | a reset, for each session of a user other than root and anon |
| the gateway fails to start the session | a close, which may lose the `GUAuthMsg` |

The gateway sends no farewell when it exits.

### Connect
<a href="#connect"></a>

`UGConnectMsg` checks that the client speaks the gateway's protocol to the
right cluster.  It also sets the connection's heartbeat and pubcredit.  Its
fields:

| Field       | Meaning |
| ----------- | ------- |
| `heartbeat` | 1 asks the gateway to send `HbMsg` once a second |
| `hbtimeout` | seconds of silence before the gateway drops the connection; 0 keeps its default |
| `signature` | the protocol signature of the client's build; null skips the check |
| `protover`  | the protocol version that the client speaks, as major.minor |
| `fsid`      | the cluster's filesystem GUID; null skips the check |
| `pubcredit` | 1 asks the gateway to send each pubcredit limit (see [Pubcredit](#pubcredit)) |

The gateway answers with `GUConnectMsg` and then `GUGatewayMsg`.
`GUConnectMsg` carries the gateway's `signature`, `protover` and `fsid`, the
`heartbeat` in force, the `hbtimeout` granted, the cluster's `runlevel`, the
answering gateway's proc id (`gw`), the `acklevel` that the cluster promises (2
across nodes, 1 on a single node) and the cluster nickname (`clustername`).

The protocol version is major.minor, and `acr dmmeta.nsversion:x2` prints the
version that a build speaks.  A gateway serves a client with its own major and
a minor at most its own.  So a client keeps connecting to a gateway of a later
release until the major changes.  A client at the gateway's own version must
also carry the gateway's signature, or a null one, because two builds at one
version with different signatures come from a schema that changed without a new
version.  The start of `UGConnectMsg` through `protover` and the whole of
`GUErrorMsg` stay the same in every version.

The gateway refuses a connect with a `GUErrorMsg` under the default request id
(proc 0, value 1), and then closes the connection:

| Reason           | When |
| ---------------- | ---- |
| `Bad_signature`  | the version or the signature is outside what the gateway serves; the text names both versions |
| `Bad_filesystem` | the fsid differs from the cluster's; text "Filesystem GUID mismatch" |

A second `UGConnectMsg` is judged and answered again.  It can turn
heartbeats and pubcredit on, and never off.

### Authenticate
<a href="#authenticate"></a>

`UGAuthMsg` carries a SASL `mechanism` and its `data`.  The gateway takes one
mechanism, `OAUTHBEARER`, whose data carries a token:
`n,,\x01auth=Bearer <token>\x01\x01`.  The exchange takes one round trip.
Empty `mechanism` and `data` keep the principal the connection already has:
anon, the mTLS user, the HTTP user or the bridge user.

The gateway answers with one `GUAuthMsg` carrying a `status` and the
`username` the connection ended up as.  Any status other than `success` is
followed by a close, so a connection gets one failed attempt.

| `status`          | When |
| ----------------- | ---- |
| `success`         | the token matches a user, or the credentials were empty and the connection's principal may log in |
| `bad_mechanism`   | the mechanism is not enabled; `mechanism` lists the enabled ones |
| `bad_data`        | the data carries no token |
| `bad_credentials` | the token is unknown, wrong or dead, or its user is disabled or being deleted; `data` names a refusal of a valid token |
| `unavailable`     | the credential is valid, but the cluster admits no such login now: the runlevel admits only root, partition 0 is storage held, or no fresh session can be made (a session cap); `data` names the reason, and is empty when the gateway could not make the session |

A client takes `unavailable` as a lost connection and dials again within its
retry budget, so a daemon started during a boot logs in once the cluster
reaches multiuser.  A client older than protocol 1.3 reads it as any other
refusal and ends.

A credentialed attempt waits until every user and token created before it is
applied at the gateway.  Messages the client sends behind it wait for the
verdict.  Every message sent behind a successful login, with credentials or
without, is handled as the logged-in session's.  `UGAuthMsg` may be sent again
on an authenticated connection.  A new principal ends every open and every fetch
of the session.  The client is told `GUCloseStreamMsg` `revoked` for each stream
it held for writing.  The cwd moves to the new user's home directory.

### Heartbeat
<a href="#heartbeat"></a>

The gateway drops any connection that sends nothing for its deadline, whether
or not it asked for heartbeats.  The deadline is 10 seconds unless
`UGConnectMsg` asked for another.  The topology's `maxhbtimeout` caps it.
A connection that holds a whole message in the gateway's buffer, or that the
gateway has stopped reading, is not dropped for silence.  The exception is a
`UGCmdMsg` waiting on the connection's own output: that connection is dropped
when it has neither sent nor read anything for its deadline.  Send `HbMsg` once
a second on a connection that may fall quiet.

With `heartbeat` set, the gateway sends `HbMsg` once a second.  A bridge
always gets heartbeats.  A userproc whose start is slow gets its first deadline
from `userproc -create -hbtimeout:N`, since its countdown starts when its child
is forked.

### Gateway table
<a href="#gateway-table"></a>

`GUGatewayMsg` lists every gateway that serves the port kind the client dialed,
on a node that is not recorded down.  Each entry is an `x2.GwAddr`: the
gateway's proc id and a `host:port` on the network the client dialed through.
The gateway sends it after `GUConnectMsg`.  It sends it again, unsolicited, to
every connection whenever a node's state moves.  A client can spread over
these gateways, or fail over to one that it was never given.

### Open a stream
<a href="#open-a-stream"></a>

`UGOpenStreamMsg` opens every stream that its `name` selects.  The name is a
path, relative to the session's cwd, and may hold a `%` wildcard.  A trailing
`/` opens what a cut entry references (see [checkpoint.md](/txt/x2/checkpoint.md)).
The `mode` is one of four:

| `mode`   | Meaning |
| -------- | ------- |
| `read`   | read only |
| `lane`   | write, with many writers; the cluster merges their records |
| `append` | write, with the producer numbering its messages from the eof |
| `held`   | `append` that refuses another session's same-replica append or any lane |

`replica` is a tag, `A` by default.  An append open preempts another session's
append under the same tag.  Appends under different tags coexist.

A `held` open preempts a plain `append` writer under its tag and every lane
writer of the stream.  The eof that a successor's open answers is the boundary.
Records below it stay, and the cluster drops any record that the preempted
holder sends after the successor opened.  The successor's records are the
stream's from that eof.

The answer is one `GUOpenStreamResponseMsg` per stream opened, and a
`GUErrorMsg` per stream refused, in any mix.  A `GUEndRequestMsg` with retcode
0 follows the last of them every time.  The end is what completes the open.  A
write open on a connection that set `pubcredit` gets a `GUPubcreditMsg` just
ahead of the response, when the open starts a grant on its partition.

`GUOpenStreamResponseMsg` carries:

| Field          | Meaning |
| -------------- | ------- |
| `request_id`   | the client's |
| `stream_id`    | the stream; for a `lane` open, the write handle |
| `name`         | the path opened |
| `end_seq`      | the stream's eof at the open |
| `beg_seq`      | where to start reading: 0, or the cut's position for a cut entry |
| `part_beg_seq` | the same start on the partition axis |
| `single`       | `beg_seq` names one message, because the entry names a position |
| `native_gw`    | a gateway close to the partition; 0 when unknown |
| `best_gw`      | the gateway that this one judges best for the whole connection |

A `lane` open answers a write handle, which is the stream id with the lane axis
set to the gateway's node.  Publish, sync and close take the handle.

The two gateway fields are a hint.  A publish that enters through `native_gw`
takes the shortest path to its partition.  For a write open `best_gw` is the
least loaded gateway.  For a read open it is a gateway close to the partition,
as long as that gateway's publish rate is within the topology's `gwmoverate`
(100K messages a second by default) of the least loaded one's.  A client may
ignore both.  `x2write` follows `best_gw`, and moves to `native_gw` under
`-gw:home`.

The open is ordered against the cluster's configuration.  An open sent after a
`path -create` succeeded, through any gateway, finds the stream.

Refusals of the whole request:

| Reason                  | When |
| ----------------------- | ---- |
| `Unauthorized`          | before login ("no session"); or nothing matched, and the path is hidden |
| `Bad_stream_name`       | nothing matched a visible path |
| `Bad_stream_name`       | an `append` or `held` name selected more than one stream |
| `Bad_stream_name`       | a `held` name does not select one stream on this gateway |
| `Bad_stream_name`       | a cut entry holds no address, or names a stream this gateway lacks |
| `No_checkpoint`         | a cut entry does not exist |
| `History_gone`          | a cut entry's cut is gone, or a position is below retention |
| `Unauthorized`          | the session may not read a stream of a cut entry |
| `Unsupported_operation` | a cut entry opened in a write mode |
| `Open_cap_reached`      | a cut entry's streams do not all fit under the bound on open streams |

Refusals of one stream, which leave the others opened:

| Reason             | When |
| ------------------ | ---- |
| `Unauthorized`     | the ACL denies the mode; the text names the path |
| `Partition_closed` | a write open on a partition that is configured closed |
| `Bad_stream_name`  | a `lane` open of a partition or a lane, which has no stream axis |
| `Stream_held`      | another session holds the stream under the same tag, or at all for `lane` |
| `Stream_closed`    | the stream is closed |

- A write open can also be refused `Partition_closed`, `Stream_closed`,
  `Request_timeout` or `Source_canceled` by the cluster.  The refusal takes back
  the roles that the open added on the stream.  A role the session held before
  the open stays.

An open that runs past the user's or the cluster's bound on open streams keeps
the streams that fit.  It gets one `Open_cap_reached` after the last of them.
Nothing bounds how long an open waits for the cluster.  A pending open ends with
its connection.

### Close a stream
<a href="#close-a-stream"></a>

`UGCloseStreamMsg` drops every role that the session holds on a stream.  It
takes the stream id or the write handle.  The gateway answers
`GUCloseStreamMsg` with reason `userreq` and the real stream id.  The answer
carries no request id.

The read role goes at once.  A write role goes once every publish sent before
the close has taken its position.  The answer therefore means that every
earlier write has landed.  A close of a stream the session does not hold is
answered `userreq` too.  The session's fetches on the stream outlive the close, so end them with
`UGEndRequestMsg`.

### The gateway closes a stream
<a href="#the-gateway-closes-a-stream"></a>

The gateway sends `GUCloseStreamMsg` on its own when it ends a role:

| `reason`    | When |
| ----------- | ---- |
| `preempted` | another session opened `append` or `held` under the same replica tag, or `held` over a lane writer, or root ran `stream -unhold` |
| `revoked`   | an ACL change took the write grant away, or the session re-authenticated as another principal |
| `deleted`   | the stream's path entry was deleted |
| `partclose` | the stream's partition was configured closed |

- A preempted `append` writer loses its read role on the stream too.  Its next
  fetch there is refused `Stream_access_revoked`.  A lane writer that a `held` open
  preempts keeps its read role, and its fetches run on.
- `revoked` and `deleted` go only to a session that holds the stream for
  writing.  A reader is told nothing.  Its fetch runs on.
- `partclose` is followed by a `GUAckMsg` `Partition_closed` for each publish
  still queued at the gateway.

### Publish with an ack
<a href="#publish-with-an-ack"></a>

`UGPubMsg` publishes one or more messages to a stream that the session opened
for writing.  It carries a `request_id`, the `stream_id` or write handle, an
event `timestamp` (0 lets the gateway stamp its own clock) and the messages in
`record`.

The gateway answers each `UGPubMsg` exactly once, after its messages have taken
their positions on the stream, while one node holds them (acklevel 1;
[What a write acknowledgment promises](/txt/x2/data-safety.md#what-a-write-acknowledgment-promises)).
The answer is a `GUAckMsg` with reason
`Success`, the real `stream_id`, and `beg_seq` and `end_seq`, the positions that the messages took
on the stream.  The gateway may merge a session's run of publishes into one
record.  Each still gets its own ack.  Within a merged run the first
publish's ack comes last.  A stream that discards its contents is acked at once,
with `beg_seq` and `end_seq` 0.

These refusals arrive as a `GUErrorMsg`:

| Reason                  | When |
| ----------------------- | ---- |
| `Stream_access_revoked` | the session holds no write role on the stream |
| `Partition_closed`      | the stream's partition is configured closed |
| `Bad_stream_identifier` | the id names no stream |
| `Unsupported_operation` | the stream is not writable |

These refusals arrive as a `GUAckMsg` with the reason:

| Reason              | When |
| ------------------- | ---- |
| `Message_too_large` | the payload exceeds the allowance |
| `Bad_message_shape` | a keyed message wraps more than one message |
| `Partition_closed`  | the partition closed while the publish was queued |
| `Request_timeout`   | the cluster did not answer within 10 seconds |
| `Stream_closed`     | the stream is closed |
| `Source_canceled`   | a failover canceled records that the session's source stamp covers |

### Sequenced publish
<a href="#sequenced-publish"></a>

`Seqmsg` publishes one message at a position that the producer numbers.  Open
the stream `lane`, `append` or `held`, and number the first `Seqmsg` with the
`end_seq` of the open's answer.  It carries the write handle as `stream_id`, the
`seq`, an event `timestamp` and the `payload`.

The gateway keeps the next position it expects on each stream that the session
writes.

| `seq`                      | Outcome |
| -------------------------- | ------- |
| equal to the next position | accepted, with no answer |
| below it                   | ignored as a resend, with no answer |
| above it                   | refused `Future_seqno` |

A refusal is a `GUAckMsg` with no request id, the `stream_id` as sent,
`beg_seq` and `end_seq` equal to the `seq`, and the reason.  Besides
`Future_seqno`, the reasons are `Message_too_large`, `Bad_message_shape`,
`Unsupported_operation`, `Stream_access_revoked`, `Partition_closed` and
`Bad_stream_identifier`, under the conditions of [Publish with an
ack](#publish-with-an-ack).  A refused message leaves the next position where it
was.

The producer confirms an accepted `Seqmsg` by watching the stream's eof
([Watch](#watch)) or with `UGSyncMsg`.  The cluster drops a `Seqmsg` without a
word when the stream is closed, when a failover canceled records that the
session's source stamp covers, or when another replica already wrote the
position.

The same rules make the path idempotent.  A producer that reconnects opens the
stream again.  The answer's `end_seq` says where to resume, and the gateway
ignores the messages the producer resends from below it.  A producer that must
survive its own restart opens `append` under one replica tag, so its new
instance preempts the stale one.  Two redundant producers open under distinct
tags, and the partition keeps one record per position
([idempotency.md](/txt/x2/idempotency.md)).

### Pubcredit
<a href="#pubcredit"></a>

The gateway gives every connection a byte limit per partition it opens for
writing.  It counts the length of every publish it reads there.  A publish that
takes the count past the limit stops the gateway reading the connection until
the limit rises.  The limit rises as the partition takes the publishes.  It
stays put while the partition is held.

A connection that set `pubcredit` in `UGConnectMsg` is told each limit:

- `GUPubcreditMsg` carries the partition's id and `maxbyte`, the count the
  connection may reach.  The first arrives just ahead of the open answer that
  started the grant.  The next ones arrive as the limit rises.
- Count every publish frame you send to that partition, and send one only when
  it fits.  Then one held partition stops only its own streams.
- When the next publish does not fit, send `UGPubcreditMsg` with your count.
  The gateway answers only by raising the limit.  When it finds that the
  partition sat idle waiting for you, it doubles the window.

The window starts at 64 KiB, or one largest publish, and doubles up to 1 MiB.
The gateway stops raising a limit while 128 publishes there await their acks.

### When the gateway stops reading
<a href="#when-the-gateway-stops-reading"></a>

The gateway pushes back on a client by not reading from it.  A message that the
gateway defers stays in the connection's buffer.  The gateway reads the
connection again once the cause clears:

| Message                       | Waits while |
| ----------------------------- | ----------- |
| any                           | the connection is over a pubcredit limit |
| any                           | a credentialed `UGAuthMsg` ahead of it is being judged |
| a publish with no grant here  | the session has 128 publishes, or 128 KiB, awaiting acks |
| `UGOpenStreamMsg`, `UGCutMsg` | the cluster has not yet recorded a new session |
| `UGCmdMsg`                    | more than 128 KiB of output stands ahead of the end of the last command answer |
| `UGSubscribeMetricRegxMsg`    | the metric feed has no room, or the previous subscription is ending |
| `UGSubscribeMetricIdMsg`      | the metric feed has no room |
| `UGSetWatchRateMsg`           | the metric feed has no room |

The client's socket fills behind the held message, and TCP pushes back on the
client.  A connection the gateway has stopped reading is not dropped for
silence, with one exception.  A client whose `UGCmdMsg` waits on its own output
is dropped when it reads none of that output for its heartbeat deadline.

### Sync
<a href="#sync"></a>

`UGSyncMsg` names a stream, by id or write handle, and asks where it ends once
every publish that the session sent before the sync has taken its position.  The
gateway answers `GUSyncMsg` with the real `stream_id` and the stream's `eof`.  A
stream that is not writable, or that discards its contents, is answered at
once with the gateway's own eof.  Neither message carries a request id.

A refusal is a `GUErrorMsg` under the default request id.  The reasons are those
of a publish that has no write role, plus `Partition_closed`, `Request_timeout`,
`Stream_closed` and `Source_canceled`.

### Source stamp
<a href="#source-stamp"></a>

A reader that writes what it computes sends `UGStampMsg` ahead of its output.
It names a partition it reads and the position it has consumed there, as an
epoch and an eof.  Every later publish of the session into any stream carries
the stamp.  When a failover cancels the records below the stamp, the cluster
refuses the publish `Source_canceled`.  The message has no answer.  The gateway
ignores it before login, or when `part_id` names no partition.

### Seal a checkpoint
<a href="#seal-a-checkpoint"></a>

`UGCutMsg` points a cut entry at a cut ([checkpoint.md](/txt/x2/checkpoint.md)).
It carries the `entry` path, relative to the cwd, and the positions in `comp`,
one per stream.  The gateway writes the session's user into `owner`, whatever
the client sent.  A `GUEndRequestMsg` with retcode 0 answers a seal that
landed.  A refused seal gets a `GUErrorMsg` and then the same end:

| Reason               | When |
| -------------------- | ---- |
| `Unauthorized`       | before login, or no write grant on the entry or its directory |
| `Bad_stream_name`    | `comp` is empty |
| `Checkpoint_refused` | the cluster refused the move |

The cluster refuses a seal that a later seal of the same entry overtook, or
whose cut did not land within 10 seconds.  It also refuses one that would move
the entry backwards, or that passes the entry bound.  Nothing bounds how long a
seal waits.  A pending seal ends with its connection.

### Fetch
<a href="#fetch"></a>

`UGFetchMsg` reads the positions `[beg_seq, end_seq)` of a stream that the
session opened.  Its `flags` carry the `acklevel` (bits 0-2) and `hdronly` (bit
3).  The gateway answers with the records in order, each a `Txnmsg`, and a
`GUEndRequestMsg` with retcode 0 once the range is delivered.  An empty range
gets the end alone.  A range that runs to 2^64-1 reads the live tail and never
ends on its own.

A `Txnmsg` carries no request id.  Match it to its fetch by `stream_id` and
position.  It names its record on three axes (`part_seq`, `stream_seq`,
`lane_seq`), and carries the `epoch`, the source node, the `event_time`, the
`seq_time`, and `nmsg` messages back to back.  The `event_time` is the record's
publish time.  A message whose publisher stated when its event happened carries
that time in an `x2.EventTimeMsg` around its body, inside the `x2.KeyedMsg`
when the message is keyed.  A client reports a message's event time as that
time, else the record's `event_time` (`x2::GetEventTime`).  A record may hold several messages.  It arrives
whole.

- `acklevel` 0 or 1 delivers every record once it has its position.  A higher
  level delivers a record once that many nodes hold it.
- `hdronly` delivers each message as its 8-byte header alone, which keeps the
  message's type.  The payload never reaches the client or counts against the
  reader's credit, so one credit window carries many more headers than records.
- A time marker, which some streams carry, is a record too.

History and the live tail arrive as one run, so a reader sees one ordered run
wherever it starts.  A `GapMsg` stands in for positions that retention freed.
It carries the fetch's `request_id` and the range `[beg, end)` that is gone.  It
arrives in order with the records.  The fetch moves past it.

A second `UGFetchMsg` with the same request id on the same stream replaces the
first.  The gateway drops what it had queued for the first, sends it no end,
and delivers from the new `beg_seq`.  The same id on another stream starts a
second fetch.

Each refusal is a `GUErrorMsg` alone:

| Reason                  | When |
| ----------------------- | ---- |
| `Bad_stream_identifier` | the id names no stream; the text names the id |
| `Stream_access_revoked` | the session does not hold the stream open, or lost its role |
| `Unauthorized`          | the session holds only keys of the stream, which a range read cannot serve |
| `Unsupported_operation` | the stream discards its contents |
| `Source_canceled`       | a failover canceled records that this fetch delivered |

`Source_canceled` arrives during delivery and ends the fetch.  Read again from a
position you trust.  A fetch also ends without a word when the connection ends,
or when the session re-authenticates as another principal.

`UGFetchSuspendMsg` with `suspend` set holds back every fetch of the session
that has not started delivering.  Clearing it releases them together.  It does
not pause a fetch that is already delivering.

`UGSetInorderMsg` with `inorder` set delivers every fetch of the session in one
merged order, ranked by each record's `seq_time` and then its partition.  Every
reader computes the same rank from the records, so two readers of the same
streams see the same order.  The merge counts a fetch from the moment the
gateway receives it.  A fetch that waits for its next record, at its stream's
eof too, holds the merge until the record arrives or its appender states a
later pass time.  The statement takes about 100 ms plus a round trip at
acklevel 1, and above acklevel 1 it waits until the partition holds a later
record.  A fetch that arrives after the merge began joins behind the records
the merge already served.  So open every
stream first, and once the last open has ended, send all the fetches in one
batch: suspend, send the fetches, and resume.

### Key query
<a href="#key-query"></a>

`UGQueryKeyMsg` looks up one or more keys of a stream with a keyed index.  Its
`key` field holds a run of `x2.Key` messages.  The gateway answers each key
with one `GUQueryRecMsg`.  A `GUEndRequestMsg` with retcode 0 follows the last.

- A hit is the record that holds the key, cut to the message that holds it.
- A miss is a bare `x2.KeyedMsg` with the key and the `del` flag, and no payload.
- A key that the session may not read answers as a miss, at once, ahead of
  every other answer.  The answers are in no particular key order.

The read sees every write that the gateway acked on the partition before the
query.  A refusal is a `GUErrorMsg`, followed by an end whose retcode is the
reason:

| Reason                  | When |
| ----------------------- | ---- |
| `Stream_access_revoked` | the session does not hold the stream open |
| `Bad_stream_identifier` | the id names no stream |
| `Unsupported_operation` | the stream discards its contents, or has no keyed index |
| `Message_too_large`     | a key is longer than one query frame holds; the text names the limit |
| `Request_timeout`       | the cluster did not answer within 10 seconds; text "lookup failed" |
| `Query_chunk_lost`      | an answer lost a chunk; text "lookup failed" |

### Key range read
<a href="#key-range-read"></a>

`UGQueryRangeMsg` reads one page of a key range, in key order.  It names the
`stream_id` and an `index`, where an empty name reads the keyed index.
`max_key` caps the page at 1 to 256 keys.  `rev` walks back from the range's
end.  `bound` holds two `x2.Key`: the first key of the range, and the key past
it.  An empty key is an open bound.

Each key gets one `GUQueryRecMsg` with the key's current record.  A deleted key
gets none.  A page may also stop short of `max_key` because of its byte size.
When keys remain, one more `GUQueryRecMsg` wraps an `x2.Key` that says where the
next page resumes.  Walking forward, it is the next key, where the next page
starts.  Walking back, it is the last key answered, before which the next page
ends.  A `GUEndRequestMsg` with retcode 0 ends each page.  A page with no resume
key ends the range.

Refusals take the shape of a key query's:

| Reason                                | When |
| ------------------------------------- | ---- |
| `Unauthorized`                        | the session holds no open, or lacks `r` on the stream for more than one key |
| `Unauthorized`                        | a one-key read names a key that the session may not read |
| `Unsupported_operation`               | the stream discards its contents, or has no such index |
| `Bad_message_shape`                   | `max_key` is outside 1 to 256, or a dense index's bound is not decimal |
| `Request_timeout`, `Query_chunk_lost` | as for a key query |

### Index record query
<a href="#index-record-query"></a>

`UGQueryIndexRecMsg` reads the records that an index files under one id.  What
it reads depends on `key` and `index`:

| `key` | `index`          | Reads |
| ----- | ---------------- | ----- |
| set   | empty            | the history of one key of the keyed index |
| set   | a declared index | the records of the id the key spells in decimal |
| empty | a declared index | the records of `id` |
| empty | empty            | every key's newest record, in stream order |

`lastn` keeps the newest N records.  `start` and `end` bound the window by
index position.  `tomb` answers a deleted key's tombstone.

`UGQueryIndexTimeMsg`, new in protocol 1.1, carries the same fields and two
more, `tbeg` and `tend`, which bound a key's history, or a resolution, by time.
The answer holds every record whose time meets `[tbeg, tend)`; 0 leaves an end
open.  The committer seeks `tbeg` and stops at the first record starting at
`tend`, so this holds for a history in
time order: a record written after a later one may be missed.  A resolution's
blocks that its store does not hold yet may add earlier ones.  A client sends
`UGQueryIndexTimeMsg` for a time window and `UGQueryIndexRecMsg` for every
other read, which a 1.0 gateway answers too.

The answer opens with a bare `x2.Indexrec`, outside any `GUQueryRecMsg`, which
names the request and the `id`.  One `GUQueryRecMsg` per record follows, and
then a `GUEndRequestMsg`.  Its retcode is 0, or `Query_answer_short` (22) when
the answer fell short of its window.  No `GUErrorMsg` comes with a short
answer.

| Reason                  | When |
| ----------------------- | ---- |
| `Unauthorized`          | the session holds no open, or lacks the grant for what it reads |
| `Unsupported_operation` | the stream discards its contents, or has no such index |
| `Unsupported_operation` | a key's history asked of an index not declared `-history` |
| `Bad_message_shape`     | a dense index's key is not decimal |
| `Bad_message_shape`     | a time window on a read that is not a key's history or a resolution, or with `lastn`, `start` or `end` |
| `Request_timeout`       | the cluster stopped answering |

### Run a command
<a href="#run-a-command"></a>

`UGCmdMsg` runs one command line from `payload`, in the language that `x2cli`
takes ([x2cmd](/txt/protocol/x2cmd/README.md)).  The cluster runs it on every
process that answers the command.  The gateway collects their output.  The
`target_proc` field is ignored.  Prefix the line with `at <regx>` to choose the
processes.

The answer arrives whole once every process has answered, or after 10 seconds:

1. A `GUCmdOutputMsg` with logcat `stderr` for a notice from the gateway, when
   it has one.
2. A `GUCmdOutputMsg` with logcat `stderr` for each process that wrote to
   stderr, in process order.
3. One `GUCmdOutputMsg` holding every process's stdout.  Each ssim line carries
   a `from:<proc>` attribute.  The logcat is `stdout`, or `plain` for text that
   is not ssim.
4. A footer `GUCmdOutputMsg`: `x2rest.Cmdstat lines:N status:S benign:Y|N
   upnode:<nodes>`.  `benign` says the command changed nothing.  `upnode` lists
   the nodes recorded up.
5. A `GUEndRequestMsg` with retcode 0.

The footer's `status` is the verdict.  It is 0 when every process succeeded.
Otherwise it is the worst of 401 (refused or failed), 500 (refused at the
gateway, such as an unknown command), 503 (a node is down) and 504 (a process
did not answer in time).  A command never gets a `GUErrorMsg`.  Before login a
command runs as anon, and `userproc` refuses to start a process for it.  `cd`
changes the session's cwd, which relative paths in later requests resolve
against.

### Watch
<a href="#watch"></a>

A watch is the session's standing interest in one kind of fact under a set of
prefixes.  `UGWatchMsg` names the `watchtype`, a `verb` and a `path`:

| `watchtype` | `path`                             | Reports |
| ----------- | ---------------------------------- | ------- |
| `eof`       | a stream, or a directory           | `GUEofMsg`, the eof at the watch's `acklevel` |
| `member`    | a stream, or a directory           | `GUMemberMsg`, one per member of the stream |
| `ssim`      | a key address `/sys/cmd[<prefix>]` | `GUSsimMsg`, one per row |

A directory covers the streams directly in it, including those created later.
A session holds one watch per type, and one eof watch per `acklevel`.

`add` puts the path under the watch and makes the watch if it is absent.  The
gateway answers in this order:

1. For an eof or member watch, one `GUWatchMsg` for each stream that comes
   under the watch, with its `stream_id` and `path`.  Later reports name the
   stream by id alone.
2. The snapshot: one `GUEofMsg` per stream, one `GUMemberMsg` per member, or one
   `GUSsimMsg` per row (`seq` 0, `verb` insert).
3. One `GUWatchEndMsg` naming the path as the add named it.  It means the
   snapshot of that path is complete.
4. Reports as the facts change, at most the session's watch rate a second for
   each watch.

Every report carries the request id of the latest `add` of its watch.

- `GUEofMsg` reports the stream's `eof` at the live edge and `eof_level` at the
  watch's acklevel, the same pair for the partition, and `size_bytes`.  It
  goes out when `eof_level` moves.  `eof` minus `eof_level` is the commit lag.
  A sequenced producer confirms that its writes reached N nodes with an eof
  watch at acklevel N, without reading its own records back.
- `GUMemberMsg` carries the member's heartbeat row, `elected` on the member
  that the cluster picked for the stream, and `gone` once the row is deleted.
  Reports are combined per member and never dropped.
- `GUSsimMsg` carries the row as an ssim tuple, the `/sys/cmd` `seq` that last
  changed it, and the change's `verb`: `insert`, `replace` or `del`.  A change
  may carry only the attributes it set, so merge it into the row by key.  An
  ssim change may arrive before the snapshot's `GUWatchEndMsg`.

An eof or member add needs any permission on the path, which is the test a
listing applies, or `r` on `/sys/cap/member`.  An ssim add needs `r` at its key
address.  The shipped rules deny `r` on `/sys/cmd` itself, grant it at
`/sys/cmd[]`, and take it back at `/sys/cmd[x2db.token:]` and the other tables
that name principals and peers.  Each row is judged at its own key address as it
is served, and a row of the path table reaches only a session that sees the path
it names.

`del` takes a path out.  Each stream that no remaining path covers is echoed as
a `GUWatchMsg` with `gone` set.  Its reports stop.  `clear` ends the watch.
Neither has any other answer or needs a grant.  `UGEndRequestMsg`
naming the watch's request id ends it too, with an end of retcode 1.  The watch
ends with its connection.

Each refusal is a `GUErrorMsg` alone:

| Reason                  | When |
| ----------------------- | ---- |
| `Unauthorized`          | before login ("no session") |
| `Unsupported_operation` | an unknown type or verb, or `metric` |
| `Unsupported_operation` | an ssim path that is not a key address on `/sys/cmd`, or holds a range |
| `Unauthorized`          | an eof or member add without any permission on the path or `r` on `/sys/cap/member` |
| `Unauthorized`          | an ssim add without `r` at the key address |

`UGSetWatchRateMsg` sets `max_rate`, the most reports a second on each watch
after its snapshot, and the rate of the metric feed.  The default is 100.  A
rate of 0 keeps the rate in force.  It has no answer.  Send it before the first add.

### Metric subscription
<a href="#metric-subscription"></a>

A gateway serves the metrics of its own node.  To watch the whole cluster, open
one connection per node.

`UGSubscribeMetricRegxMsg` subscribes to the metrics whose names match
`metric_regx`.  Its `request_id` names the subscription.  A session holds one
subscription:

- With `add` clear the pattern replaces the set.  With `add` set it joins it.
- With `catalog` set only definitions flow, until `UGSubscribeMetricIdMsg` names
  the metrics to stream.
- An empty pattern with `add` clear ends the subscription, with no answer.

The reports carry the subscription's latest request id:

| Report              | Meaning |
| ------------------- | ------- |
| `GUDefMetricMsg`    | one metric's id, type, unit, source, name and label tuple, once |
| `GUUpdateMetricMsg` | up to 20 metrics' `vmin`, `vmax`, `vend`, `tend` and `n`, at the watch rate |
| `GUUndefMetricMsg`  | the id no longer names the metric; it comes before any definition that reuses it |

In an update, `vmin` and `vmax` bound the values since the metric's previous
update to this subscription, and `vend` is the latest value.  `tend` is the time
of the metric's last update.  `n` is the producer's running count of updates, so
the difference between two of its values counts the updates between them.

The gateway combines each metric's samples until a slow client takes them, so
`vmin` and `vmax` still bound every sample.

`UGSubscribeMetricIdMsg` names up to 100 metric ids.  With `add` set they
start streaming, each from its current value.  With `add` clear they stop.  An
id that the subscription does not hold is skipped.

`UGBoostMetricMsg` asks for up to 100 metrics to be sampled `mult` times faster.
The ask lapses after 6 seconds, so resend it every couple of seconds while you
need it.  A `mult` of 0 or 1 ends it.

None of the three messages answers success.  `UGEndRequestMsg` naming the
subscription ends it, with an end of retcode 1.  The subscription ends with its
connection.  Each refusal is a `GUErrorMsg` alone:

| Reason                  | When |
| ----------------------- | ---- |
| `Unauthorized`          | before login ("no session") |
| `Unauthorized`          | the session lacks `r` on `/sys/cap/metric` |
| `Unsupported_operation` | the gateway serves no metrics |
| `Unsupported_operation` | an id or boost message with no subscription, or more than 100 ids |

### Client metrics
<a href="#client-metrics"></a>

A process on a node publishes its metrics to the node's monitor over a ring.
A client has no ring, so it hands its metrics to its gateway, which publishes
them as metrics of its own.  They then reach the monitor's `metric` command,
the metric subscriptions, `/sys/metric` and the gateway's `/metrics` page, as
any gateway metric does.

The three messages are new in protocol 1.3.  `UGDefMetricMsg` defines a metric:
its `metric_index`, which the client picks, its type, unit, name and label
tuple.  The name is `<client>.<name>`, and the gateway keeps the metric as
`client.<principal>.<client>.<name>`, under the reserved head `client.` and the
session's principal, whose `.` reads `%2E` there.  No process, node or userproc
name begins `client.`, so a client metric can never name another owner's metric,
and no two principals make one name.  Readers that sum or alarm on a name suffix leave the
head out, and a caller sees the metrics of the head only with `r` on
`/sys/cap/metric`.  A non-empty label tuple gets `proc:client.<principal>.<client>`
as its first label, and loses any `proc` or `x2node` the client put in it, and any
key that names no `x2db.labelkey` row; the monitor adds `x2node`.  `UGPubMetricMsg`
sets the value of the metric its `metric_index` names, with the client's running
count of updates `n`.  `UGUndefMetricMsg` retires the metric.

- The monitor reads at most one sample a second of each metric, the latest
  value the client set, however fast the client sends.
- A session holds as many metrics as its `x2db.tblbound` row,
  `x2gw.FSession.ind_sessmetric_index`, allows, 1024 as shipped; a definition
  that replaces one of the session's own adds none.
- A session that logs in as another principal loses its metrics.
- A definition of a name that another session of the same principal holds
  takes the metric over, whatever verbs the token withholds beyond `w` on
  `/sys/cap/metric`, and the series goes on unbroken when the type, unit
  and label tuple are the same.  A client that reconnects defines its metrics
  again, and keeps their series.
- A metric ends four ways: `UGUndefMetricMsg`, a definition of its name by
  the same session again (which replaces it) or by another session of the
  principal (which takes it over), the end of its session, and the session's
  login as another principal.
- A pub or an undef that names no metric of the session is dropped.

A client library keeps the table and restates it on each login: the SDKs of C++, Go,
Java, Python, Rust and TypeScript each define, set and retire metrics (`MetricDef`,
`MetricSet`, `MetricSetN`, `MetricUndef`), send a definition under the request id
`2 * 2^40` plus its index, and tell a refusal under that id from an error of the app's
own, whether the metric is live or retired.  A process that ends after its
last metric waits for the settle, an end request under an id nothing holds, which the
gateway answers after every refusal of the messages before it.

Only a refused definition answers, with a `GUErrorMsg` under its `request_id`:

| Reason                  | When |
| ----------------------- | ---- |
| `Unauthorized`          | before login ("no session") |
| `Unauthorized`          | the session lacks `w` on `/sys/cap/metric` |
| `Unauthorized`          | another principal's session holds the name |
| `Bound_reached`         | the session holds as many metrics as its bound allows |
| `Unsupported_operation` | the gateway has no ring to its node's monitor |
| `Unsupported_operation` | the name has no `<client>.` part, or the index names another metric of the session |
| `Unsupported_operation` | the name is a metric of the gateway's own |
| `Message_too_large`     | the definition is longer than the ring to the monitor takes |

### End a request
<a href="#end-a-request"></a>

`UGEndRequestMsg` names a request id, and an optional `text`.  It ends a fetch
of the session with that id, or else a watch or the metric subscription with
that id.  The gateway answers one `GUEndRequestMsg`:

- retcode 1, with the client's text, when it ended something;
- retcode 0 when nothing with that id could be ended.

A client that wants to hear that the gateway has handled every metric message it sent
(x2write does at its end) ends a request id nothing holds: the answer, retcode 0, comes
behind every refusal of those messages, since the gateway handles a connection's messages in
order.

An open, a query, a seal or a command cannot be ended this way.  Each runs to
its own end.  The client then sees two ends for that id: the abort's 0, and then
the request's own.

### How each request ends
<a href="#how-each-request-ends"></a>

| Request                    | Ends with                              | On a refusal |
| -------------------------- | -------------------------------------- | ------------ |
| `UGConnectMsg`             | `GUConnectMsg`                         | `GUErrorMsg`, then a close |
| `UGAuthMsg`                | `GUAuthMsg`                            | `GUAuthMsg`, then a close |
| `UGOpenStreamMsg`          | end, retcode 0                         | `GUErrorMsg`, then the end |
| `UGCloseStreamMsg`         | `GUCloseStreamMsg` `userreq`           | never refused |
| `UGPubMsg`                 | `GUAckMsg`                             | `GUErrorMsg` or `GUAckMsg` |
| `Seqmsg`                   | nothing                                | `GUAckMsg` |
| `UGSyncMsg`                | `GUSyncMsg`                            | `GUErrorMsg` |
| `UGCutMsg`                 | end, retcode 0                         | `GUErrorMsg`, then the end |
| `UGFetchMsg`               | end, retcode 0; never, for a live tail | `GUErrorMsg` alone |
| `UGQueryKeyMsg`            | end, retcode 0                         | `GUErrorMsg`, then the end with the reason |
| `UGQueryRangeMsg`          | end, retcode 0                         | `GUErrorMsg`, then the end with the reason |
| `UGQueryIndexRecMsg`       | end, retcode 0 or 22                   | `GUErrorMsg`, then the end with the reason |
| `UGQueryIndexTimeMsg`      | end, retcode 0 or 22                   | `GUErrorMsg`, then the end with the reason |
| `UGCmdMsg`                 | end, retcode 0                         | the footer's `status` |
| `UGWatchMsg`               | end, retcode 1, on `UGEndRequestMsg`   | `GUErrorMsg` alone |
| `UGSubscribeMetricRegxMsg` | end, retcode 1, on `UGEndRequestMsg`   | `GUErrorMsg` alone |
| `UGEndRequestMsg`          | end, retcode 1 or 0                    | never refused |

`GUEndRequestMsg` carries the `request_id`, a `proc_id` that is always 0, the
`retcode` and a `text`.  Only a query's end puts a reason in `retcode`.  Read an
open's or a seal's outcome from its errors.

### Reasons
<a href="#reasons"></a>

`x2.Reason` is the code that `GUErrorMsg` and `GUAckMsg` carry.  The rows of
`x2db.reason` hold the text of each.

| Code | Reason                  | Carried on a native connection by |
| ---- | ----------------------- | --------------------------------- |
| 0    | `Success`               | `GUAckMsg` |
| 1    | `Bad_stream_name`       | open, seal |
| 2    | `Bad_stream_identifier` | publish, sequenced publish, sync, fetch, key query |
| 3    | `Unauthorized`          | open, seal, fetch, range and index queries, watch, metric |
| 4    | `Message_too_large`     | publish, sequenced publish, key query |
| 5    | `Bad_signature`         | connect |
| 6    | `Bad_filesystem`        | connect |
| 7    | `Unsupported_operation` | open, publish, fetch, queries, watch, metric |
| 8    | `Duplicate_seqno`       | never sent |
| 9    | `Future_seqno`          | sequenced publish |
| 10   | `Partition_closed`      | open, publish, sequenced publish, sync |
| 11   | `Stream_closed`         | publish, sync, open |
| 12   | `History_gone`          | open of a cut entry |
| 13   | `Stream_access_revoked` | publish, sync, fetch, key query |
| 14   | `Open_cap_reached`      | open |
| 15   | `Request_timeout`       | publish, sync, open, queries |
| 16   | `No_checkpoint`         | open of a cut entry |
| 17   | `Bad_message_shape`     | publish, sequenced publish, range and index queries |
| 18   | `Query_chunk_lost`      | key and range queries |
| 19   | `Position_taken`        | never sent to a native client |
| 20   | `Checkpoint_refused`    | seal |
| 21   | `Source_canceled`       | publish, sync, open, fetch |
| 22   | `Query_answer_short`    | the retcode of an index query's end |
| 23   | `Stream_held`           | open |
| 31   | `Query_table_full`      | key, range, index and time queries: every committer refused the query; ask again later |

### Caveats
<a href="#caveats"></a>

- A refused fetch, watch add or metric message gets a `GUErrorMsg` alone.  A
  refused open, query or seal gets the error and then an end.  Track each
  request by its kind.
- `GUCloseStreamMsg`, `GUSyncMsg` and `GUAckMsg` for a `Seqmsg` carry no request
  id.  Match them by stream id.  A `Seqmsg` refusal names the stream as it was
  sent, which is the write handle for a lane open.
- `Unauthorized` refuses a grant the session does not hold.
  `Stream_access_revoked` says the session holds no role on a stream that
  exists: one it never opened in that mode, or one it lost to a preemption or a
  close.
- The gateway ignores four fields: `UGCmdMsg.target_proc`,
  `UGFetchMsg.pref_proc_id`, `UGAuthMsg.status` and `UGPubMsg.from`.
