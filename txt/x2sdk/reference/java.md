## Java client reference
<a href="#java-client-reference"></a>

The Java client lives in `java/x2`, as package `x2` and the package `x2.x2cli`
under it.  It runs on Java 17 and newer, and it needs only the JDK.  Compile
its sources together with the generated codecs and your app:

```
javac --release 17 -d build/java java/gen/*.java java/x2/x2cli/*.java java/x2/*.java <app sources>
```

| layer             | package    | what it does |
| ----------------- | ---------- | ------------ |
| the x2cli library | `x2.x2cli` | decides what the client sends and how it reads each answer |
| the loop          | `x2`       | runs the library and the app on one thread |

[How X2 clients are built](/txt/x2sdk/README.md#apps-on-x2) explains the two
layers and the event loop.  For a walk-through, read
[A chat room in Java](/txt/x2sdk/tutorials/chat-java.md), which explains the
example [java/examples/Chat.java](/java/examples/Chat.java).  The open modes,
the fetch flags and the close reasons come from the generated codec class
`gen.x2` ([/java/gen/x2.java](/java/gen/x2.java)).

### Running the loop
<a href="#running-the-loop"></a>

`Loop.run(opts, handler, inputs...)` runs the client on the calling thread
([/java/x2/Loop.java](/java/x2/Loop.java)).  It starts the x2cli library, which
dials the first gateway, and returns when the library ends.

```java
long[] sid = {-1};
Loop.run(new Options("127.0.0.1:12001"), (c, ev) -> {
    if (ev instanceof Event.AuthOk && sid[0] == -1) {
        c.open(1, "/public/demo", x2.Openmode.read, 'A');
    } else if (ev instanceof Event.Opened o && sid[0] == -1) {
        sid[0] = o.sid();
        c.fetch(2, o.sid(), 0, o.eof(), 1);
    } else if (ev instanceof Event.Records r) {
        for (Message m : r.messages(sid[0])) {
            System.out.println(new String(m.data(), StandardCharsets.UTF_8));
        }
    } else if (ev instanceof Event.FetchEnd) {
        c.leave();
    }
});
```

- The handler, a `Handler`, takes each event as `event(client, ev)`, in the
  order the library made the events.  The loop takes no other input until the
  handler returns.
- The app makes its requests through the `Client` it is handed.  Each request
  returns at once, and the events that answer it come after the handler or
  input function returns.
- A handler never blocks.  Work that waits runs on another thread and reaches
  the loop through an input.
- The loop takes no input while it holds more than `Options.sendQueue` bytes
  that the connection has not taken yet.

`run` returns when the app left with `Client.leave`.  It throws the exception
that the app passed to `Client.fail`, and an exception that a handler or an
input function threw.  An x2cli library that ended for any other reason makes
it throw an `X2Exception` ([Errors](#errors)).

### Requests
<a href="#requests"></a>

`Client` carries the app's requests to the x2cli library
([/java/x2/Client.java](/java/x2/Client.java)).  Its calls are valid only on
the loop's thread, inside a handler or an input function, and a call from
another thread throws `IllegalStateException`.

| request                                                    | what it does                                          | answered by |
| ---------------------------------------------------------- | ----------------------------------------------------- | ----------- |
| `open(id, name, mode, replica)`                            | opens every stream `name` selects                     | `Opened` per stream, then `OpenEnd` |
| `closeOpen(id)`                                            | ends the open `id`                                    | `Closed` per stream it alone held |
| `fetch(id, sid, beg, end, flags)`                          | reads the positions `[beg, end)`                      | `Records`, `Gap`, then `FetchEnd` |
| `fetchAbort(id, text)`                                     | ends the fetch `id`                                   | `FetchEnd` |
| `publish(sid, seq, records...)`                            | publishes records from `seq` on                       | `Rejected` on a refused record |
| `publishAck(id, sid, messages...)`                         | publishes messages with an ack                        | `Acked` or `Rejected` |
| `sync(sid)`                                                | asks where the stream ends                            | `SyncEnd` |
| `closeStream(sid)`                                         | closes one stream                                     | `Closed` |
| `send(frame)`                                              | sends an x2 message as it is                          | `GwMsg` or `GwError` |
| `readPause(paused)`                                        | holds or releases the gateway input                   | none |
| `appmsgRegister(text)`                                     | registers a layout of an app message                  | `Appmsg` |
| `metricDef(name, type, unit, label)`                       | defines a client metric, restated on each login       | `GwError` under its requestId |
| `metricSet(m, v)`, `metricSetN(m, v, n)`, `metricUndef(m)` | sets or retires a metric                              | none |
| `metricSettleAsk()`, `metricSettledQ()`                    | asks to hear the gateway handled every metric message | `GwMsg` |
| `leave()`                                                  | ends the run                                          | `Disconnected`, `Ended` |

- The app picks the request id of each open, fetch and publish with an ack: a
  `long` below 2^40 (`x2.x2cli.X2cli.CLI_ID_BASE`), which the client puts under
  `Options.procId`.
  `newId()` hands out fresh ones, and `requestId(id)` returns the
  `gen.x2.RequestId` for a message the app sends with `send`.
- `open` takes a `gen.x2.Openmode` value (`read`, `lane`, `append`, `held`)
  and a replica tag such as `'A'`.  The app opens each stream once.  After a
  lost connection the library opens each held stream again, and `Opened`
  arrives again with `reopen` set.
- `fetch` reads a stream, partition or lane id that `Opened` gave.  An `end`
  of `Client.TAIL` follows the live tail, and `flags` is the `.value` of a
  `gen.x2.FetchFlags`.  A fetch goes on from where it got to after a lost
  connection.
- `fetchAbort` of an id that names no fetch ends a watch the app sent with
  `send`.
- `publish` takes whole amc frames, such as `Client.raw(data)` makes, and puts
  record k at `seq+k`.  The producer publishes from the eof of each `Opened`.
- `sync` and `closeStream` answer once the stream's earlier records are
  sequenced.  The library carries a sync across a lost connection, and every
  sync it takes ends once, with `SyncEnd`.
- `readPause(true)` stops the loop reading the connection until
  `readPause(false)`.
- `appmsgRegister`: the text is the canonical text of a layout, which must
  already be on `/sys/schema`.  The client asks the cluster for the layout's
  type number, and asks again after a lost connection.  Then it sends each
  message of the layout under the cluster's number, and hands the app each
  record under the app's own.  Publish a message of the layout once its
  `Appmsg` came, since a publish before is refused.
  `appmsgClusterType(msg)` returns the cluster's number of a message.

| call        | what it does |
| ----------- | ------------ |
| `fail(err)` | leaves, and makes `Loop.run` throw `err` once the library has ended |
| `newId()`   | returns a fresh request id, counting from 1 |

#### Refusals
<a href="#refusals"></a>

A request that the x2cli library takes returns null.  One that it refuses
returns a `gen.x2.Refusal`, the struct that the schema generates, and nothing
of the request goes out ([/java/gen/x2.java](/java/gen/x2.java)).  Its field
`why` names the reason, one of the constants below, and
`x2.Refusal.why_print(why)` spells it.  `seq` is the first record of a publish
that did not go out, and the records ahead of it went out.

| `why`             | meaning |
| ----------------- | ------- |
| `why_not_running` | after `Ended` |
| `why_not_open`    | the request needs a logged-in connection or an open writer; the next `Opened` reopens it |
| `why_unknown`     | the request names no held stream, open or fetch, or a frame that does not decode |
| `why_no_room`     | pubcredit is full: wait for `PubRoom`, then publish from `seq` |
| `why_in_use`      | the id, the fetch's stream, or the stream's sync or close is taken |
| `why_reserved`    | the id or the message belongs to the library |
| `why_read_only`   | a publish or a sync where the library holds no write role |
| `why_past_next`   | a publish past the write role's next position |
| `why_unsettled`   | a publish of a message whose layout has no type number yet |

### Inputs
<a href="#inputs"></a>

An `Input` is a source of the app's work beside the gateway's events
([/java/x2/Input.java](/java/x2/Input.java)).  The app passes its inputs to
`Loop.run`, and the loop hands each item to the input's function on its own
thread.

| input                           | what it hands the app |
| ------------------------------- | --------------------- |
| `Input.lines(in, line, end)`    | each line of `in` as a `String`, then its end |
| `Input.rawLines(in, line, end)` | each line of `in` as its bytes, then its end |
| `Input.queue(fn)`               | each item another thread puts with `put`, in order |

- A line ends at a newline, which it leaves out, and keeps every other byte.  A
  last line with no newline is a line too.  The end function takes the read
  error that ended the reader, or null at its end of file.
- A lines input reads its stream on a thread of its own, and a queue's `put`
  may be called from any thread and returns at once.  Neither thread touches
  the app's state.
- `pause(true)` holds an input: the loop takes none of its items until
  `pause(false)`.  A producer holds its lines while pubcredit holds its
  publishes back.

### Events
<a href="#events"></a>

`Event` is a sealed interface, and every event is one of its records
([/java/x2/Event.java](/java/x2/Event.java)).  Test an event with `instanceof`,
as in `ev instanceof Event.Opened o`.

| event          | when it arrives                                                | what it carries |
| -------------- | -------------------------------------------------------------- | --------------- |
| `AuthOk`       | a connection logged in, first and after each loss              | `user`, `clustername`, `acklevel`, `hbtimeout`, `addr` |
| `Opened`       | an open opened one stream                                      | `rid`, `sid`, `eof`, `beg`, `partBeg`, `single`, `reopen`, `write`, `name` |
| `OpenEnd`      | an open ended                                                  | `rid`, `retcode`, `text` |
| `Records`      | a fetch took one record                                        | `rid`, `skip`, `txnmsg` |
| `FetchEnd`     | a fetch ended                                                  | `rid`, `retcode`, `text` |
| `Gap`          | positions a fetch asked for that hold no record for its reader | `rid`, `sid`, `beg`, `end` |
| `SyncEnd`      | a sync ended                                                   | `sid`, `eof`, `why`, `reason`, `text` |
| `WriteEnd`     | the gateway ended a write role                                 | `rid`, `sid`, `why`, `closereason`, `reason`, `text` |
| `Closed`       | the app's close, or a preempt                                  | `sid`, `reason` |
| `Acked`        | a `publishAck` landed                                          | `rid`, `sid`, `beg`, `end` |
| `Rejected`     | the gateway refused a record                                   | `rid`, `sid`, `beg`, `reason` |
| `PubRoom`      | pubcredit has room again for a stream                          | `sid` |
| `Appmsg`       | a layout got its type number, or a refusal; once               | `sid`, `localType`, `clusterType`, `error` |
| `GwError`      | the gateway sent an error                                      | `rid`, `sid`, `reason`, `text` |
| `GwMsg`        | a gateway message the library does not consume                 | `msg` |
| `Disconnected` | a connection that was up ended                                 | `addr`, `error` |
| `Unreachable`  | every gateway failed once, before the first login              | `why`, `addr`, `error` |
| `Ended`        | the library ended for good; the last event                     | `reason`, `addr`, `error` |

- `Event.NO_REQUEST` (0) answers no request, and `Event.NO_STREAM` (-1)
  names no stream.
- `Opened` carries a stream id that stays the same across reopens.  `eof` is
  where a producer publishes from.  `write` says the answer is of the write
  role, an answer to a `lane` or `append` open.  `reopen` says the open held
  the stream before this answer.
- `OpenEnd` follows the refusals of its open, which arrive as `GwError`.
- `Records` carries the whole `x2.Txnmsg`, which `txn()` decodes.  The app
  takes its messages from `skip` on, since the fetch delivered the rest before.
- `FetchEnd` has `retcode` 0 for a full range and 1 for an early end.
- `SyncEnd` has `why` `gen.x2.UASyncEndMsg.why_answered` with the stream's
  `eof`, or `why_refused`, `why_role_ended` or `why_x2cli_ended`, with the
  gateway's `reason` and `text` when it gave them.
- `WriteEnd` says the write role of the open `rid` ended without the app
  asking.  `why` is `gen.x2.UAWriteEndMsg.why_closed`, a gateway close for
  `closereason`, or `why_refused`, a refused write reopen with `reason` and
  `text`.
- `Closed` has `reason` `gen.x2.Closereason.userreq` when it answers the
  app's own close, or `preempted` when the gateway takes the stream.  Any
  other gateway close of a write role arrives as `WriteEnd`.
- `Rejected` with `rid` `NO_REQUEST` refuses a plain publish at `beg`.
- `Unreachable` arrives once.  Its `why` is `gen.x2.UAUnreachableMsg.why_dial`
  for a failed dial, `why_timeout` for a dial past its deadline, or `why_lost`
  for a connection lost before the login.  The library keeps dialing, so an
  app that fails fast calls `fail` then.
- The loop adds what it knows of the transport, outside the contract.
  `addr` is the gateway it dialed, as `Options.gw` names it, and `error` is
  the socket's error text, empty when the gateway closed the connection.
  `Unreachable` names the last failure.  `Ended` names the last dial when that
  dial failed, and leaves both empty otherwise.
- `Ended` has `reason`, a `gen.x2.Reason` value.  It is `Success` when the app
  left, `Gateway_unreachable` when the retry budget ran out, and
  `Unauthorized` when the gateway refused the login.  `Bad_signature`,
  `Bad_filesystem` and `Protocol_error` say that the gateway refuses the version
  or signature of this client's protocol, serves another filesystem or broke the protocol.

#### Reading a record's messages
<a href="#reading-a-record-s-messages"></a>

A record carries one or more messages.  `Records.messages(sid)` returns the
messages past `skip` as a `List<Message>`
([/java/x2/Message.java](/java/x2/Message.java)).  Pass the stream id that the
fetch read as `sid`.

| field                             | meaning |
| --------------------------------- | ------- |
| `seq`                             | the position on the stream, partition or lane that the fetch read |
| `partSeq`, `streamSeq`, `laneSeq` | the position on the partition, stream and lane, or `SEQ_NONE` |
| `streamId`                        | the record's stream id |
| `src`, `epoch`                    | the node and the epoch that placed the record |
| `seqTime`, `eventTime`            | the time the cluster placed the record, and the message's event time (its `x2.EventTimeMsg`'s, else the publish time), in ns since the Unix epoch |
| `payload`                         | the message whole, header included |
| `data()`                          | method: the data of an `x2.RawMsg`, or the message whole |

`Message.SEQ_NONE` marks an axis the record has no position on.

### Creating streams and editing ACLs
<a href="#creating-streams-and-editing-acls"></a>

An `x2.Admin` creates path entries and edits their ACLs from the app
([/java/x2/Admin.java](/java/x2/Admin.java)).  Keep one in the app's state, and
hand it every event at the top of `event`.  `handle(ev)` returns the commands
that the event ended.

| call                                  | what it does |
| ------------------------------------- | ------------ |
| `createStream(c, id, path)`           | creates the stream `path` |
| `createDir(c, id, path)`              | creates the directory `path` |
| `createPart(c, id, path, npart)`      | creates the directory `path` with `npart` partition streams |
| `createIndex(c, id, addr, fields...)` | declares the index `addr`, `<stream>:<index>`, over each field |
| `aclAdd(c, id, path, user, perm)`     | sets the rule of `user` on `path` to `perm`, such as `+rw` |
| `aclDel(c, id, path, user)`           | removes the rule of `user` from `path` |
| `handle(ev)`                          | returns the `List<AdminEnd>` that `ev` ended |

- Each call returns at once, with the client's `x2.Refusal` or null.  The app
  picks the request id `id`, as it does for `open`.  An `id` that names a
  command still in flight is refused with `in_use`.
- An `AdminEnd` holds `requestId()` and `error()`.  The error is null when the
  cluster ran the command, and an `AdminError` when it refused it.  The
  `AdminError` holds the command `line()`, its `status()` and the cluster's
  `text()`.
- A lost connection ends every command in flight with an `AdminLost`.  The
  command may have run.  Send it again after the next `AuthOk`.
- A create of an entry that exists succeeds and leaves the entry as it is, so
  an app that may create creates its streams each time it starts.  A token
  that only reads is refused even when the entry exists, so a reader leaves the
  create out.
- A `%` in the path of `aclAdd` or `aclDel` names every entry that the pattern
  matches.

```java
for (AdminEnd end : admin.handle(ev)) {
    if (end.error() != null) {
        c.fail(end.error());
    }
}
if (ev instanceof Event.AuthOk) {
    check(c, admin.createStream(c, CREATE, "/public/orders"));
}
```

### Storing layouts and reading their fields
<a href="#storing-layouts-and-reading-their-fields"></a>

An app that defines its own openacr messages stores each message's layout on
`/sys/schema` and registers it, so the cluster gives the layout a type number
of its own.  Each message class of the Java codec carries its layout's
canonical text as the constant `OPENACR`.  `new x2.LayoutStore(texts...)`
makes a store that publishes each layout once the first login opens
`/sys/schema`, waits for the commit, and registers the layouts.  Each layout
then reaches the app as an `Appmsg`. It waits for the commit with a fetch of its last record at the cluster's acklevel.  Writing `/sys/schema` takes an operator's grant.  When the gateway refuses the store's open, the store registers the layouts without publishing them, so the app gets the numbers of the layouts that an operator stored.  `new x2.Schema()` loads from
`/sys/schema` the layout of each app message that a read meets.  It holds back
a record until the layout it needs arrives.  Hand both every event, the store
first, and act on the events they return:

```java
for (Event e1 : layout.handle(c, ev)) {
    for (Event e2 : schema.handle(c, e1)) {
        take(c, e2);
    }
}
```

`schema.field(c, msg, path, lib_x2cli.Fieldkind.any)` returns a
`gen.lib_x2cli.Fieldval` of the field at `path` of the message bytes `msg`: the
value with its kind, or the reason it is absent.  `Schema.fieldvalText` prints
it as x2read `-field` does.  A path that starts with `@` reads a wrapper's own
attribute, `@key` of a keyed message or `@<name>` of a header.  A field of a
JSON or Avro body reads as unparsed.

- The store and the loader take their request ids from `newId()`, so an app
  that uses them takes its own ids from `newId()` too.
- [java/examples/Appmsg.java](/java/examples/Appmsg.java) stores the layout of
  an order, declares an index over its user field with `createIndex`, and
  publishes and reads the orders.

### Errors
<a href="#errors"></a>

`Loop.run` throws an `X2Exception` for an x2cli library that ended for any
reason but the app's leave.  It is an `IOException` whose `kind()` returns an
`X2Exception.Kind`, and whose `event()` returns the `Ended` event
([/java/x2/X2Exception.java](/java/x2/X2Exception.java)).

| kind       | `Ended.reason` |
| ---------- | -------------- |
| `CLOSED`   | `Gateway_unreachable` |
| `REFUSED`  | `Unauthorized` |
| `PROTOCOL` | `Bad_signature`, `Bad_filesystem`, `Protocol_error` |

- A budget spent before the first login says that no gateway of `gw` could be
  reached.  One spent after a login says that the connection was lost and
  every dial failed.
- An app builds an `X2Exception` with the event behind a refusal it ends the
  run on, such as a `Rejected` record or a `WriteEnd`, and passes it to `fail`.
- `run` throws `IllegalArgumentException` for a gateway list that does not
  parse.
- `AdminError` and `AdminLost` are `X2Exception`s of kind `REFUSED` and
  `CLOSED`, which an `Admin` ends a command with.

### Options
<a href="#options"></a>

`Options` says which gateways the loop dials and what the x2cli library is told
([/java/x2/Options.java](/java/x2/Options.java)).  Set its public fields, or
use the chained setters `gw`, `token`, `heartbeat`, `pubcredit`,
`connMaxRetry` and `connBackoff`.  `new Options(gw)` sets `gw`.

| field          | default | meaning |
| -------------- | ------- | ------- |
| `gw`           | ""      | the gateways' x2 ports, `host:port`, separated by commas |
| `token`        | ""      | the bearer token `<id>.<secret>`; empty logs in with no credentials |
| `heartbeat`    | true    | send a heartbeat once a second and drop a connection silent for the deadline the gateway granted (10s by default) |
| `hbtimeout`    | 0       | the gateway's idle drop to ask for, in seconds; 0 keeps the gateway's |
| `pubcredit`    | false   | ask for pubcredit; a publish that does not fit is refused `why_no_room` |
| `connMaxRetry` | 2^32-1  | passes over `gw` per outage before the client ends; 0 dials each once |
| `connBackoff`  | 1s      | the least time between two dials of one gateway |
| `connTimeout`  | 10s     | the time a dial has to answer; zero waits as long as it takes |
| `fsid`         | ""      | the filesystem the cluster must name; empty takes the first one named |
| `procId`       | x2write | the proc id of the app's request ids, nonzero |
| `tick`         | 50ms    | the period of the x2cli library's clock |
| `sendQueue`    | 4MB     | unwritten bytes past which the loop takes no input |
| `dialer`       | null    | opens each dial's channel; null dials TCP |
| `trace`        | false   | print every frame to and from the gateway to stderr |

The first dial takes gateway 0, and each later dial takes the gateway after the
one dialed last.  The dial before the first login spends `connMaxRetry` as a
later outage does.  `fsid` takes 32 hex digits or the dashed uuid form.  A test
sets `dialer` to hand the loop a channel of its own, or to fail a dial.
