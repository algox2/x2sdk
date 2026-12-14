## Go client reference
<a href="#go-client-reference"></a>

The Go client lives in `go/x2`, in the module `algox2/go`, as two packages:

| package              | holds |
| -------------------- | ----- |
| `algox2/go/x2`       | the loop: `Run`, `Client`, `Options`, the inputs |
| `algox2/go/x2/x2cli` | the x2cli library: the protocol logic, internal to the SDK |

The events and the ids come from the generated codec package
`algox2/go/gen/x2` ([/go/gen/x2/x2_gen.go](/go/gen/x2/x2_gen.go)), which the
examples import as `x2gen`.  For a walk-through, read
[A chat room in Go](/txt/x2sdk/tutorials/chat-go.md), which explains the
example [go/examples/chat](/go/examples/chat/main.go).

### The loop
<a href="#the-loop"></a>

`x2.Run` is Go's event loop ([/go/x2/loop.go](/go/x2/loop.go)), which
[How X2 clients are built](/txt/x2sdk/README.md#apps-on-x2) explains.  One
goroutine runs it, and calls the app's handler with each event and each
input's function with its items.  Make every request through the `*x2.Client`
those functions get, on that goroutine.  Work that waits runs on another
goroutine and reaches the loop through a `Chan` input.

#### Running the loop
<a href="#running-the-loop"></a>

```go
func Run(opts x2.Options, h x2.Handler, inputs ...*x2.Input) error
type Handler func(c *x2.Client, ev x2.Event)
```

`Run` dials, logs in, and handles inputs until the client ends.  It returns
nil when the app left with `Leave`.  It returns the app's error after `Fail`,
and an `*x2.EndError` when the client ended for another reason.  Before it
returns, it closes the connection and stops every goroutine it started.

`Options` says which gateways to dial and how the x2cli library behaves.

| field          | meaning |
| -------------- | ------- |
| `Gw`           | the gateways' x2 ports, `host:port`, or a socket path, dialed in turn |
| `Proc`         | the text after `-proc:` of a native-api userproc; attaches its shm pair |
| `Token`        | the bearer token; empty logs in with no credentials |
| `Heartbeat`    | send a heartbeat once a second and hang up a connection silent past the deadline the gateway granted (10s by default) |
| `Hbtimeout`    | the gateway's idle drop to ask for, in seconds; 0 keeps the gateway's |
| `Pubcredit`    | ask the gateway for pubcredit |
| `ConnMaxRetry` | passes over the gateways per outage before the client ends; 0 dials each once |
| `ConnBackoff`  | the least time between two dials of one gateway |
| `ConnTimeout`  | the time a dial has to answer; 0 waits as long as the dial takes |
| `Fsid`         | the filesystem the cluster must name; zero takes the first one named |
| `ProcId`       | the proc id of the request ids; zero takes the x2write type |
| `Dialer`       | a function that dials gateway number `gw` in place of a TCP dial |

- The dials before the first login spend the retry budget, as an outage does.
- `Dialer` serves a TLS connection, a proxy or a test's in-memory pipe.  It
  runs on a goroutine of its own.
- A userproc sends heartbeats whatever `Heartbeat` says, since the gateway
  drops a silent one.

#### The client's requests
<a href="#the-client-s-requests"></a>

Call these on the loop's goroutine, from a handler or an input's function.
Each returns a `*x2.Refusal`, or nil when the x2cli library took the request.

| request                                                    | what it does                                          | answered by |
| ---------------------------------------------------------- | ----------------------------------------------------- | ----------- |
| `Open(id, mode, replica, name)`                            | opens every stream `name` selects                     | `Opened` per stream, then `OpenEnd` |
| `CloseOpen(id)`                                            | ends the open `id`                                    | `Closed` per stream it held alone |
| `Fetch(id, sid, beg, end, flags)`                          | reads the positions `[beg, end)`                      | `Records`, `Gap`, then `FetchEnd` |
| `FetchAbort(id, text)`                                     | ends the fetch `id`                                   | `FetchEnd` |
| `Publish(sid, seq, records...)`                            | publishes records from `seq` on                       | `Rejected` on a refused record |
| `PublishAck(id, sid, records...)`                          | publishes records with an ack                         | `Acked` or `Rejected` |
| `Sync(sid)`                                                | asks where the stream ends                            | `SyncEnd` |
| `CloseStream(sid)`                                         | closes one stream                                     | `Closed` |
| `Send(frame)`                                              | sends an x2 message as it is                          | `GwMsg` or `GwError` |
| `AppmsgRegister(text)`                                     | registers an openacr layout                           | `Appmsg` |
| `MetricDef(name, typ, unit, label)`                        | defines a client metric, restated on each login       | `GwError` under its RequestId |
| `MetricSet(m, v)`, `MetricSetN(m, v, n)`, `MetricUndef(m)` | sets or retires a metric                              | none |
| `MetricSettleAsk()`, `MetricSettled()`                     | asks to hear the gateway handled every metric message | `GwMsg` |
| `ReadPause(paused)`                                        | holds or releases the gateway input                   | none |
| `Leave()`                                                  | ends the client                                       | `Disconnected`, `Ended` |
| `Fail(err)`                                                | leaves, and `Run` returns `err`                       | as `Leave` |
| `RequestId(value)`                                         | returns the request id of `value`                     | none |

- The app picks every request id.  `RequestId(value)` puts `value` under the
  client's proc id.  Keep each value below 2^40, and keep the ids of the opens
  and fetches you hold distinct.
- `Open` takes `x2gen.Openmode_read`, `Openmode_lane`, `Openmode_append` or
  `Openmode_held`.  A `replica` of 0 takes `'A'`.  The client opens each stream
  again after a lost connection, and `Opened` arrives again.  So open each
  stream once, and not on every `AuthOk`.
- `Fetch` reads a stream, partition or lane id that `Opened` gave.  An
  `end` of `x2.Tail` follows the live tail.  The client carries the fetch
  across a lost connection.
- `FetchAbort` of an id that names no fetch goes to the gateway as it is.  That
  ends a watch or a subscription the app sent with `Send`.
- `Publish` takes whole amc frames, such as `x2.RawRecord` makes, and puts
  record i at `seq+i`.  After a lost connection, publish again from the eof of
  the next `Opened`.
- `PublishAck` lets the gateway number the records.  A lost connection drops
  its answer.
- `Sync` and `CloseStream` answer once the stream's earlier records are
  sequenced.  Every sync the client takes ends once, with `SyncEnd`.
- `Send` carries a query, a command or a watch.  Send the app's setup again
  after every `AuthOk`.
- `AppmsgRegister` takes the canonical text of one of the app's openacr
  layouts, which must already be on `/sys/schema`.  The client asks the cluster
  for the layout's type number, and asks again after a lost connection.  Then it
  sends each message of the layout under the cluster's number, and hands the
  app each record under the app's own.  Publish a message of the layout once
  its `Appmsg` came, since a publish before is refused.  Register a layout
  again to ask again after the cluster refused it.
- `Leave` hangs up at once, and the frames the loop has not written go with
  the connection.  Leave after the answer that confirms your records, such as
  `Closed`.

#### Events
<a href="#events"></a>

The handler gets each event as one of the types of `x2.Event`, so read them
with a type switch, as in `case x2.Opened:`.  Each type holds the UA message of
`x2gen` with the same name, an `x2.Opened` the `*x2gen.UAOpenedMsg`, and reads
its fields through it.  The byte slices an event holds are valid only during
the call, so copy what you keep.

| event          | when it arrives                                                | what it carries |
| -------------- | -------------------------------------------------------------- | --------------- |
| `AuthOk`       | a connection logged in, first and after each loss              | `User`, `Clustername`, `Acklevel`, `Hbtimeout`, `Addr` |
| `Opened`       | an open opened one stream                                      | `RequestId`, `StreamId`, `Eof`, `BegSeq`, `PartBegSeq`, `Single`, `Reopen`, `Write`, `Name` |
| `OpenEnd`      | an open ended                                                  | `RequestId`, `Retcode`, `Text` |
| `Records`      | a fetch took one record                                        | `RequestId`, `Skip`, `Txnmsg` |
| `FetchEnd`     | a fetch ended                                                  | `RequestId`, `Retcode`, `Text` |
| `Gap`          | positions a fetch asked for that hold no record for its reader | `RequestId`, `StreamId`, `Beg`, `End` |
| `SyncEnd`      | a sync ended                                                   | `StreamId`, `Eof`, `Why`, `Reason`, `Text` |
| `WriteEnd`     | the gateway ended a write role                                 | `RequestId`, `StreamId`, `Why`, `Closereason`, `Reason`, `Text` |
| `Closed`       | the app's close, or a preempt                                  | `StreamId`, `Reason` |
| `Acked`        | a `PublishAck` landed                                          | `RequestId`, `StreamId`, `Beg`, `End` |
| `Rejected`     | the gateway refused a record                                   | `RequestId`, `StreamId`, `Beg`, `Reason` |
| `PubRoom`      | pubcredit has room again for a stream                          | `StreamId` |
| `Appmsg`       | a layout got its type number, or a refusal                     | `SchemaId`, `LocalType`, `ClusterType`, `Error` |
| `GwError`      | the gateway sent an error                                      | `RequestId`, `StreamId`, `Reason`, `Text` |
| `GwMsg`        | a gateway message the client passes through                    | `Msg` |
| `Disconnected` | a connection that was up ended                                 | `Addr`, `Err` |
| `Unreachable`  | every gateway failed once, before the first login              | `Why`, `Err` |
| `Ended`        | the client ended for good; the last event                      | `Reason` |

- `Opened` carries a stream id that stays the same across reopens.  `Eof` is
  the stream eof, where a producer publishes from.  `Reopen` says the open held
  the stream before this answer, and `Write` says the answer is of the write
  role.
- `Addr` and `Err` are the loop's, outside the UA message.  `Addr` is the
  gateway address the loop dialed, from `Options.Gw`.  `Err` is the error that
  ended the connection: the socket's, `io.EOF` when the gateway closed it, and
  nil when the client hung it up.  On `Unreachable` it is the last failure's.
- `Records` carries the whole `x2.Txnmsg`.  `x2.EachMessage` walks its
  messages from `Skip` on, since the fetch delivered the earlier ones before.
- `FetchEnd` has `Retcode` 0 for a full range and 1 for an early end.
- `SyncEnd` has `Why` `x2gen.UASyncEndMsg_why_answered` with the stream's
  `Eof`, or `_refused`, `_role_ended` or `_x2cli_ended`, with the gateway's
  `Reason` and `Text` when it gave them.
- `WriteEnd` says the write role of the open `RequestId` ended without the
  app asking.  `Why` is `x2gen.UAWriteEndMsg_why_closed`, a gateway close for
  `Closereason`, or `_refused`, a refused write reopen with `Reason` and
  `Text`.
- `Closed` has `Reason` userreq when it answers the app's own close, or
  preempted when the gateway takes the stream.  Any other gateway close of a
  write role arrives as `WriteEnd`.
- `Appmsg` comes once for each layout.  `ClusterType` is 0 when the cluster
  gave the layout no number, and `Error` then says why.
- `GwError` arrives under the request the gateway refused, or under the
  default request id.  Its `StreamId` names the stream of a refused read
  reopen.
- `Unreachable` names the last failure in `Why`:
  `x2gen.UAUnreachableMsg_why_dial`, `_timeout` or `_lost`.  The client keeps
  dialing, so an app that wants to fail fast calls `Leave` or `Fail` then.
- Each of these `Why` fields has a print function in `x2gen`, such as
  `UASyncEndMsg_why_Print`, which returns the name of a value.
- `Ended` carries an `x2.Reason`, the code the gateway gives for the same
  fault.  `Run` returns once the handler had it.

#### Inputs
<a href="#inputs"></a>

An input is a source of the app's own work, which the loop waits on beside
the gateway and the timer ([/go/x2/input.go](/go/x2/input.go)).

| call                     | what it makes |
| ------------------------ | ------------- |
| `x2.Lines(r, line, end)` | an input of the lines of `r`: `line(c, line)` per line, then `end(c, err)` |
| `x2.Chan(ch, take, end)` | an input of the values of `ch`: `take(c, v)` per value, then `end(c)` once `ch` closes |
| `in.Hold(held)`          | holds the input while `held`, and releases it after |

- `Lines` takes the newline off each line and keeps every other byte.  A
  goroutine of its own reads `r`.
- `Chan` is how another goroutine hands the loop a value.  The value then
  reaches the app's state on the loop's goroutine.
- `Hold` keeps the loop from taking the input's items.  A producer holds its
  input while its records wait for pubcredit or for a reopen.
- The loop takes no item of any input while more than 4MB wait to be written
  to the gateway, so a producer runs at the pace of the connection.

#### Reading a record's messages
<a href="#reading-a-record-s-messages"></a>

A record carries one or more messages.  `x2.EachMessage(ev, sid, fn)` calls
`fn` for every message of the record `ev` carries past `Skip`, and stops when
`fn` returns false.  Pass the stream id that the fetch read as `sid`.  `fn`
receives a `*x2.Rec`, which `EachMessage` reuses, so copy what you keep.

| field                             | meaning |
| --------------------------------- | ------- |
| `Seq`                             | the position on the stream, partition or lane that the fetch read |
| `PartSeq`, `StreamSeq`, `LaneSeq` | the position on the partition, stream and lane, or `SeqNone` |
| `StreamId`, `Epoch`               | the record's stream id, and the epoch that placed it |
| `SeqTime`, `EventTime`            | the time the cluster placed the record, and the message's event time (its `x2.EventTimeMsg`'s, else the publish time), in ns since the Unix epoch |
| `Data`                            | the data of an `x2.RawMsg`, or any other payload whole |
| `Payload`                         | the payload whole, header included |

