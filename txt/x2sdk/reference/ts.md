## TypeScript client reference
<a href="#typescript-client-reference"></a>

The TypeScript client lives in [ts/lib_x2cli](/ts/lib_x2cli/client.ts).  It runs
in Node and in a browser.  The tools and examples in `ts/x2cli` need Node 24 or
newer.  The client talks to a gateway over a WebSocket on the gateway's HTTP
port, or over plain TCP to the gateway's native port with a `tcp://` address
from Node.

The client is built in two layers, and the `Writer` and the `Reader` run beside
the app:

| Part             | File                                 | Stability |
| ---------------- | ------------------------------------ | --------- |
| x2cli library    | [x2cli.ts](/ts/lib_x2cli/x2cli.ts)   | internal |
| loop, the Client | [client.ts](/ts/lib_x2cli/client.ts) | stable |
| `Writer`         | [writer.ts](/ts/lib_x2cli/writer.ts) | unstable |
| `Reader`         | [reader.ts](/ts/lib_x2cli/reader.ts) | unstable |

- The x2cli library is the client's protocol logic.  It holds no socket, clock
  or timer, and it stays internal to the SDK.
- The `Client` runs the x2cli library on the JavaScript event loop.  It is the
  API an app builds on.
- The `Writer` keeps a producer's state for the app, and the `Reader` a
  reader's.  Each waits for answers on the app's behalf, and uses the
  `Client`'s public API alone.

For a walk-through, read
[A chat room in TypeScript](/txt/x2sdk/tutorials/chat-ts.md).  Its program is
[ts/x2cli/examples/chat.ts](/ts/x2cli/examples/chat.ts).

### The event loop
<a href="#the-event-loop"></a>

