## pyx2 - Python extension module: an X2 client built on lib_x2cli
<a href="#pyx2"></a>
pyx2 is lib_x2cli loaded into a Python process.  A Python program that imports it
gets the C++ client library whole: the gateway list and policy, failover, reconnect
with re-open of every stream and read, pubcredit, payload schemas and field access,
the metric subscription, and native-api over shm.  The module offers one class,
`Connector`, and the objects its calls return.

### Building and importing
<a href="#building-and-importing"></a>
`abt pyx2 -build -install` builds `build/<cfg>/so/pyx2.so` and links it as
`lib/pyx2.so`.  The build reads Python's compile options from `pkg-config
python3`, so it needs the Python headers (`python3-dev` on Debian).  A host without
them drops the target with `abt.unavailable` naming the package.

The module builds against CPython's stable ABI from 3.10, so one `pyx2.so` loads
into any CPython 3.10 or later, whichever Python's headers built it.  Put `lib/` on
the path to import it:

```bash
PYTHONPATH=lib python3 -c 'import pyx2; print(pyx2.Connector.__doc__)'
```

### Connecting
<a href="#connecting"></a>
`Connector()` takes the arguments x2read takes, under the same names.  With no
arguments it connects to every gateway of the local instance that `$X2INITDIR`
names.

| argument       | x2read flag       | meaning |
| -------------- | ----------------- | ------- |
| `gw`           | `-gw`             | gateways and policy word, e.g. `1,2,lb` |
| `user`, `root` | `-user`, `-r`     | principal to authenticate as |
| `token`        | `-token`          | bearer token |
| `proc`         | `-proc`           | native-api userproc spec; connects over shm |
| `tls`          | `-tlsconf`        | TLS configuration to dial with |
| `retry`        | `-conn_max_retry` | passes over the gateway set per outage, default 6 |
| `backoff`      | `-conn_backoff`   | least time between two dials of a gateway, default 10 s |
| `hb`           | `-hb`             | ask the gateway for heartbeats |
| `hbtimeout`    | `-hbtimeout`      | idle-drop deadline sec to ask for with `hb`; 0 keeps the gateway's |
| `schema`       | `-schema`         | how payload schemas load: `none`, `lazy`, ... |
| `quiet`        | `-q`              | keep connect and disconnect lines off stderr, default on |
| `readbuf`      |                   | bytes the reads may hold untaken, default 256 MB |
| `in_`          | `-in`             | data directory the TLS configurations are read from, default `data` |
| `pubcredit`    |                   | follow the gateway's pubcredit, default on; off publishes blindly |

The constructor returns at once.  A request made before the login goes out with
it, so a program asks for its reads and writes and then waits on them.
`wait_connected(timeout)` waits for the login itself.

The reads share one connection, so records a program does not take pile up in
the process.  `readbuf` bounds them.  When the reads hold that many bytes no
Reader has taken, a Reader that waits for records of its own raises
`pyx2.Error` naming the reads that hold them, and `poll` returns at once.  Take
their records, close them, or raise `readbuf`.  A wait for a writer goes on, and
the reads may grow past the bound while it does.  A process holds one
`Connector`, because it holds one lib_x2cli.  After a `Connector` that failed
part way, a second one raises `pyx2.Error`; restart the process then.

### Reading
<a href="#reading"></a>
`read(spec, acklevel=1)` reads the streams `spec` names and returns a `Reader`.
`spec` is `name[@range]` or a key address, as x2read takes them:

| spec               | reads |
| ------------------ | ----- |
| `/a/b`             | from the beginning, then follows the stream |
| `/a/b@0..eof`      | what the stream holds at the open, then ends |
| `/a/b@eof..`       | records published after the open |
| `/a/b@eof-10..eof` | the last ten records |
| `/a/b[k]`          | the newest record of key `k` |
| `/a/b[a]..[m]`     | the newest record of each key from `a` up to `m`, `m` excluded |
| `/a/b[]`           | the newest record of every key |
| `/a/b:ix[5]..[9]`  | ids 5 through 8 of the declared index `ix` |
| `/a/b[k]@-3..`     | the newest three records of the history of `k` |

A key address reads the stream's keyed index, or the index that `:ix` names, in
key order.  A deleted key reads nothing.  The read asks for 256 keys at a time
and ends after the last key.  After a lost connection it asks for the page it
was reading again, so that page's records may arrive twice.

`wait_open(timeout)` waits for the open and returns each stream's eof then, as a
dict by stream name.  A read of `@eof..eof` reads nothing, so it is how a
program learns a stream's eof.

`extend(end)` raises the end of a range read of one stream, and fetches the
positions it adds.  A program that paces its reading opens an empty range and
extends it by each step its pace releases, so the gateway delivers at the pace.

Iterate a `Reader` for its records, or take a whole `Batch` at a time with
`next_batch(timeout)`, which returns `None` once the read has ended.  A `Batch` is a
sequence of `Rec`, and `Batch.data()` returns the body of every record as a list of
bytes without making a `Rec`.  A `Rec` has these attributes:

| attribute                | value |
| ------------------------ | ----- |
| `seq`, `part_seq`        | position on the stream, and in its partition |
| `seq_time`, `event_time` | sequencing time, and the message's event time (its `x2.EventTimeMsg`'s, else the publish time), ns since the epoch |
| `stream`, `stream_id`    | the stream's name and id |
| `data`                   | the body of the message: what the writer published |
| `msg`, `type`            | the framed x2 message, and its type |
| `nmsg`                   | the messages of the record that carried it, which share its header |
| `text()`                 | the message as x2read prints it |
| `field(path)`            | a field of a JSON, Avro or keyed message, or `None` |

A connector reads a stream once at a time: the gateway labels each record with its
stream alone.  A second read of a stream that another `Reader` is reading raises,
and closing the first frees the stream.

```python
import pyx2
c = pyx2.Connector()
for rec in c.read('/public/anon@0..eof'):
    print(rec.seq, rec.data)