`SeqNone` marks an axis the record has no position on, so test for it before
you count from one.  `x2.RawRecord(data)` returns `data` as one `x2.RawMsg`
frame, the record `Publish` takes.

#### Storing and registering layouts
<a href="#storing-and-registering-layouts"></a>

An app that defines its own openacr messages stores each message's layout on
`/sys/schema` and registers it, so the cluster gives the layout a type number
of its own.  Each Go message type carries its layout's canonical text as the
constant `<Ctype>_Openacr`.  `x2.NewLayoutStore(value, texts...)` makes a store
that opens `/sys/schema` under the request id of `value`, and fetches it
under `value+1`.  Hand it every event
first, as you hand them to an `x2.Schema`:

```go
for _, e := range store.Handle(c, ev) {
	app.event(c, e)
}
```

The store publishes each layout once the first login opens `/sys/schema`,
waits for the commit, and registers the layouts.  Each then reaches the app
as an `Appmsg`. It waits for the commit with a fetch of its last record at the cluster's acklevel.  Writing `/sys/schema` takes an operator's grant.  When the gateway refuses the store's open, the store registers the layouts without storing them, and the office numbers each layout that an operator stored.  [go/examples/appmsg](/go/examples/appmsg/main.go) stores the
layout of an order, declares an index over its user field with
`Admin.CreateIndex`, and publishes and reads the orders.