The `Client` runs on the JavaScript event loop, which
[How X2 clients are built](/txt/x2sdk/README.md#apps-on-x2) explains.  It hands
the x2cli library the gateway's bytes and its own timer's ticks, and hands each
event to the app's listeners before the loop takes another input.

The app registers its other inputs with Node or the browser, as any JavaScript
program does: a `readline` interface, a timer, a socket of its own.  Their
handlers make requests by calling the `Client`.  Work that must wait goes into
a promise or a callback, which reaches the loop later as an input.

### The Client
<a href="#the-client"></a>

A `Client` is the app's connection to a cluster.  Each request calls the x2cli
library and returns at once.  The answer to a request arrives later as an
event, which the app hears through `on()` or `next()`.

Events arrive from inside the socket or timer callback that caused them, or
from inside the request that caused them.  A listener may make requests.  The
outputs of such a request follow those of the input still being delivered.

The app names each open, fetch and acked publish by a request id.  The `Client`
makes these ids and returns them as `bigint`.  A stream is named by the `bigint`
stream id that its `"opened"` event carries.

#### Constructing and starting
<a href="#constructing-and-starting"></a>

`new Client(opts, dialer?)` makes a client from a `ClientOptions`.  It throws
when `gw` names no gateway.  The optional `dialer` replaces the transports, for
a test.  `start()` starts the clock and the first dial.  The login answers with
`"authok"`.

| Option      | Type                 | Default         | Meaning |
| ----------- | -------------------- | --------------- | ------- |
| `gw`        | `string \| string[]` | required        | the gateways |
| `token`     | `string`             | none            | bearer token `<id>.<secret>` |
| `hb`        | `boolean`            | `true`          | ask for heartbeats |
| `hbtimeout` | `number`             | `0`             | idle drop to ask the gateway for, in s |
| `maxRetry`  | `number`             | never gives up  | passes over the gateways per outage |
| `backoff`   | `number`             | `1000`          | least ms between two dials of one gateway |
| `timeout`   | `number`             | `10000`         | ms a dial has to answer; 0 waits for ever |
| `pubcredit` | `boolean`            | `false`         | ask for pubcredit |
| `fsid`      | `string`             | first one named | filesystem id the cluster must name |
| `tick`      | `number`             | `100`           | the clock's tick, in ms |
| `WebSocket` | `WebSocketCtor`      | the global one  | the WebSocket class to dial with |

- `gw` takes `ws://`, `wss://` or `tcp://host:port` addresses, or a bare
  `host:port` for a WebSocket at `/.well-known/x2`.  A string may hold a
  comma-separated list.  The client dials the list in turn from a random entry.
- `token` left out logs in with no credentials.
- `hb` makes the x2cli library send a heartbeat once a second and drop a connection silent
  for the deadline the gateway granted in its connect answer, 10 seconds by default.  A
  `hbtimeout` of 0 keeps the gateway's idle drop.
- `maxRetry` of 0 dials each gateway once per outage before the client ends.
- `pubcredit` makes the x2cli library refuse a publish that does not fit the
  credit.
- `fsid` takes 32 hex digits or the dashed uuid form.
- `WebSocket` takes a browser's class or the `ws` package's.  Its surface is
  `WebSocketLike`.  Node has a global `WebSocket` from version 22.

The run ends when the x2cli library ends, with the `"ended"` event.  The app
ends it on purpose with `leave()`, and `"ended"` then carries `Success`.  To end
the run with an error of its own, the app reports the error and calls
`leave()`, or exits the process.

#### Requests
<a href="#requests"></a>

Every request returns at once.  When the x2cli library refuses a request, the
call returns the refusal, a `Refusal`, and no event tells of it.  A request
that makes a request id returns that id as a `bigint`, or the `Refusal`.  Any
other request returns the `Refusal`, or `undefined` when the library took it.

| Method                                                     | What it does                                         | Answered by |
| ---------------------------------------------------------- | ---------------------------------------------------- | ----------- |
| `start()`                                                  | start the client                                     | `"authok"`, `"unreachable"` |
| `open(name, {mode, replica})`                              | open every stream that `name` selects                | `"opened"` each, then `"openend"` |
| `closeOpen(open)`                                          | end an open and let go of its streams                | no event |
| `read(sid, beg, end, flags?)`                              | fetch positions [`beg`, `end`) of `sid`              | `"records"`, `"fetchend"` |
| `abort(fetch, text?)`                                      | end a fetch                                          | `"fetchend"` |
| `publish(sid, seq, records)`                               | publish records from seqno `seq`                     | no event |
| `publishAck(sid, records)`                                 | publish records with an ack                          | `"acked"` or `"rejected"` |
| `sync(sid)`                                                | ask where the writer's stream ends                   | `"syncend"` |
| `close(sid)`                                               | close a stream                                       | `"closed"` |
| `send(frame)`                                              | send an x2 message as it is                          | `"gwmsg"`, `"gwerror"` |
| `pause(paused)`                                            | hold or release the gateway's input                  | no event |
| `holdInput(owner, held)`                                   | hold or release the input for `owner`                | no event |
| `beginWait()`                                              | note that a helper waits for an answer               | returns the call that ends it |
| `appmsgRegister(text)`                                     | register a layout of one of the app's messages       | `"appmsg"` |
| `metricDef(name, type, unit, label)`                       | define a client metric, restated on each login       | `"gwerror"` under its `requestId` |
| `metricSet(m, v)`, `metricSetN(m, v, n)`, `metricUndef(m)` | set or retire a metric                               | no event |
| `metricSettleAsk()`, `metricSettled()`                     | ask to hear the gateway handled every metric message | `"gwmsg"` |
| `leave()`                                                  | end the client                                       | `"ended"` |
| `queued()`                                                 | bytes the transport holds unsent                     | returns a `number` |
| `waitUnsent(below)`                                        | wait until at most `below` bytes are unsent          | a `Promise<boolean>` |
| `on(listener, helper?)`                                    | call `listener` with every event                     | returns the call that stops it |
| `next(pred, timeout?)`                                     | wait for the next event that `pred` accepts          | a `Promise<ClientEvent>` |

- `open` returns the open's request id.  `mode` is `"lane"` (the default),
  `"append"` or `"read"`.  `replica` defaults to the x2cli library's `"A"`.  The
  library opens each stream again after a lost connection, and `"opened"` comes
  again.
- `read` takes a stream, partition or lane id that `"opened"` gave, and returns
  the fetch's request id.  An `end` of `TAIL`, 2^64-1, follows the live tail.
  Each position arrives once, and `"gap"` reports positions that hold no
  record for the reader: retention freed them, or the reader may not read
  their keys.  The x2cli library carries the fetch across a lost connection from
  the position the app has had.  `flags` is an `x2.FetchFlags`.
- `publish` takes one record frame, an array of them, or frames back to back
  in one buffer.  Record i goes at seqno `seq` + i.  When pubcredit stops a
  publish part way, the refusal has why `no_room` and names the first record
  not sent in `seq`.  `"pubroom"` then says when to publish from there.  A
  publish whose first record lies past the write role's next position is
  refused whole with why `past_next`, and the producer publishes from the eof
  of the reopen's `"opened"`.
- `publishAck` returns the request id that `"acked"` and `"rejected"` carry.
  The gateway numbers the records.  The answer dies with a lost connection.
- `sync` is carried across a lost connection.  Every sync the x2cli library
  takes ends once, with `"syncend"`.
- `close` is answered once the stream's publishes are sequenced.
- `appmsgRegister`: the text is the canonical text of a layout, which must
  already be on `/sys/schema`.  The client asks the cluster for the layout's
  type number, and asks again after a lost connection.  Then it sends each
  message of the layout under the cluster's number, and hands the app each
  record under the app's own.  Publish a message of the layout once its
  `"appmsg"` came, since a publish before is refused.
  `appmsgClusterType(msg)` returns the cluster's number of a message.
- `send` carries a query, a command, a watch, the watch rate or in-order
  delivery.  The app sends again on every `"authok"` what belongs to the
  session.
- `pause(true)` stops reading a TCP connection or a `ws` WebSocket.  A
  browser's WebSocket keeps reading, and the `Client` holds what arrives in
  memory until the pause ends.
- `holdInput` is the hold of a read whose queue is full, as the `Reader`
  takes it.  The input stays held while the app's pause or any owner's hold
  lasts.
- `beginWait` is for a helper, such as the `Writer`, that waits for a sync's
  answer or a publish's room.  While any such wait lasts, the holds of
  `holdInput` hold no input back, since the answer may be behind a full read's
  records.
- `waitUnsent` settles with `true` once the bound is reached, or with `false`
  when the link drops first.  A producer that waits for it after each publish
  bounds its send buffer to `below` plus one publish.
- `on` with `helper` set adds a helper's listener, as the `Writer` and the
  `Reader` add theirs.  A helper's listener hears each event before every
  listener of the app, so the helper's state is current when the app calls it
  from its own listener.  Within each group the listeners hear an event in the
  order they were added.

The `sink` property is an `X2SendSink` that sends each message with `send()`.
Hand it to the encoders in [index.ts](/ts/lib_x2cli/index.ts), such as
`WsSendCmd`, `WsSendWatch` and `WsSendQueryRange`, to send a command, a watch or
a query.  Their request ids come from the same generator as the `Client`'s, so
none collide.

#### Refusals
<a href="#refusals"></a>

A `Refusal` is the generated `x2.Refusal`, which holds `why` and `seq`.  `seq`
names the first record of a publish that did not go out, and is 0 for every
other request.  `why` is a value of `x2.Refusal_why_Enum` in the generated x2
codec, and `x2.Refusal_why_Enum[why]` is its name:

| `why`         | Cause |
| ------------- | ----- |
| `not_running` | before `start()`, or after `"ended"` |
| `not_open`    | the request needs a connection or an open writer |
| `unknown`     | the request names no held stream, open or fetch |
| `no_room`     | pubcredit |
| `in_use`      | the id, the fetch's stream, or the sync or close is taken |
| `reserved`    | the id or the message belongs to the x2cli library |
| `read_only`   | a publish or a sync without a write role |
| `past_next`   | a publish past the write role's next position |
| `unsettled`   | a publish of a message whose layout has no type number yet |

#### Events
<a href="#events"></a>

A `ClientEvent` is a union keyed by `kind`.  A listener is a `ClientListener`.
`rid` is the request id that the event answers, or `null` when it answers none.
`sid` is a stream id, or `null` when the event names no stream.

| Kind             | When it arrives                               | What it carries |
| ---------------- | --------------------------------------------- | --------------- |
| `"authok"`       | at every login                                | `user`, `clustername`, `acklevel`, `hbtimeout`, `addr` |
| `"opened"`       | per stream an open selects                    | `rid`, `sid`, `eof`, `beg`, `partBeg`, `single`, `reopen`, `write`, `name` |
| `"openend"`      | after an open's last answer                   | `rid`, `retcode`, `text` |
| `"records"`      | per record a fetch delivers                   | `rid`, `skip`, `records`, `carriers`, `txn` |
| `"fetchend"`     | when a fetch ends                             | `rid`, `retcode`, `text` |
| `"gap"`          | fetch positions with no record for its reader | `rid`, `sid`, `beg`, `end` |
| `"syncend"`      | a sync ended                                  | `sid`, `eof`, `why`, `reason`, `text` |
| `"writeend"`     | the gateway ended a write role                | `rid`, `sid`, `why`, `closereason`, `reason`, `text` |
| `"closed"`       | the app's close, or a preempt                 | `sid`, `reason` |
| `"acked"`        | the gateway took a `publishAck`               | `rid`, `sid`, `beg`, `end` |
| `"rejected"`     | the gateway refused a publish                 | `rid`, `sid`, `beg`, `reason` |
| `"pubroom"`      | a stopped publish may go on                   | `sid` |
| `"appmsg"`       | a layout got its number or a refusal, once    | `sid`, `localType`, `clusterType`, `error` |
| `"gwerror"`      | the gateway refused something                 | `rid`, `sid`, `reason`, `text` |
| `"gwmsg"`        | a message the library passes on               | `msg` |
| `"disconnected"` | a connection that was up ended                | `addr`, `error` |
| `"unreachable"`  | all gateways failed before login              | `why`, `error` |
| `"ended"`        | the client ended for good                     | `reason`, `addr`, `error`, `dial` |

- `"authok"` comes at the first login and at each one after a lost connection.
- `"opened"` comes again when the x2cli library reopens a stream.  `eof` is the
  seqno a producer publishes from.  `beg`, `partBeg` and `single` are the
  gateway's, for a reader.  `reopen` says the open held the stream before this
  answer.  `write` says the answer is of the write role, an answer to a lane or
  append open.  The library tells a reopen of a role under the first open that
  holds it, so a write reopen of a stream that several opens write comes under
  one of them.
- `"records"`: the first `skip` messages of the record reached the app before.
  `records` holds the payload frame of each remaining message, and `carriers`
  holds its `Carrier`.  `txn` is the whole record as the gateway sent it.
- `"syncend"`: `why` is a value of `x2.UASyncEndMsg_why_Enum`.  It is
  `answered` with the stream's `eof`, or `refused`, `role_ended` or
  `x2cli_ended`.  `reason` and `text` are the gateway's, when it gave them.
- `"writeend"`: the write role of open `rid` ended without the app asking.
  `why` is a value of `x2.UAWriteEndMsg_why_Enum`: `closed`, a gateway close
  for `closereason`, or `refused`, a refused write reopen with `reason` and
  `text`.
- `"closed"`: `reason` is `userreq`, the answer to the app's close, or
  `preempted`.  Any other gateway close of a write role arrives as
  `"writeend"`.
- `"acked"`: `beg` and `end` are the positions the records took.
- `"rejected"`: `beg` is the refused seqno of a `publish`, and 0 for a
  `publishAck`.
- `"gwerror"`: a refused open, stream or fetch arrives under its request id,
  and so does a refused read reopen.  A refused write reopen arrives as
  `"writeend"`.
- `"gwmsg"`: the answer to `send()`, such as the end of a query, a command or
  a watch.
- `"unreachable"`: `why` is a value of `x2.UAUnreachableMsg_why_Enum`:
  `dial`, `timeout` or `lost`.  `error` is the transport's text, when it gave
  one.  The client goes on dialing.
- `"ended"`: `reason` is the x2 `Reason` that the client ended for, one of
  the values below.  The client stops its clock and drops the connection.
- `addr`, `error` and `dial` are the `Client`'s, outside the x2cli contract.
  `addr` is the gateway that the `Client` dialed, as `gw` names it.  `error`
  is the socket's error: the errno's text for a TCP socket, the timeout of a
  dial past `timeout`, and empty when the gateway closed the connection or the
  `Client` hung it up.  On `"ended"` they describe the last dial or connection
  that ended, and `dial` says it was a dial that never came up.

A `Carrier` describes one delivered message.  It holds `stream`, the stream
with the lane taken off, and `part_seq`, `stream_seq` and `lane_seq`, the
message's position on each axis.  An absent position is all ones.
`event_time_ns` is the message's event time: the one its `x2.EventTimeMsg`
carries, which a Kafka producer stamps on a CreateTime topic, else the record's
publish time.  `seq_time_ns` is the time the
cluster gave the record its position.  `src` and `epoch` name the node and the
epoch that placed the record.

The `"ended"` reason is a value of `ReasonEnum` in the generated x2 codec, the
code that the gateway gives for the same fault:

| `"ended"` reason      | Cause |
| --------------------- | ----- |
| `Success`             | the app called `leave()` |
| `Unauthorized`        | the login was refused |
| `Bad_signature`       | the gateway refuses this client's protocol version or signature |
| `Bad_filesystem`      | the cluster named another filesystem |
| `Gateway_unreachable` | the retry budget is spent |
| `Protocol_error`      | the gateway broke the protocol |

The generated enums name the values that `"syncend"` and `"writeend"` carry,
and each enum maps a value to its name:

| `x2.UASyncEndMsg_why_Enum` | Cause |
| -------------------------- | ----- |
| `answered`                 | the gateway answered, and `eof` is the stream's eof |
| `refused`                  | the gateway refused the sync |
| `role_ended`               | the write role ended |
| `x2cli_ended`              | the client ended |

| `x2.UAWriteEndMsg_why_Enum` | Cause |
| --------------------------- | ----- |
| `closed`                    | the gateway closed the write role |
| `refused`                   | the gateway refused the write reopen |

#### Record functions
<a href="#record-functions"></a>

| Export                | What it does |
| --------------------- | ------------ |
| `MessagesOf(ev, sid)` | the messages of a `"records"` event, as `Message[]` |
| `RawText(record)`     | the text of an x2 `RawMsg` record frame, or `null` |
| `RawRecord(text)`     | the record frame of `text` as an x2 `RawMsg` |
| `SplitRecords(bytes)` | the record frames packed back to back in `bytes` |

- `MessagesOf` takes the fetch's stream, partition or lane id as `sid`.  Each
  `Message` holds `payload`, `carrier` and `pos`, the message's position on
  the axis that `sid` reads.
- `RawText` and `RawRecord` serve a producer and a reader of plain text lines.

`client.ts` also exports the types its API names: `ClientOptions`,
`WebSocketCtor`, `WebSocketLike`, `Carrier`, `ClientEvent`, `ClientListener`,
`Message` and `Refusal`.  `Conn`, `ConnSink` and `Dialer` describe a transport,
for a test that passes its own dialer.  `CONTRACT` is the revision of the x2cli
contract that the x2cli library keeps, and `TAIL` is the end of a read that
follows the live tail.

[index.ts](/ts/lib_x2cli/index.ts) holds the x2 wire encoders that `sink`
feeds, and `FetchHdronly()`, the `x2.FetchFlags` for a read of headers only.
[lib_x2prot.ts](/ts/lib_x2cli/lib_x2prot.ts), the port of lib_x2prot, splits the
stream address that `x2read` takes with `SplitKeyAddr`, and parses its position
range with `Msgrange_ParseStr` and `Msgrange_Resolve`.

### The Writer and the Reader
<a href="#the-writer-and-the-reader"></a>

The `Writer` in [writer.ts](/ts/lib_x2cli/writer.ts) and the `Reader` in
[reader.ts](/ts/lib_x2cli/reader.ts) run inside the event loop beside the app.
They may change between releases.  The `Client` is the stable API.  Each keeps
its state in fields that only its listeners and its calls change, and its
listeners hear each event before the app's.  They use the `Client`'s public API
alone, as an app's own helpers would.

| Export in writer.ts               | What it does |
| --------------------------------- | ------------ |
| `openWriter(client, name, mode?)` | open a stream for writing, settle with its `Writer` |
| `Writer`                          | publish and sync one stream from the seqno it keeps |
| `RefusedError`                    | the x2cli library refused a request |
| `ClosedError`                     | the stream closed while the call waited |
| `ReopenedError`                   | the writer's stream opened again after a lost connection |
| `SyncEndError`                    | the sync ended unanswered |

| Export in reader.ts                                 | What it does |
| --------------------------------------------------- | ------------ |
| `readStream(client, name, range, flags?, refused?)` | open for read and fetch a range of each stream |
| `ReadRange`                                         | picks a fetch's range from an `"opened"` |
| `StreamRead`                                        | what `readStream` returns |
| `Reader`                                            | read one stream with a bounded queue |
| `READ_QUEUE`                                        | the bytes a `Reader` holds before it holds the input |

- `openWriter` returns a `Promise<Writer>`, which settles once the gateway
  answers the open.  `mode` is `"lane"`, the default, or `"append"`.  The
  `Writer` writes the first stream that `name` selects.  `openWriter` rejects
  with `RefusedError` when the x2cli library refuses the open.  It rejects with
  an `Error` when the gateway refuses the open, when no stream matches `name`,
  or when the client ends first.
- A `Writer` holds `open`, the open's request id, and `sid` and `name`, the
  stream's.  Its `next` is the seqno that the next record goes at.  `next`
  starts at the eof of the open and moves past each record that `publish`
  sends.  `close()` ends the open.
- `publish(records)` returns a `Promise<void>`, which settles once every record
  went to the transport.  When pubcredit stops a publish part way, it waits for
  `"pubroom"` and publishes again from the first record not sent.  When the
  x2cli library refuses the publish because the writer is not open, as after a
  lost connection, it waits for the reopen.
- `sync()` returns a `Promise<bigint>`, the stream's eof once every record sent
  before is sequenced.  The x2cli library carries the sync across a lost
  connection and ends it with one `"syncend"`.
- After a lost connection the x2cli library reopens the writer's stream.  The
  next `publish` or `sync` then rejects with `ReopenedError`, whether or not the
  eof moved, and `next` is the eof of the reopen.  Several reopens before that
  call make one rejection, with the eof of the last.  A `publish` that waits
  when the reopen comes rejects with it and sends no more records.  A `sync`
  that is out rejects with it once the sync ends, since its answer covers only
  the records that reached the gateway before the connection was lost.
- The `Writer` hears the reopen's `"opened"` before the app's listeners do.  A
  listener of the app that publishes through the `Writer` on that event
  therefore gets `ReopenedError`, and its next publish goes at the reopen's eof.
- An append writer's eof is its own, so its producer publishes again what it
  holds past the eof.  A lane writer's eof counts every writer of the stream.
  Its producer publishes on from the eof, and has no way to confirm that the
  stream holds every record it sent.
- `publish` rejects with `RefusedError` on any other refusal, with
  `ClosedError` on `"closed"` or `"writeend"` while it waits, and with an
  `Error` when the client ends while it waits.  `sync` rejects with
  `RefusedError` when the x2cli library refuses the sync, and with
  `SyncEndError` when the sync ends unanswered.
- `readStream` fetches each stream once, over the range that `range` returns
  for it.  The records arrive as the `Client`'s `"records"` events under the
  fetches' request ids.  After a lost connection the x2cli library carries each
  fetch on, and the repeated `"opened"` starts no new fetch.  `refused` hears
  each refusal: of the open, with a `null` stream id, or of a stream's fetch,
  with that stream's id.
- `StreamRead` holds `open`, the open's request id, and `fetches`, a `Map` from
  stream id to fetch request id.  Its `stop()` aborts the fetches and ends the
  open.  A refused open leaves `open` at -1.
- `Reader(client, name, range)` reads the first stream that `name` selects,
  over the range that `range` returns, an end of 2^64-1 following the tail.
  Its `next()` returns the next `Message`, or `null` once the read ended and
  every message was taken.  A read that ended short throws its error once its
  messages are taken.  A refused open or fetch throws `RefusedError`.  `stop()`
  ends the read.
- Once `READ_QUEUE` bytes, 4 MiB, wait untaken, a `Reader` holds the `Client`'s
  input until the app takes them, and the other reads of the `Client` wait
  with it.  While `openWriter` or a call of a `Writer` waits, no read holds the
  input.
- `RefusedError` holds `why`, an `x2.Refusal_why_Enum` value, and `seq`.  The
  `Reader` throws it too.
- `ClosedError` holds `reason`, the close's x2 `Closereason`.
- `ReopenedError` holds `eof`, the eof that the reopen answered.
- `SyncEndError` is a `RefusedError`.  Its `why` is the `"syncend"` event's
  `x2.UASyncEndMsg_why_Enum` value, and `reason` is the gateway's reason.

### Creating streams and editing ACLs
<a href="#creating-streams-and-editing-acls"></a>

The `Admin` in [admin.ts](/ts/lib_x2cli/admin.ts) creates path entries and
edits their ACLs from the app.  It runs inside the event loop as the `Writer`
does, and its listener hears each event before the app's.  Each call sends one
command under a request id of its own, and returns a promise that settles when
the gateway ends the command.

| Export in admin.ts             | What it does |
| ------------------------------ | ------------ |
| `new Admin(client)`            | listen to `client` until `close()` |
| `createStream(path)`           | create the stream `path` |
| `createDir(path)`              | create the directory `path` |
| `createPart(path, npart)`      | create the directory `path` with `npart` partition streams |
| `createIndex(addr, ...fields)` | declare the index `addr`, `<stream>:<index>`, over each field |
| `aclAdd(path, user, perm)`     | set the rule of `user` on `path` to `perm`, such as `+rw` |
| `aclDel(path, user)`           | remove the rule of `user` from `path` |
| `close()`                      | stop listening, and reject every command in flight |
| `AdminError`                   | the cluster refused a command |
| `AdminLostError`               | the connection was lost before a command ended |

- A call rejects with a `RefusedError` when the client refuses the send.
  `createPart` rejects with a `RangeError`, and sends nothing, when `npart` is
  not an integer in 0..4294967295.
- An `AdminError` holds the command `line`, its `status` and the cluster's
  `text`.
- A lost connection rejects every command in flight with an `AdminLostError`.
  The command may have run.  Send it again after the next `"authok"`.
- A create of an entry that exists succeeds and leaves the entry as it is, so
  an app that may create creates its streams each time it starts.  A token
  that only reads is refused even when the entry exists, so a reader leaves the
  create out.
- A `%` in the path of `aclAdd` or `aclDel` names every entry that the pattern
  matches.

```typescript
const admin = new Admin(client);
client.on((ev) => {
  if (ev.kind === 'authok') {
    admin.createStream('/public/orders').then(openOrders, fail);
  }
});
```

### Storing layouts and reading their fields
<a href="#storing-layouts-and-reading-their-fields"></a>

An app that defines its own openacr messages stores each message's layout on
`/sys/schema` and registers it, so the cluster gives the layout a type number
of its own.  The TypeScript codec exports each message's canonical layout text
as `<Ctype>_Openacr`, such as `ams.SampMengNewOrderReqMsg_Openacr`.
`new LayoutStore(...texts)` from [layout.ts](/ts/lib_x2cli/layout.ts) makes a
store that publishes each layout once the first login opens `/sys/schema`,
waits for the commit, and registers the layouts.  Each layout then reaches the
app as `"appmsg"`.  The store waits for the commit with a fetch of its last
record at the cluster's acklevel.
Writing `/sys/schema` takes an operator's grant.  When the gateway refuses the
store's open, the store registers the layouts that an operator stored, without
publishing, and the app hears no refusal of the open.
`new Schema()` from [schema.ts](/ts/lib_x2cli/schema.ts)
loads from `/sys/schema` the layout of each app message that a read meets.  It
holds back a record until the layout it needs arrives.  Hand both every event,
the store first, and act on the events they return:

```typescript
client.on((ev) => {
  for (const e1 of layout.handle(client, ev)) {
    for (const e2 of schema.handle(client, e1)) {
      take(e2);
    }
  }
});
```

`schema.field(client, msg, path, FieldkindEnum.any)` returns a
`lib_x2cli.Fieldval` of the field at `path` of the message bytes `msg`: the
value with its kind, or the reason it is absent.  `FieldvalText` prints it as
tsx2read `-field` does.  A path that starts with `@` reads a wrapper's own
attribute, `@key` of a keyed message or `@<name>` of a header.  A field of a
JSON or Avro body reads as unparsed.
[ts/x2cli/examples/appmsg.ts](/ts/x2cli/examples/appmsg.ts) stores the layout
of an order, declares an index over its user field with `createIndex`, and
publishes and reads the orders.