```

### Writing
<a href="#writing"></a>
`write(path, mode='lane', ack=False)` opens a stream for publishing and returns a
`Writer`.  In `lane` mode many writers publish and the partition appender merges
them.  In `append` mode the writer numbers its records and the gateway drops a
repeat.

| call                        | publishes |
| --------------------------- | --------- |
| `publish(data)`             | bytes or str, as a raw message |
| `publish_json(text)`        | one JSON value, whose members `Rec.field` reads |
| `publish_keyed(key, value)` | a keyed record, as `x2write -payload:keyval` writes it; `None` deletes the key |
| `publish_msg(msg)`          | one framed x2 message, e.g. a `py/gen` codec's output |
| `flush(timeout)`            | waits until every record reached the cluster; returns the eof |

A publish costs a copy into the connection's buffer and no system call.  It waits
while the stream is not open, while the gateway's pubcredit is spent, and while the
buffers hold more than a megabyte.

With `ack=True`, the gateway answers each publish once the appender has placed
it.  The writer counts the answers in `nack` and the publishes still waiting in
`npending`.  `nreject` counts the publishes the gateway rejected, and `reason`
names the first rejection's reason.  A rejection fails the writer, so its next
call raises.  When the connection that the client logged in on drops, the
publishes waiting on it move to `nlost`.  The library places some streams on the
other gateways of the `gw` list, and a publish there whose connection drops
stays in `npending` unanswered.  So wait for the answers with a deadline: the gateway
answers every publish within its command deadline, `X2CMDDEADLINE`.  An acked
publish carries no position, so `ack` takes the `lane` mode alone.
`wait_credit` and `wait_out` are the seconds the writer's publishes waited for
pubcredit and for buffer room.

```python
import time
w = c.write('/public/orders', ack=True)
w.publish(b'BUY 100')
deadline = time.monotonic() + 15
while w.npending and time.monotonic() < deadline:
    c.poll(0.1)