#### Reading fields of app messages
<a href="#reading-fields-of-app-messages"></a>

An `x2.Schema` reads a field of a record by its path, and loads from
`/sys/schema` the layout of each app message a read meets.  Make it with
`x2.NewSchema(base)`, whose requests take the request id values from `base` on,
so keep those values free.  Hand it every event, and act on the events it
returns, since it holds a record back until the layout the record needs
arrives:

```go
for _, e := range schema.Handle(c, ev) {
	app.event(c, e)
}
```

`schema.Field(c, msg, path, lib_x2cli.Fieldkind_any)` returns a
`lib_x2cli.Fieldval`: the value with its kind, or the reason it is absent.
`x2.FieldvalText` prints it as gox2read `-field` does.  A path that starts with
`@` reads a wrapper's own attribute, `@key` of a keyed message or `@<name>` of a
header.  A field of a JSON or Avro body reads as unparsed.

#### Creating streams and editing ACLs
<a href="#creating-streams-and-editing-acls"></a>

An `x2.Admin` creates path entries and edits their ACLs from the app
([/go/x2/admin.go](/go/x2/admin.go)).  Keep one in the app's state, and hand it
every event at the top of the handler.  `Handle(ev)` returns the commands that
the event ended.

| call                                 | what it does |
| ------------------------------------ | ------------ |
| `CreateStream(c, id, path)`          | creates the stream `path` |
| `CreateDir(c, id, path)`             | creates the directory `path` |
| `CreatePart(c, id, path, npart)`     | creates the directory `path` with `npart` partition streams |
| `CreateIndex(c, id, addr, field...)` | declares the index `addr`, `<stream>:<index>`, over each field |
| `AclAdd(c, id, path, user, perm)`    | sets the rule of `user` on `path` to `perm`, such as `+rw` |
| `AclDel(c, id, path, user)`          | removes the rule of `user` from `path` |
| `Handle(ev)`                         | returns the `[]x2.AdminEnd` that `ev` ended |

