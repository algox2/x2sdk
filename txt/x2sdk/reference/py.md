## Python client reference
<a href="#python-client-reference"></a>

The pure-Python client of X2 lives in [/py/x2](/py/x2/__init__.py) and needs
only the standard library.  Put `py` on `PYTHONPATH`, since the package imports
its message codecs from the `gen` package beside it, then `import x2`.  For a
walk-through, see [A chat client in Python](/txt/x2sdk/tutorials/chat_py.md)
and its program, [py/examples/chat.py](/py/examples/chat.py).

| layer             | module                 | stability |
| ----------------- | ---------------------- | --------- |
| the x2cli library | `x2.x2cli`             | internal |
| the loop          | `x2.run`, `x2.aio.run` | the API |

`x2.x2cli` is the client protocol as a state machine with no IO, internal to
the SDK.  The loop runs it, together with the connection, the clock and the
app.

This client connects to a gateway's x2 port over TCP alone.  A Python userproc
uses [pyx2](/txt/so/pyx2/README.md), the C++ client loaded into Python, which
this page leaves out.

### The loop
<a href="#the-loop"></a>

`x2.run` is Python's event loop ([/py/x2/loop.py](/py/x2/loop.py)), which
[How X2 clients are built](/txt/x2sdk/README.md#apps-on-x2) explains.  One
thread runs it, and calls the app's handler with each event and each input's
function with its items.

```
import x2

class App:
    rid = None

    def handle(self, c, e):
        if isinstance(e, x2.AuthOk) and self.rid is None:
            self.rid = c.rid()
            c.open(self.rid, '/public/anon', 'lane')
        elif isinstance(e, x2.Opened) and not e.reopen:
            c.publish(e.sid, e.eof, [x2.raw(b'one'), x2.raw(b'two')])
            c.close_stream(e.sid)
        elif isinstance(e, x2.Closed):
            c.leave()

x2.run(x2.Options('127.0.0.1:9100'), App().handle)
```

`x2.run(opts, handler, inputs=())` runs the loop on the calling thread.
`handler(c, e)` takes the `Client` and each event.  `inputs` lists the inputs
([Inputs](#inputs)).  The x2cli library dials the first gateway at once.

`run` returns when the app left with `leave()`.  It raises the end reason when
the x2cli library ended for another reason ([Errors](#errors)).  An exception
that a handler or an input function raises ends the run: the loop leaves the
x2cli library, closes the connection, and `run` raises that exception.

`await x2.aio.run(opts, handler, inputs=())` is the same loop on the running
asyncio event loop.  It calls the handler and the input functions from asyncio
callbacks, so other tasks of the app run beside it.

Return from each function without waiting.  Work that must wait runs on
another thread or asyncio task, and reaches the loop through an `x2.queue`,
whose function runs on the loop.

| option           | default | what it sets |
| ---------------- | ------- | ------------ |
| `gw`             | `''`    | gateways to dial in turn: a comma list of `host:port`, or a list |
| `token`          | `None`  | bearer token; `None` logs in with no credentials |
| `hb`             | `True`  | heartbeats: one a second, and a drop after the silence the gateway granted (10 s by default) |
| `hbtimeout`      | `0`     | the gateway's idle drop to ask for, in seconds |
| `pubcredit`      | `True`  | ask for pubcredit ([Pubcredit](#pubcredit)) |
| `conn_max_retry` | `20`    | passes over the gateway list per outage |
| `conn_backoff`   | `0.5`   | least time between two dials of one gateway, in seconds |
| `conn_timeout`   | `5.0`   | time a dial has to answer, in seconds; 0 waits forever |
| `fsid`           | `None`  | 16-byte filesystem id the cluster must name; `None` takes the first |
| `proc_id`        | `None`  | a nonzero `ams.ProcId` for the app's request ids |
| `dialer`         | `None`  | for tests: makes each connection in place of `x2.dial_tcp` |

- `x2.Options` takes the options as keywords, with `gw` first.
- The time before the first login counts as an outage, so a cluster that is
  down ends the run once the passes run out.
- `dialer(addr)` takes a `(host, port)` and returns a socket that is connected
  or connecting.  It raises `OSError` for a dial that fails at once.

### The Client
<a href="#the-client"></a>

The handler and every input function get the `x2.Client`.  Its calls are valid
on the loop's thread alone, inside a handler or an input function, and raise
`RuntimeError` elsewhere.  Every request returns at once.  It returns `None`
when the x2cli library took it, and an `x2.Refusal` when it refused it.  The
answers arrive later as events.  The app picks the request id of each request
that carries one, with `rid()`, and the events that answer it carry that id.  A
stream is named by the stream id (`sid`) that an `Opened` gave.

| call                                                           | what it does                                         | answered by |
| -------------------------------------------------------------- | ---------------------------------------------------- | ----------- |
| `rid()`                                                        | a request id this run has not given out              | none |
| `open(rid, name, mode, replica)`                               | open every stream that `name` selects                | `Opened` each, then `OpenEnd` |
| `close_open(rid)`                                              | release the streams of open `rid`                    | `Closed` each |
| `fetch(rid, sid, beg, end, flags)`                             | read positions `[beg, end)` of `sid`                 | `Records`, `Gap`, `FetchEnd` |
| `abort(rid, text)`                                             | end fetch `rid`, or a watch from `send`              | `FetchEnd`, or `GwMsg` |
| `publish(sid, seq, records)`                                   | publish records from seqno `seq`                     | `Rejected` on refusal |
| `publish_ack(rid, sid, records)`                               | publish records that the gateway numbers             | `Acked` or `Rejected` |
| `sync(sid)`                                                    | ask where the stream ends, once sequenced            | `SyncEnd` |
| `close_stream(sid)`                                            | close one stream                                     | `Closed` |
| `send(msg)`                                                    | send one x2 message as it is                         | `GwMsg`, `GwError` |
| `request_id(rid)`                                              | the `x2.RequestId` of `rid`, for `send`              | none |
| `appmsg_register(text)`                                        | register an openacr layout                           | `Appmsg` |
| `metric_def(name, typ, unit, label)`                           | define a client metric, restated on each login       | `GwError` under its `request_id` |
| `metric_set(m, v)`, `metric_set_n(m, v, n)`, `metric_undef(m)` | set or retire a metric                               | none |
| `metric_settle_ask()`, `metric_settled()`                      | ask to hear the gateway handled every metric message | `GwMsg` |
| `appmsg_cluster_type(msg)`                                     | the cluster's type number of a message               | none |
| `pause(paused)`                                                | hold the gateway's input while `paused`              | none |
| `leave()`                                                      | end the x2cli library on purpose                     | `Disconnected`, `Ended` |

- `open` takes `mode` `'read'` (the default), `'lane'`, `'append'`, `'held'`,
  `'standby'` or an x2 `Openmode` value.  `replica` defaults to `'A'`.  The
  x2cli library opens each stream again after a lost connection, so open each
  stream once.
- `fetch` takes a stream, partition or lane id.  An `end` of `x2.TAIL`, the
  default, follows the live tail.  `flags` is an `x2.FetchFlags`, which
  `x2.fetch_flags(acklevel, hdronly)` builds.
- `publish` takes whole frames in a list, or back to back in one `bytes`, and
  puts record `i` at seqno `seq + i`.  `x2.raw(data)` makes the frame of one
  `x2.RawMsg` from plain bytes.
- `send` carries a query, a command, a watch, the watch rate or in-order
  delivery.  Send again on every `AuthOk` what belongs to the session.
- `pause` also stops the x2cli library from counting silence.
- `appmsg_register` takes the canonical text of one of the app's openacr
  layouts, which must already be on `/sys/schema`.  The client asks the cluster
  for the layout's type number, and asks again after a lost connection.  Then
  it sends each message of the layout under the cluster's number, and hands the
  app each record under the app's own.  Publish a message of the layout once
  its `Appmsg` came, since a publish before is refused.
- The x2cli library carries an open, a fetch, a sync and a close across a lost
  connection.  The answer to `publish_ack` dies with the connection.
- Every sync the x2cli library takes ends once, with `SyncEnd`.

A `Refusal` is the generated `x2_gen.Refusal`.  Its `why` is one of the
`Refusal_why_*` constants of `gen.x2_gen` ([Constants](#constants)), which
`x2_gen.Refusal_why_Print` names.  For a publish, `seq` is the first record
that did not go out, and the records before it went out.

#### Pubcredit
<a href="#pubcredit"></a>

With `pubcredit`, the gateway grants each connection a byte budget per
partition that it writes.  A publish that does not fit is refused with
`Refusal_why_no_room`, and the refusal's `seq` names the first record that did
not go out.  `PubRoom` then says when to publish again from that record.  So one
slow partition holds back its own streams and no others.

#### Writing after a lost connection
<a href="#writing-after-a-lost-connection"></a>

After a lost connection, the x2cli library dials again and opens each held
stream again.  A writer's open answers with a new `Opened`, whose `reopen` is
set and whose `eof` is what the cluster holds.  The producer publishes from
there.  An `eof` below the seqno past the producer's last record says that the
records in between never reached the stream.

- A producer that alone writes the stream owns its eof.  It publishes again what
  it holds from `eof` on, and the gateway drops a record below the eof, so each
  record lands once.
- A lane eof counts every writer of the stream.  A producer that shares the
  stream publishes on from `eof`, and the eof confirms none of its records.

A publish made while the writer is not open is refused with
`Refusal_why_not_open`.  The x2cli library keeps the write role's next
position: the eof of the answer, moved past every record sent since.  A publish
whose first record lies past it is refused with `Refusal_why_past_next`.

### Inputs
<a href="#inputs"></a>

An input hands the app items that arrive outside the loop.  The loop takes one
item at a time and calls the input's function with the `Client` and the item.
The events of the requests that the function makes reach the handler before the
loop takes the next item.

| input                          | what it hands the app |
| ------------------------------ | --------------------- |
| `x2.lines(f, on_line, on_end)` | each line of the file `f`, then its end |
| `x2.queue(fn)`                 | each item that any thread puts |

- `x2.lines` reads `f` on a thread of its own.  `on_line(c, line)` gets each
  line as `bytes` without its newline; a carriage return stays, and an empty
  line comes too.  `on_end(c, err)` comes once at the end of the file, with
  `err` `None`, or the `OSError` that ended the read.
- The thread of `x2.lines` stops reading while the input holds 1024 lines, so a
  large file streams through.
- `put(item)` of an `x2.queue` never blocks, and any thread may call it.  The
  loop calls `fn(c, item)` with each item.
- `hold(held=True)` of either input holds it while `held`, so the loop takes
  none of its items.  An app that waits for room or for a reopen holds its
  input, and the rest stays where it is.
- The loop takes no item while the connection holds 4 MiB of unsent bytes.

### Events
<a href="#events"></a>

Every event subclasses `x2.Event`, and printing one names its kind and fields.
A request id is an `int`, or `None` when the event answers no request.  A stream
id is an `int`, or `None` for the null id.

| event          | when it arrives                                        | what it carries |
| -------------- | ------------------------------------------------------ | --------------- |
| `AuthOk`       | each login, after a reconnect too                      | `user`, `clustername`, `acklevel`, `hbtimeout`, `addr` |
| `Opened`       | an open answered one stream                            | `rid`, `sid`, `eof`, `beg`, `part_beg`, `single`, `name`, `reopen`, `write` |
| `OpenEnd`      | an open ended, after its `GwError`s                    | `rid`, `retcode`, `text` |
| `Records`      | a fetch delivered one record                           | `rid`, `skip`, `txn` |
| `FetchEnd`     | a fetch ended                                          | `rid`, `retcode`, `text` |
| `Gap`          | `[beg, end)` of a fetch holds no record for its reader | `rid`, `sid`, `beg`, `end` |
| `SyncEnd`      | a sync ended                                           | `sid`, `eof`, `why`, `reason`, `text` |
| `WriteEnd`     | the gateway ended a write role                         | `rid`, `sid`, `why`, `closereason`, `reason`, `text` |
| `Closed`       | the app's close, or a preempt                          | `sid`, `reason` |
| `Acked`        | a publish with an ack landed                           | `rid`, `sid`, `beg`, `end` |
| `Rejected`     | the gateway refused a publish                          | `rid`, `sid`, `beg`, `reason` |
| `PubRoom`      | pubcredit has room again; publish on                   | `sid` |
| `Appmsg`       | a layout got its type number, or none                  | `sid`, `local_type`, `cluster_type`, `error` |
| `GwError`      | the gateway reported an error                          | `rid`, `sid`, `reason`, `text` |
| `GwMsg`        | an answer to what `send` sent                          | `msg` |
| `Disconnected` | the connection went                                    | `addr`, `error` |
| `Unreachable`  | each gateway failed once before login                  | `why`, `error` |
| `Ended`        | the x2cli library ended for good                       | `reason` |

- `AuthOk`: `user` is the principal, and `hbtimeout` is the idle drop that the
  gateway granted.  `addr` is the `(host, port)` that the loop dialed, which
  the loop adds outside the x2cli contract.
- `Opened`: a producer publishes from `eof`.  A reader starts at `beg` on the
  stream or `part_beg` on the partition, and `single` says `beg` names one
  message.  `sid` stays the same across reopens.  `reopen` says the open held
  the stream before this answer, and `write` says the answer is of the write
  role: the open's mode is not `'read'`.
- `Records`: `txn` is the whole `x2.Txnmsg` frame, and `skip` counts its
  leading messages that the fetch already delivered.  `messages(sid=None)`
  returns the rest as `x2.Rec` values, and iterating the event does the same.
- `FetchEnd`: `retcode` is 0 when the range was delivered, and 1 when an abort
  or a lost stream ended the fetch early.
- `SyncEnd`: `why` is `UASyncEndMsg_why_answered` with the stream's `eof`, or
  `_refused`, `_role_ended` or `_x2cli_ended`, with the gateway's `reason` and
  `text` when it gave them.
- `WriteEnd`: the write role of open `rid` ended without the app asking.
  `why` is `UAWriteEndMsg_why_closed`, a gateway close for the x2
  `Closereason` `closereason`, or `_refused`, a refused write reopen with
  `reason` and `text`.
- `Closed`: `reason` is an x2 `Closereason`.  `userreq` answers the app's
  close, and `preempted` is the gateway taking the stream.  Any other gateway
  close of a write role arrives as `WriteEnd`.
- `Rejected`: a refused publish with an ack carries its `rid`, with `beg` 0.  A
  refused sequenced record has `rid` `None` and its seqno in `beg`.
- `Appmsg`: it comes once for each layout.  `sid` is the layout's id, 16
  bytes, and `cluster_type` is 0 when the cluster gave the layout no number,
  and `error` then says why.
- `GwError`: `reason` is an x2 `Reason`, and `sid` names the stream that a
  refused read reopen drops.  A writer hears of a refused write reopen as
  `WriteEnd`.
- `Disconnected`: `addr` is the `(host, port)` of the connection, and `error`
  the socket's error text, empty when the gateway closed the connection or the
  client hung it up.  The x2cli library dials again on its own.
- `Unreachable`: it arrives at most once, and the x2cli library goes on
  dialing.  `why` names the last failure, `UAUnreachableMsg_why_dial`,
  `_timeout` or `_lost`, and `error` is the socket's error for it.
- `Ended`: `reason` is the x2 `Reason` that the x2cli library ended for
  ([Constants](#constants)).  `run` returns or raises after it.

#### Rec
<a href="#rec"></a>

A record may carry several messages, and `Records.messages` yields one `x2.Rec`
per message.  `seq` is the position on the stream, partition or lane that the
fetch reads, and `part_seq` the position on the partition, or `SEQ_NONE`.
`seq_time` is the time the cluster stamped.  `event_time` is the message's
event time: the one its `x2.EventTimeMsg` carries, which a Kafka producer
stamps on a CreateTime topic, else the record's publish time.  `payload` is the whole message, and `data` is the data of an
`x2.RawMsg`, or the whole payload otherwise.  `stream_id`, `src` and `epoch`
name the record's stream, its source node and the epoch that placed it.

### Creating streams and editing ACLs
<a href="#creating-streams-and-editing-acls"></a>

An `x2.Admin` creates path entries and edits their ACLs from the app
([/py/x2/admin.py](/py/x2/admin.py)).  Keep one in the app's state, and hand it
every event at the top of the handler.  `handle(e)` returns the commands that
the event ended.

| call                                  | what it does |
| ------------------------------------- | ------------ |
| `create_stream(c, rid, path)`         | creates the stream `path` |
| `create_dir(c, rid, path)`            | creates the directory `path` |
| `create_part(c, rid, path, npart)`    | creates the directory `path` with `npart` partition streams |
| `create_index(c, rid, addr, *fields)` | declares the index `addr`, `<stream>:<index>`, over each field |
| `acl_add(c, rid, path, user, perm)`   | sets the rule of `user` on `path` to `perm`, such as `+rw` |
| `acl_del(c, rid, path, user)`         | removes the rule of `user` from `path` |
| `handle(e)`                           | returns the list of `x2.AdminEnd` that `e` ended |

- Each call returns at once, with the client's refusal or None.  Take the
  request id `rid` from `c.rid()`, as for `open`.  A `rid` that names a
  command still in flight is refused with `in_use`.
- `create_part` raises `TypeError` for an `npart` that is not an int, and
  `ValueError` for one outside 0..4294967295, before anything is sent.
- An `x2.AdminEnd` holds `request_id` and `err`.  `err` is None when the
  cluster ran the command, and an `x2.AdminError` when it refused it.  The
  error holds `line`, `status` and `text`, the cluster's message.
- A lost connection ends every command in flight with an `x2.AdminLost`.  The
  command may have run.  Send it again after the next `AuthOk`.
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
of its own.  Each message class of the Python codec carries its layout's
canonical text as `OPENACR`.  `x2.LayoutStore(*texts)` publishes each layout
once the first login opens `/sys/schema`, waits for the commit, and registers
the layouts; each then reaches the app as an `Appmsg`. It waits for the commit with a fetch of its last record at the cluster's acklevel.
Writing `/sys/schema` takes an operator's grant.  When the gateway refuses the
store's open, the store registers the layouts that an operator stored, and the
refusal stays out of the app's events.  `x2.Schema()` loads
from `/sys/schema` the layout of each app message a read meets, and holds back
a record until the layout it needs arrives.  Hand both every event, the store
first, and act on the events they return:

```python
for e1 in store.handle(c, e):
    for e2 in schema.handle(c, e1):
        app.take(c, e2)
```

`schema.field(c, msg, path)` returns a `lib_x2cli_gen.Fieldval` of the field
at `path` of the message bytes `msg`: the value with its kind, or the reason
it is absent.  `x2.fieldval_text` prints it as `x2read.py -field` does.  A path
that starts with `@` reads a wrapper's own attribute, `@key` of a keyed
message or `@<name>` of a header.  A field of a JSON or Avro body reads as
unparsed.  [py/examples/appmsg.py](/py/examples/appmsg.py) stores the layout
of an order, declares an index over its user field with `Admin.create_index`,
and publishes and reads the orders.

### Checkpoint reader
<a href="#checkpoint-reader"></a>

A checkpoint reader reads its inputs into a state, emits records on its outputs,
and writes the state down as a checkpoint now and then.  A restart resumes from
the last checkpoint with no input lost or read twice
([/txt/x2/checkpoint.md](/txt/x2/checkpoint.md)).  `x2.Ckpt(cut, state, inputs,
outputs, log=None)` makes one ([/py/x2/ckpt.py](/py/x2/ckpt.py)): `cut` is the
cut entry the checkpoints go under, `state` the stream the snapshots go to, and
`inputs` and `outputs` are lists of stream names.  Then call
`run(opts, on_input, on_snap, on_state, on_reset=None, inputs=())`, which runs
the loop until `stop()` or SIGTERM stops it.  `inputs` are more inputs of the
loop.  Any thread may call `stop()`.  A run on the main thread also takes
SIGTERM, and puts the previous handler back when it returns.

| callback        | gets                                                                    | may call |
| --------------- | ----------------------------------------------------------------------- | -------- |
| `on_state(rec)` | each record of the snapshot a resume reads back, before the first input |  |
| `on_input(rec)` | each input record, as a `Rec`                                           | `emit(msg, out=0)`, `checkpoint()` |
| `on_snap()`     | nothing                                                                 | `publish_snap(msg)`, once per state record |
| `on_reset()`    | nothing, at the start of every resume; it empties the state             |  |

- `emit` and `publish_snap` take one whole frame, as `Client.publish` does:
  `x2.raw(data)` for raw bytes, or a generated message such as an
  `x2_gen.KeyedMsg` for a keyed view's row.  Output `out` is an index into
  `outputs`, and `stream` names the input whose record `on_input` holds.
- An emit places a record on an output by how many the reader has emitted
  there.  So a restart that reads input again writes each record where it was,
  and the gateway drops the repeats.
- `checkpoint()` and `emit` outside `on_input`, and `publish_snap` outside
  `on_snap`, raise `x2.CkptError`.  An `x2.SnapReqMsg` in the input takes a
  checkpoint at its position.
- A stop takes no checkpoint, and the reader takes none once it stops.  It
  waits for a checkpoint it took to reach the cut entry, syncs its outputs and
  leaves, and `run` returns.  A stop while the connection is down leaves at
  once, and the last cut the entry holds stands.
- A callback that raises ends `run` with its exception, and the reader takes no
  further checkpoint.  Restart the program to resume from the last checkpoint.
- With `on_reset`, a reader that loses its connection resumes in place:
  `on_reset` empties the state, and the next login restores the last
  checkpoint and reads on from it.  Without `on_reset`, a connection lost
  after the first login makes `run` raise `x2.CkptError`, and one lost before
  it is dialed again.
- `log(tag, attrs)` gets the reader's log lines: `ckpt_cold_start`,
  `ckpt_resume`, `ckpt_take`, `ckpt_refused` and the rest, with their
  attributes as `(key, value)` pairs.  pyx2 prints the same lines as
  `pyx2.<tag>`.
- The reader asks for no pubcredit.  Its inputs ride one partition, and
  `on_snap` writes the whole state in one call.

```python
ck = x2.Ckpt('/cut/count', '/x/count_state', ['/x/orders'], ['/x/count'])
n = [0]
def on_input(rec):
    n[0] += 1
    ck.emit(x2.raw(b'%d' % n[0]))
def on_snap():
    ck.publish_snap(x2.raw(b'%d' % n[0]))
def on_state(rec):
    n[0] = int(rec.data)
def on_reset():
    n[0] = 0
ck.run(x2.Options('127.0.0.1:9100', token=token), on_input, on_snap, on_state, on_reset)
```

### Constants
<a href="#constants"></a>

The values that a `Refusal` and an event's `why` take are constants of
`gen.x2_gen`, which `amc` generates from the schema with a print function for
each field, such as `x2_gen.Refusal_why_Print`.  A `Refusal`'s `why` takes
these:

| constant of `x2_gen`      | value | meaning |
| ------------------------- | ----- | ------- |
| `Refusal_why_not_running` | 1     | after `Ended` |
| `Refusal_why_not_open`    | 2     | no logged-in connection or open writer |
| `Refusal_why_unknown`     | 3     | names no held stream, open or fetch |
| `Refusal_why_no_room`     | 4     | pubcredit has no room |
| `Refusal_why_in_use`      | 5     | the id, the fetch's stream, or a sync or close is taken |
| `Refusal_why_reserved`    | 6     | the id or the message belongs to the x2cli library |
| `Refusal_why_read_only`   | 7     | a publish or sync with no write role |
| `Refusal_why_past_next`   | 8     | a publish past the write role's next position |
| `Refusal_why_unsettled`   | 9     | a publish of a message whose layout has no type number yet |

`SyncEnd.why` is `UASyncEndMsg_why_answered` (0), `_refused` (1),
`_role_ended` (2) or `_x2cli_ended` (3).  `WriteEnd.why` is
`UAWriteEndMsg_why_closed` (1) or `_refused` (2).  `Unreachable.why` is
`UAUnreachableMsg_why_dial` (0), `_timeout` (1) or `_lost` (2).  `x2.TAIL` and
`x2.SEQ_NONE`, the absent position, are both 2^64-1.  `x2.CONTRACT` is the
revision of the x2cli contract that the x2cli library keeps.

`Ended.reason` takes one of these x2 `Reason` values, which the `Reason_*`
constants of `gen.x2_gen` name:

| constant                     | value | the x2cli library ended because |
| ---------------------------- | ----- | ------------------------------- |
| `Reason_Success`             | 0     | the app left |
| `Reason_Unauthorized`        | 3     | the gateway refused the login |
| `Reason_Bad_signature`       | 5     | the gateway refuses this client's protocol version or signature |
| `Reason_Bad_filesystem`      | 6     | the cluster named another filesystem |
| `Reason_Gateway_unreachable` | 24    | the dial passes ran out |
| `Reason_Protocol_error`      | 25    | the gateway broke the protocol |

### Errors
<a href="#errors"></a>

`run` raises these exceptions, which [/py/x2/error.py](/py/x2/error.py) defines
and `x2` exports, when the x2cli library ends for a reason other than the app's
`leave()`.  Printing one gives `x2:`, its kind and its reason, and its `reason`
attribute holds the x2 `Reason`.

| exception   | what it means |
| ----------- | ------------- |
| `X2Error`   | the base of every failure the package reports |
| `Io`        | no gateway answered: the dial passes ran out |
| `Refused`   | the gateway refused the login |
| `Protocol`  | the gateway refused the client's protocol or serves another filesystem, or broke the protocol |
| `CkptError` | a checkpoint reader stopped over a checkpoint it must not take or restore |

- `Io` carries `addr`, the `(host, port)` that failed last, `error`, the
  socket's error text, and `dial`, which says the last failure was a dial.
- `Refused` also carries `event`, the event behind a refusal that an app raises
  itself, as the tools do.
- `CkptError` carries `tag`, lib_x2cli's name for the condition, such as
  `ckpt_input_part`, and its text says what to change.

`run` never raises `AdminError` or `AdminLost`, which also derive from
`X2Error`.  They arrive as the `err` of an `AdminEnd` that `Admin.handle`
returns, and their `reason` is None.