print(w.nack, w.nreject, w.reason, w.nlost, w.npending)
```

### Creating streams and editing ACLs
<a href="#creating-streams-and-editing-acls"></a>
The Connector sends the `path` and `acl` commands that x2cli sends, and each call
returns once the cluster has answered.  A create of a name that exists succeeds,
so a program that may create creates its streams at every start.  A token that
only reads is refused even when the entry exists.

| call                                      | effect |
| ----------------------------------------- | ------ |
| `create_stream(path, timeout=None)`       | create the stream `path` |
| `create_dir(path, timeout=None)`          | create the directory `path` |
| `create_part(path, npart, timeout=None)`  | create the directory `path` holding `npart` partition streams |
| `acl_add(path, user, perm, timeout=None)` | set the rule of principal `user` on `path` to `perm` |
| `acl_del(path, user, timeout=None)`       | remove the rule of principal `user` from `path` |

- `perm` adds bits with `+` and takes them away with `-`, as `+rw` or `-c`.  A
  `%` in the `path` of `acl_add` or `acl_del` names every entry that the
  pattern matches.  A create takes `path` as written.
- `npart` is a u32.  A value outside 0..4294967295 raises `ValueError` before
  anything is sent.
- A refused command raises `pyx2.Error` with the command line, its status and
  the cluster's reason, as
  `path /sys/orders -create: status 401: path: permission denied: /sys`.
- A command whose connection drops before its answer raises `pyx2.Error`, since
  its effect is unknown.  Repeat a create; check an ACL edit before repeating it.

```python
c.create_part('/public/orders', 4, timeout=30)
c.acl_add('/public/orders', 'alice', '+r', timeout=30)
```

### Several reads at once
<a href="#several-reads-at-once"></a>
`poll(timeout)` runs the library until something arrives or `timeout` passes.  A
program that holds several readers polls, then drains each with `next_batch(0)`.
`fileno()` is the descriptor the library waits on, for an asyncio loop's
`add_reader`.

### Checkpoint reader
<a href="#checkpoint-reader"></a>
A checkpoint reader reads its inputs into a state, emits records on its outputs,
and writes the state down as a checkpoint now and then.  A restart resumes from
the last checkpoint with no input lost or read twice
([/txt/x2/checkpoint.md](/txt/x2/checkpoint.md)).  Make the `Connector` with
`cut`, the cut entry the checkpoints go under, `state`, the stream the snapshots
go to, and the `inputs` and `outputs` stream lists.  Then call
`ckpt_run(on_input, on_snap, on_state, on_reset=None)`, which runs until SIGTERM
stops it.

| callback        | gets                                                                    | may call |
| --------------- | ----------------------------------------------------------------------- | -------- |
| `on_state(rec)` | each record of the snapshot a resume reads back, before the first input |  |
| `on_input(rec)` | each input record, as a `Rec`                                           | an emit call, `checkpoint()` |
| `on_snap()`     | nothing                                                                 | `publish_snap(data)`, once per state record |
| `on_reset()`    | nothing, at the start of every resume; it empties the state             |  |

Output `out` is an index into `outputs`.  The emit calls write the record formats
that a `Writer` publishes:

| emit                            | record                | as `Writer` |
| ------------------------------- | --------------------- | ----------- |
| `emit(data, out=0)`             | raw bytes             | `publish` |
| `emit_json(text, out=0)`        | one JSON value        | `publish_json` |
| `emit_keyed(key, value, out=0)` | `value` under `key`   | `publish_keyed` |
| `emit_msg(msg, out=0)`          | one framed x2 message | `publish_msg` |

So a reader whose output is a keyed view emits each row with `emit_keyed`, and a
row's delete with `emit_keyed(key, None)`.  An emit places a record on an
output by how many the reader has emitted there, so a restart that reads input
again writes each record where it was, and the gateway drops the repeats.  An `x2.SnapReqMsg` in the input takes a checkpoint at its
position, and SIGTERM ends `ckpt_run` without one.  A callback that raises ends `ckpt_run` with its exception, and
the reader takes no further checkpoint, since the record it failed on was handed
over.  Restart the program.  It resumes from the last checkpoint, and `close`
sends what was published before the failure.  A callback runs inside a step of the
main loop, so every other call of the Connector, a Writer or a Reader raises
pyx2.Error there; the callback emits, publishes its snapshot and takes checkpoints.

A reader that loses its connection dials again within its `retry` budget.  With
`on_reset`, it resumes in place: `on_reset` empties the state, and the resume
restores the last checkpoint and reads on from it.  Without `on_reset`, the
reader cannot drop the state it already holds, so `ckpt_run` raises
`pyx2.Error`.  Restart the program to resume from the last checkpoint.
A Connector runs its reader once, so a second `ckpt_run` raises `pyx2.Error`.

```python
c = pyx2.Connector(root=True, cut='/cut/count', state='/x/count_state',
                   inputs=['/x/orders'], outputs=['/x/count'])
n = [0]
def on_input(rec):
    n[0] += 1
    c.emit(b'%d' % n[0])
def on_snap():
    c.publish_snap(b'%d' % n[0])
def on_state(rec):
    n[0] = int(rec.data)
def on_reset():
    n[0] = 0
c.ckpt_run(on_input, on_snap, on_state, on_reset)
```

### Errors
<a href="#errors"></a>
Every refusal raises `pyx2.Error` with the gateway's words: a stream that does not
exist, a right the principal lacks, a rejected publish.  A wait that runs out raises
`pyx2.Timeout`, a subclass.  When the library gives up reconnecting, every later
call raises `pyx2.Error`.

### Performance
<a href="#performance"></a>
On one local node, with 32-byte records:

| path                           | records per second |
| ------------------------------ | ------------------ |
| `Writer.publish`               | 3.5M |
| iterate a `Reader`, `rec.data` | 5.3M |
| `Batch.data()`                 | 21M |
| C++ `x2read -format:none`      | 23M |

### Caveats
<a href="#caveats"></a>
- The library runs on the thread that made the `Connector`, and only that thread
  may call it.  A call that waits releases the GIL, so other threads run meanwhile.
- The library's loop runs only inside a call.  A program that computes for longer
  than the heartbeat interval between calls loses its session, and the library
  reconnects.
- Records a lane writer published into an outage may be lost.  An append writer
  raises instead.