- Each call returns at once, with the client's refusal or nil.  The app picks
  the request id `id`, as it does for `Open`.  An `id` that names a command
  still in flight is refused with `in_use`.
- An `x2.AdminEnd` holds the `RequestId` and `Err`.  `Err` is nil when the
  cluster ran the command, and an `*x2.AdminError` when it refused it.  The
  error holds the command line, its status and the cluster's text.
- A lost connection ends every command in flight with `x2.ErrAdminLost`.  The
  command may have run.  Send it again after the next `AuthOk`.
- A create of an entry that exists succeeds and leaves the entry as it is, so
  an app that may create creates its streams each time it starts.  A token
  that only reads is refused even when the entry exists, so a reader leaves the
  create out.
- A `%` in the path of `AclAdd` or `AclDel` names every entry that the pattern
  matches.

```go
case x2.AuthOk:
	admin.CreateStream(c, c.RequestId(3), "/public/orders")
...
for _, end := range admin.Handle(ev) {
	if end.Err != nil {
		c.Fail(end.Err)
	}
}
```

#### Refusals and reasons
<a href="#refusals-and-reasons"></a>

A `*x2.Refusal` is the generated `x2gen.Refusal` with an `Error` method.  It
names its reason in `Why`, and `x2gen.Refusal_why_Print` returns the reason's
name.  For a `Publish`, `Seq` is the first record that did not go out.

