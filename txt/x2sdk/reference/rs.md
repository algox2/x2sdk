## Rust client reference
<a href="#rust-client-reference"></a>

The Rust client is the crate `x2` in [rs/x2](/rs/x2/Cargo.toml), part of the
Cargo workspace in `rs/`.  It speaks the client protocol to a gateway over TCP.
A process that x2sup launches as a native-api userproc speaks it over a
shared-memory pair instead.  The default build uses std alone, and the `tokio`
feature adds `x2::tokio::run`.

The client has two layers.

| layer             | module      | role |
| ----------------- | ----------- | ---- |
| the x2cli library | `x2::x2cli` | the protocol's rules, with no socket, clock or thread |
| the loop          | `x2::run`   | the connection, the clock, and the app's handler and inputs |

For a walk-through, read [A chat room in Rust](/txt/x2sdk/tutorials/chat-rs.md).
Its program is [rs/x2/examples/chat.rs](/rs/x2/examples/chat.rs).

### The loop
<a href="#the-loop"></a>

`x2::run` is Rust's event loop ([rs/x2/src/run.rs](/rs/x2/src/run.rs)), which
[How X2 clients are built](/txt/x2sdk/README.md#apps-on-x2) explains.  The
thread that calls `run` runs it, and calls the app's handler with each event
and each input's function with its items.  Make every request through the
`Client` those functions get, on that thread.  Work that waits runs on a thread
of the app's, and reaches the loop through a `Feed`.  The loop's own threads
move bytes: a dial thread connects, a reader and a writer thread move the
connection's bytes, and a line thread reads a line input.

To run the loop:

1. Build an `Options`, usually with `Options::new(gw)`.
2. Write a type that implements `Handler`.  Its `event` takes each event with
   the `Client` that the requests go through.
3. Make the inputs the app reads: the lines of a reader, or a queue other
   threads feed.
4. Call `x2::run(&opts, &mut app, inputs)`.  It starts the x2cli library, which
   dials and logs in, and `AuthOk` follows.  Make the first requests from the
   handler of `AuthOk`.

`run` returns once the x2cli library ends, after the handler took `Ended`.

| result              | when |
| ------------------- | ---- |
| `Ok(())`            | the app left, with `Client::leave` |
| `Err(Error::App)`   | the app ended the run with `Client::fail` |
| `Err(Error::Ended)` | the x2cli library ended for a reason other than Success |
| `Err(Error::Io)`    | the run could not start |

- `Error::Io`: the options name no gateway, a `-proc:` spec is bad, or the
  system refused a thread.
- `Error::Ended` carries the end's `reason`, a `text` and a `gw`.  For
  `Gateway_unreachable` the text is the error of the transport's last failure.
  When that failure was a dial, `gw` names the dial's gateway.

With the `tokio` feature, `x2::tokio::run(&opts, &mut app, inputs).await` runs
the same loop on the awaiting task.  It awaits where the blocking loop sleeps,
and yields to the runtime after a run of busy turns.  Its future is Send when
the app is, so `tokio::spawn` takes it.

#### Options
<a href="#options"></a>

`Options::new(gw)` dials the gateways of `gw`, a comma-separated list, with
heartbeats, pubcredit, five passes per outage and a backoff of 200 ms.

| field            | meaning                                                                        | default |
| ---------------- | ------------------------------------------------------------------------------ | ------- |
| `gw`             | The gateways' x2 ports, `host:port`, dialed in turn from the first             | empty |
| `token`          | A bearer token `<id>.<secret>`; None logs in with no credentials               | None |
| `hb`             | Ask for heartbeats: the client sends one each second and drops a silent link   | true |
| `hbtimeout`      | The gateway's idle drop to ask for, in seconds; 0 keeps the gateway's          | 0 |
| `pubcredit`      | Ask for pubcredit: a publish that does not fit is refused, why 4               | true |
| `conn_max_retry` | Passes over the gateways per outage; 0 dials each gateway once                 | 5 |
| `conn_backoff`   | The least time between two dials of one gateway                                | 200 ms |
| `conn_timeout`   | The time a dial has to connect; None waits as long as the system does          | None |
| `fsid`           | The filesystem id the cluster must name; zero takes the first one named        | zero |
| `proc_id`        | The proc id of the client's request ids, never zero; None takes x2write's      | None |
| `proc`           | The text after `-proc:` for a native-api userproc; `gw` and `token` are unused | None |
| `dialer`         | A dial in place of the TCP connect, for tests                                  | None |

- `hb`: the connection drops after the gateway is silent for the deadline it
  granted at connect, 10 s by default.
- `conn_max_retry`: the dials before the first login are an outage too.
- `dialer`: an `x2::Dialer`, which takes a gateway's address and returns the
  connected `TcpStream` or the failure.

For a userproc, `x2::proc_arg()` returns the text after `-proc:` in the command
line, and `x2::args()` returns the other arguments.  `x2::parse_proc_spec`
parses the spec into a `ProcSpec`.

#### Inputs
<a href="#inputs"></a>

An `Input<A>` is a source of items for the app `A`.  The loop hands each item
to the app's function for it, with the `Client`, and takes the inputs and the
gateway's frames in the order they arrived.

| call                                    | what it makes |
| --------------------------------------- | ------------- |
| `Input::lines(reader, on_line, on_end)` | an input of the lines of a `BufRead`, read by a thread of its own |
| `Input::queue(on_item, on_end)`         | an input of values, and the `Feed` that sends them |
| `input.gate(gate)`                      | the input, which the loop takes from only while `gate(&app, &client)` is true |

- `lines`: each line goes to `on_line` without its newline, and the end of the
  reader goes to `on_end` with the error that ended it.  A line thread stops
  reading while the loop holds 1 MB of its lines.
- `queue`: any thread may `send` on the `Feed`, and a clone sends to the same
  input.  `send` never waits, and returns false once the loop has ended.  The
  input ends once every `Feed` is dropped.
- `gate`: the gate holds the input's end too.  The loop asks again after every
  input it takes, at every tick, and whenever the connection's writer writes,
  so a gate on `Client::queued` opens as the connection drains.

### The client
<a href="#the-client"></a>

A `Client` is lent to the handler and to every input function.  Its requests
are valid only there, on the loop's thread.  Each request calls the x2cli
library and returns at once: Ok when the x2cli library took it, so its answer
comes later as an event, or the `Refusal` when it did not.  The source is
[rs/x2/src/client.rs](/rs/x2/src/client.rs).

The app picks the request id of each open, fetch and acked publish.
`request_id()` returns an id that no other request of the client holds: the
client's proc id, with values that count from 1.  `proc_id()` returns that
proc id.

| request                                                        | what it does                                                            | answered by |
| -------------------------------------------------------------- | ----------------------------------------------------------------------- | ----------- |
| `open(id, name, mode, replica)`                                | Opens every stream `name` selects, in an `Openmode`                     | `Opened` per stream, then `OpenEnd` |
| `close_open(id)`                                               | Ends open `id`, which releases its hold on each of its streams          | `Closed` for each stream nothing else holds |
| `fetch(id, sid, beg, end, flags)`                              | Reads positions [`beg`, `end`) of stream, partition or lane `sid`       | `Records`, `Gap`, then `FetchEnd` |
| `fetch_abort(id, text)`                                        | Ends fetch `id`                                                         | `FetchEnd` |
| `publish(sid, seq, payload)`                                   | Publishes whole record frames on writer `sid`, record k at `seq`+k      | nothing; a sync confirms |
| `publish_ack(id, sid, payload)`                                | Publishes with an ack; the gateway numbers the records                  | `Acked` or `Rejected` |
| `sync(sid)`                                                    | Asks where writer `sid`'s stream ends                                   | `SyncEnd` |
| `close_stream(sid)`                                            | Closes stream `sid`                                                     | `Closed`, once its publishes are sequenced |
| `send(msg)`                                                    | Sends one x2 message as it is: a query, a command, a watch              | `GwMsg`, `GwError` |
| `read_pause(paused)`                                           | Holds the gateway's input while `paused` is true                        | nothing |
| `appmsg_register(text)`                                        | Registers an openacr layout of one of the app's messages                | `Appmsg` |
| `metric_def(name, typ, unit, label)`                           | Defines a client metric, restated on each login; returns its `MetricId` | `GwError` under `metric_request_id(m)` |
| `metric_set(m, v)`, `metric_set_n(m, v, n)`, `metric_undef(m)` | Sets or retires a metric                                                | nothing |
| `metric_settle_ask()`, `metric_settled()`                      | Asks to hear the gateway handled every metric message                   | `GwMsg` |
| `leave()`                                                      | Ends the x2cli library and hangs up                                     | `Ended`, and `run` returns Ok |

- `open`: `replica` 0 takes "A".
- `fetch`: an `end` of `x2::TAIL` follows the live tail and never ends.
- `sync`: the answer comes once every record published before the sync is
  sequenced.
- `publish`: `x2::raw_record(data)` returns `data` as one x2.RawMsg record
  frame, the record a producer of plain bytes publishes.
- `metric_def` and its calls keep the app's metric table, restate it on every
  login, and tell a refusal of a definition as `GwError` under
  `metric_request_id(m)` (`x2cli::metric_id_q`), which ends nothing.  An app that
  keeps its metrics in a `lib_ams::MetricDb` gives the database
  `MetricLink::session`'s sink instead: the handler passes every event to
  `MetricLink::event`, the input the call returns carries the sink's frames onto the
  session, and `MetricLink::take_refused` lists what the gateway refused.  Use one of
  the two, since both count metric indexes from 0.
- `appmsg_register`: the text is the canonical text of a layout, which must
  already be on `/sys/schema`.  The client asks the cluster for the layout's
  type number, and asks again after a lost connection.  Then it sends each
  message of the layout under the cluster's number, and hands the app each
  record under the app's own.  Publish a message of the layout once its
  `Appmsg` came, since a publish before is refused.  A layout that the
  cluster refused is asked for again when the app registers it again, as
  after an operator stored it or granted the capability.
  `appmsg_cluster_type(msg)` returns the cluster's number of a message.

The client's other calls:

| call        | what it does |
| ----------- | ------------ |
| `fail(err)` | Ends the run with `err`: the x2cli library leaves, and `run` returns `Error::App` |
| `queued()`  | Returns the bytes the client holds for the gateway and has not written yet |
| `ended()`   | Returns true once the x2cli library has ended |

No request waits for the connection, so a producer bounds what the client
holds with `queued`, and gates its input on it.

`x2::Refusal` is the generated `x2gen::x2::Refusal`, which holds `why`
and `seq`.  For a publish, `seq` is the first record that did not go out: the
publish's own seq when the publish was refused whole, and the record pubcredit
stopped at otherwise.  `Refusal::why_print(why)` returns the name of a `why`.
An app that ends the run on a refusal passes `fail` a text, such as that name.

| `why` | constant                   | cause |
| ----- | -------------------------- | ----- |
| 1     | `Refusal::why_not_running` | after `Ended` |
| 2     | `Refusal::why_not_open`    | the request needs a connection or an open writer it lacks |
| 3     | `Refusal::why_unknown`     | the request names no held stream, open or fetch, or a frame does not decode |
| 4     | `Refusal::why_no_room`     | pubcredit has no room; `PubRoom` says when to publish again |
| 5     | `Refusal::why_in_use`      | the id, the fetch's stream, or the stream's sync or close is taken |
| 6     | `Refusal::why_reserved`    | the id or the message belongs to the x2cli library |
| 7     | `Refusal::why_read_only`   | a publish or a sync where the client holds no write role |
| 8     | `Refusal::why_past_next`   | a publish past the write role's next position |
| 9     | `Refusal::why_unsettled`   | a publish of a message whose layout has no type number yet |

### Events
<a href="#events"></a>

An `Event` is one of the UA messages of the x2cli contract, generated into
`x2gen::x2`.  It borrows from the loop's buffer, so it lives for the
handler call.

| event          | carries                                   | when it arrives |
| -------------- | ----------------------------------------- | --------------- |
| `AuthOk`       | `msg: UAAuthOkMsg`, `addr`                | The connection logged in, the first time and after each reconnect |
| `Opened`       | `UAOpenedMsg`                             | An open answered one stream |
| `OpenEnd`      | `UAOpenEndMsg`                            | An open ended |
| `Records`      | `UARecordsMsg`                            | A fetch delivered one record |
| `Gap`          | `UAGapMsg`                                | [`beg`, `end`) of the stream a fetch reads holds no record for its reader |
| `FetchEnd`     | `UAFetchEndMsg`                           | A fetch ended |
| `SyncEnd`      | `UASyncEndMsg`                            | A sync ended, answered or not |
| `WriteEnd`     | `UAWriteEndMsg`                           | The gateway ended the write role of an open |
| `Closed`       | `UAClosedMsg`                             | The app's close was answered, or the gateway preempted the stream |
| `Acked`        | `UAAckedMsg`                              | A publish with an ack took positions [`beg`, `end`) |
| `Rejected`     | `UARejectedMsg`                           | The gateway rejected a publish |
| `PubRoom`      | `UAPubRoomMsg`                            | Pubcredit has room again for a stream a publish was refused on |
| `Appmsg`       | `UAAppmsgMsg`                             | A layout got its type number, or a refusal; once for each layout |
| `GwError`      | `UAGwErrorMsg`                            | The gateway refused something |
| `GwMsg`        | `UAGwMsg`                                 | A gateway message the x2cli library does not consume |
| `Disconnected` | `msg: UADisconnectedMsg`, `addr`, `error` | The connection that was up is gone; the x2cli library dials again |
| `Unreachable`  | `msg: UAUnreachableMsg`, `error`          | Every gateway failed once and no login came yet; once, and the dials go on |
| `Ended`        | `UAEndedMsg`                              | The x2cli library ended for good |

- `addr` and `error` are the loop's, outside the UA message.  `addr` is the
  gateway address the loop dialed, `host:port`, and empty over a shm pair.
  `error` is the socket's error text as lib_x2cli prints it, empty when the
  gateway closed the connection or the client hung it up.  On `Unreachable` it
  is the last failure's.
- `Opened`: `eof` is where a producer publishes from, `reopen` says the open
  held the stream before this answer, and `write` says the answer is of the
  write role.
- `SyncEnd`: `why` is `UASyncEndMsg::why_answered` with the stream's `eof`,
  `why_refused`, `why_role_ended` or `why_x2cli_ended`.
- `WriteEnd`: `why` is `UAWriteEndMsg::why_closed`, a gateway close for
  `closereason`, or `why_refused`, a refused write reopen with `reason` and
  `text`.
- `Unreachable`: `why` is `UAUnreachableMsg::why_dial`, `why_timeout` or
  `why_lost`, the last failure.
- Each of these messages has `why_print(why)`, such as
  `UASyncEndMsg::why_print`, which returns the name of a value.
- `Ended`: `reason` is `Reason::Success` when the app left, and otherwise the
  code the gateway gives for the same fault: `Unauthorized`, `Bad_signature`,
  `Bad_filesystem`, `Gateway_unreachable` or `Protocol_error`.

A `Records` event holds the whole x2.Txnmsg, which carries one or more
messages.  `x2::messages(&records, axis)` returns each message the fetch had
not delivered before, as a `Rec`, with its position on `axis`, the stream,
partition or lane id the fetch reads.

| field        | meaning |
| ------------ | ------- |
| `seq`        | The position on the stream, partition or lane the fetch reads |
| `part_seq`   | The position on its partition, or `SEQ_NONE` when it has none |
| `seq_time`   | When the cluster placed it, in nanoseconds since the Unix epoch |
| `event_time` | The message's event time, its `x2.EventTimeMsg`'s, else the publish time, in nanoseconds since the Unix epoch |
| `data`       | The data of an x2.RawMsg, or any other payload whole |
| `payload`    | The payload whole, header included |

### Creating streams and editing ACLs
<a href="#creating-streams-and-editing-acls"></a>

An `x2::Admin` creates path entries and edits their ACLs from the app
([/rs/x2/src/admin.rs](/rs/x2/src/admin.rs)).  Keep one in the handler's
state, and hand it every event at the top of the handler.  `handle(ev)`
returns the commands that the event ended.

| call                                | what it does |
| ----------------------------------- | ------------ |
| `create_stream(c, id, path)`        | creates the stream `path` |
| `create_dir(c, id, path)`           | creates the directory `path` |
| `create_part(c, id, path, npart)`   | creates the directory `path` with `npart` partition streams |
| `create_index(c, id, addr, fields)` | declares the index `addr`, `<stream>:<index>`, over each field |
| `acl_add(c, id, path, user, perm)`  | sets the rule of `user` on `path` to `perm`, such as `+rw` |
| `acl_del(c, id, path, user)`        | removes the rule of `user` from `path` |
| `handle(ev)`                        | returns the `Vec<x2::AdminEnd>` that `ev` ended |

- Each call returns at once, with the client's `Refusal` as its error.  Take
  the request id `id` from `c.request_id()`, as for `open`.  An `id` that
  names a command still in flight is refused with `in_use`.
- An `x2::AdminEnd` holds `request_id` and `result`.  The result is `Ok(())`
  when the cluster ran the command.  `Err(AdminFail::Refused(e))` holds the
  `x2::AdminError`: the command `line`, its `status` and the cluster's `text`.
- A lost connection ends every command in flight with `Err(AdminFail::Lost)`.
  The command may have run.  Send it again after the next `AuthOk`.
- A create of an entry that exists succeeds and leaves the entry as it is, so
  an app that may create creates its streams each time it starts.  A token
  that only reads is refused even when the entry exists, so a reader leaves the
  create out.
- A `%` in the path of `acl_add` or `acl_del` names every entry that the
  pattern matches.

### Storing layouts and reading their fields
<a href="#storing-layouts-and-reading-their-fields"></a>

An app that defines its own openacr messages stores each message's layout on
`/sys/schema` and registers it, so the cluster gives the layout a type number
of its own.  Each message of the Rust codec carries its layout's canonical
text as the constant `OPENACR`.  `x2::LayoutStore::new(&[texts])` makes a
store that publishes each layout once the first login opens `/sys/schema`,
waits for the commit, and registers the layouts; each then reaches the app as
an `Appmsg`.  It waits for the commit with a fetch of its last record at the
cluster's acklevel.  Writing `/sys/schema` takes an operator's grant.  A store whose
open the gateway refuses registers its layouts at once, which gives a number to
each one an operator stored, and the app never sees the refused open.
`x2::Schema::new()` loads from `/sys/schema` the layout of each
app message a read meets, and holds back a record until the layout it needs
arrives.  Hand both every event, the store first, and act on the events they
return.  Each is an `x2::Held`, an owned copy whose `event()` borrows from it:

```rust
for e1 in self.layout.handle(c, &ev) {
    for e2 in self.schema.handle(c, &e1.event()) {
        self.take(c, e2.event());
    }
}
```

`schema.field(c, msg, path, Fieldkind::any)` returns an
`x2gen::lib_x2cli::Fieldval` of the field at `path` of the message bytes `msg`:
the value with its kind, or the reason it is absent.  `x2::fieldval_text`
prints it as rsx2read `-field` does.  A path that starts with `@` reads a
wrapper's own attribute, `@key` of a keyed message or `@<name>` of a header.  A
field of a JSON or Avro body reads as unparsed.
[rs/x2/examples/appmsg.rs](/rs/x2/examples/appmsg.rs) stores the layout of an
order, declares an index over its user field with `Admin::create_index`, and
publishes and reads the orders.

### After a lost connection
<a href="#after-a-lost-connection"></a>

The x2cli library dials again, logs in again, and opens again every stream the
app holds.  `AuthOk` comes again, and then `Opened` with `reopen` set, under
the app's open.  A fetch carries on from the position it consumed, and a sync
goes out again until it is answered.  The answer to `publish_ack` dies with
the connection.  State again on every `AuthOk` whatever `send` set up for the
session, such as watches.

The producer numbers its records, and the client keeps no copy of one it sent.
So after a reopen the producer publishes again from the `eof` of the `Opened`,
which its handler takes before any other input.  A publish past that
eof is refused, why 8.  The gateway drops a record below the stream's eof, so a
replay from the eof lands each record once.  The eof of a stream that other
writers share counts their records too, so it confirms none of this
producer's.

### Checkpoint reader
<a href="#checkpoint-reader"></a>

A checkpoint reader reads its inputs into a state, emits records on its outputs,
and writes the state down as a checkpoint now and then.  A restart resumes from
the last checkpoint with no input lost or read twice
([/txt/x2/checkpoint.md](/txt/x2/checkpoint.md)).
`x2::Ckpt::new(cut, state, inputs, outputs, app)` makes one
([/rs/x2/src/ckpt.rs](/rs/x2/src/ckpt.rs)): `cut` is the cut entry the
checkpoints go under, `state` the stream the snapshots go to, `inputs` and
`outputs` are slices of stream names, and `app` is a value that implements
`x2::CkptApp`.  Then call `run(&opts, inputs)`, which runs the loop until a
stop ends it.  `inputs` are more inputs of the loop.  The app stays reachable
as the reader's `app` field.

| `CkptApp` method  | gets                                                                    | may call on its `CkptCx` |
| ----------------- | ----------------------------------------------------------------------- | ------------------------ |
| `state(rec)`      | each record of the snapshot a resume reads back, before the first input |  |
| `input(cx, rec)`  | each input record, as a `Rec`                                           | `emit(out, msg)`, `checkpoint(self)`, `stop()`, `fail(err)` |
| `snap(cx)`        | nothing                                                                 | `publish_snap(msg)`, once per state record |
| `reset()`         | nothing, at the start of every resume; it empties the state             |  |
| `log(tag, attrs)` | the reader's log lines                                                  |  |

- `emit` and `publish_snap` take one whole frame, as `Client::publish` does:
  `x2::raw_record(data)` for raw bytes, or an encoded generated message such
  as an `x2gen::x2::KeyedMsg` for a keyed view's row.  `out` is an index into
  `outputs`, and `cx.stream()` names the input whose record `input` holds.
- An emit places a record on an output by how many the reader has emitted
  there.  So a restart that reads input again writes each record where it was,
  and the gateway drops the repeats.
- `checkpoint(self)` takes a checkpoint at the position of the record that
  `input` holds.  The reader calls `snap` at once, so the snapshot holds the
  state at the call.  An `x2.SnapReqMsg` in the input takes a checkpoint at
  its position.
- `checkpoint` and `emit` outside `input`, `publish_snap` outside `snap`, and
  an `out` past the outputs end the run with an `x2::CkptError`.  Its `tag` is
  lib_x2cli's name for the condition, and its `text` says what to change.
- `cx.stop()` asks the run to stop once the method returns.
  `Ckpt::stopper()` returns a `CkptStop`, whose `stop()` does the same from any
  thread.  SIGTERM and SIGINT stop every run of the process.
- A stop takes no checkpoint, and the reader takes none once it stops.  It
  waits for a checkpoint it took to reach the cut entry, syncs every stream it
  writes and leaves, and `run` returns.
- `cx.fail(err)` ends the run with `err`, and the reader takes no further
  checkpoint.  Restart the program to resume from the last checkpoint.
- `reset` returns true once it has emptied the state.  A reader whose `reset`
  does so resumes in place after a lost connection: the next login restores
  the last checkpoint and reads on from it.  The default `reset` returns
  false, and then a lost connection ends the run with an `x2::CkptError`.
- `log` gets `ckpt_cold_start`, `ckpt_resume`, `ckpt_take`, `ckpt_refused` and
  the rest, with their attributes as `(key, value)` pairs.  The default drops
  them.
- `cx.client()` returns the `Client`, for requests outside the checkpoint, such
  as a metric.
- The reader asks for no pubcredit.  Its inputs ride one partition, and `snap`
  writes the whole state in one call.  A reader runs once: a second `run`
  returns an error.
- As a native-api userproc, set `opts.proc = x2::proc_arg()`, as for any
  client.

```rust
struct Count(u64);

impl x2::CkptApp for Count {
    fn input(&mut self, cx: &mut x2::CkptCx<'_>, _rec: &x2::Rec<'_>) {
        self.0 += 1;
        cx.emit(0, &x2::raw_record(self.0.to_string().as_bytes()));
        if self.0.is_multiple_of(100) {
            cx.checkpoint(self);
        }
    }
    fn snap(&mut self, cx: &mut x2::CkptCx<'_>) {
        cx.publish_snap(&x2::raw_record(self.0.to_string().as_bytes()));
    }
    fn state(&mut self, rec: &x2::Rec<'_>) {
        self.0 = String::from_utf8_lossy(rec.data).parse().unwrap_or(0);
    }
    fn reset(&mut self) -> bool {
        self.0 = 0;
        true
    }
}

let mut ck = x2::Ckpt::new("/cut/count", "/x/count_state", &["/x/orders"], &["/x/count"], Count(0));
ck.run(&x2::Options::new("127.0.0.1:9100"), vec![])?;
```

[A checkpointing userproc in Rust](/txt/x2sdk/tutorials/ckpt-rs.md) walks
through [rs/x2/examples/counter.rs](/rs/x2/examples/counter.rs), a complete
reader.

### The x2cli library
<a href="#the-x2cli-library"></a>

`x2::x2cli::X2cli` is the protocol's rules as a state machine, the same in
every language, which the loop runs.  An app does not call it; a test or
another loop may.  It is made with a `Config`, and it takes calls: the app's
requests, the loop's reports (`dialed`, `lost`, `bad_frame`, `tick`) and each
gateway frame (`gateway`).  After every call the loop takes the `Output`: the
frames for the gateway, the orders to hang up and to dial, and the events.  The
source is [rs/x2/src/x2cli.rs](/rs/x2/src/x2cli.rs).