| constant of `x2gen`       | meaning |
| ------------------------- | ------- |
| `Refusal_why_not_running` | before the client started, or after `Ended` |
| `Refusal_why_not_open`    | the request needs a connection or an open writer |
| `Refusal_why_unknown`     | the request names no held stream, open or fetch |
| `Refusal_why_no_room`     | pubcredit is full: wait for `PubRoom`, then publish from `Seq` |
| `Refusal_why_in_use`      | the id, the fetch's stream, or the stream's sync or close is taken |
| `Refusal_why_reserved`    | the id or the message belongs to the x2cli library |
| `Refusal_why_read_only`   | a publish or a sync where the client holds no write role |
| `Refusal_why_past_next`   | a publish past the write role's next position |
| `Refusal_why_unsettled`   | a publish of a message whose layout has no type number yet: wait for `Appmsg` |

`Ended.Reason` holds one of these constants of `x2gen`, and an
`*x2.EndError` carries the same value in `Reason`.

| constant                     | meaning |
| ---------------------------- | ------- |
| `Reason_Success`             | the app left |
| `Reason_Unauthorized`        | the gateway refused the login |
| `Reason_Bad_signature`       | the gateway refuses this client's protocol version or signature |
| `Reason_Bad_filesystem`      | the gateway serves another filesystem |
| `Reason_Gateway_unreachable` | the retry budget is spent |
| `Reason_Protocol_error`      | the gateway broke the protocol |

`EndError.Last` holds the transport's last failure, a dial's or a
connection's, which says why the gateways stayed unreachable.  `EndError.Addr`
names the gateway address of that failure, and `EndError.Dial` says it failed
as a dial.

#### Running as a userproc
<a href="#running-as-a-userproc"></a>

x2sup launches a native-api userproc with a `-proc:` argument that names its
shm pair.  `x2.ProcArg()` returns the text after `-proc:`, or "", for
`Options.Proc`.  `x2.Args()` returns the arguments without it, for
`flag.CommandLine.Parse`.  `x2.ParseProcSpec(spec)` returns the `ProcSpec` that
the text names: `ProcId`, `InPath`, `OutPath`, `InWake` and `OutWake`.
`x2.DialGw(ctx, addr)` dials a gateway as `Run` does, for a `Dialer` that wraps
the connection.
