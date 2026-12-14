## napix2 - Node-API addon: an X2 client built on lib_x2cli, run from libuv
<a href="#napix2"></a>
napix2 is lib_x2cli loaded into a Node process as a Node-API addon.  A Node
program that loads it gets the C++ client library: the gateway list and policy,
failover and reconnect, and native-api over shm.  It connects, publishes, reads,
runs a checkpoint reader and cluster commands, subscribes to metrics, and runs as
a native-api userproc, as pyx2 does
([/txt/so/pyx2/README.md](/txt/so/pyx2/README.md)).  The records and the waits
come from [lib_x2cli](/txt/lib/lib_x2cli/README.md#requests), which pyx2 shares.

### The package
<a href="#the-package"></a>
`ts/napix2` is the package `@algox2/x2`: `index.mjs` loads the addon and adds two
conveniences, and `index.d.mts` holds the types of every call, which TypeScript
reads for `index.mjs`.  A program installs it from the SDK with
`npm install <sdk>/ts/napix2`, and then imports `@algox2/x2`; or it imports
`ts/napix2/index.mjs` by its path.  The package takes Node 14.8 or later, as its
tools use top-level `await`; the addon alone loads in Node 12.22.

| Export                      | Effect |
| --------------------------- | ------ |
| `load(path)`                | The addon, loaded once per process |
| `records(reader, secs)`     | Iterate a Reader's records until a range read ends |
| `publishAll(writer, items)` | Publish an iterable, waiting for room when full |

- `load` takes PATH, else the `NAPIX2` environment variable, else `lib/napix2.so`
  two directories above the package, where the SDK and the build tree place it.
- `records` throws when SECS pass with no batch, so a caller tells a quiet stream
  from an ended one.

```js
import { load, records } from "@algox2/x2";
const x2 = load();
x2.connect({ gw: "127.0.0.1:7000" });
for await (const rec of records(x2.read("/public/prices@0..eof"))) {
    console.log(rec.seq, rec.data.toString());
}
await x2.close();
```

### Building and loading
<a href="#building-and-loading"></a>
`abt napix2 -build -install` builds `build/<cfg>/so/napix2.so` and links it as
`lib/napix2.so`.  The build compiles against the Node-API and libuv headers of
Node v24.21.0, vendored in `extern/node-api-v24.21.0`, at Node-API version 8, so
every Node from 12.22 on loads the file.  Node supplies the Node-API and libuv
symbols when it loads the addon.  A program loads it with `process.dlopen`:

```js
const mod = { exports: {} };
process.dlopen(mod, "lib/napix2.so");
const x2 = mod.exports;
```

### Connecting
<a href="#connecting"></a>
| Function              | Effect |
| --------------------- | ------ |
| `connect(opts)`       | Start the process's one connection; returns at once |
| `waitConnected(secs)` | Promise: true at the login, false at the timeout |
| `connected()`         | True while the client holds a logged-in session |
| `close(secs)`         | Leave once the writers drained; promise settles after |
| `write(path, opts)`   | Open PATH for publishing; returns a `Writer` |
| `read(spec, opts)`    | Read the streams SPEC names; returns a `Reader` |

- `connect` takes the options of x2read: `gw` (the gateways and their policy, as
  `-gw`; empty for the local instance's), `user`, `root` and `token`, `proc` (the
  `-proc` of a native-api userproc), `tls` (as `-tlsconf`), `quiet`, `in` (the
  directory of the tables the libraries read), and `retry` and `backoff` (the
  reconnect budget, as `-conn_max_retry` and `-conn_backoff`; 6 and 10 seconds).
  `cut`, `state`, `inputs` and `outputs` make a checkpoint reader.  A process holds one connector,
  since lib_x2cli is one instance per process; a second `connect` throws, and so
  does a `connect` after one that failed part way.  Restart the process then.
- `waitConnected` waits forever with no timeout, and rejects when the connection
  has ended for good.
- `close` sends what each writer holds before it leaves, for 1 second by default;
  at the timeout it leaves with the rest unsent.

```js
x2.connect({ gw: "127.0.0.1:7000" });
if (await x2.waitConnected(10)) {
    console.log("logged in");
}
await x2.close();
```

### Publishing
<a href="#publishing"></a>
`write(path, opts)` opens a stream and returns a `Writer`.  `opts.mode` is `lane`
(the default), where many writers publish and the partition appender merges them,
or `append`, where the writer numbers its records and the gateway drops a repeat.
`opts.ack` makes the gateway ack each publish, which `stats()` counts; it takes the
lane mode.

| Method                     | Effect |
| -------------------------- | ------ |
| `publish(data)`            | Publish a string or a Uint8Array as a raw message |
| `publishJson(text)`        | Publish one JSON value, whose members a reader reads by path |
| `publishKeyed(key, value)` | Publish a keyed record, which sets KEY; null deletes it |
| `publishMsg(bytes)`        | Publish one framed x2 message as it is |
| `ready(secs)`              | Promise: true once the writer drained, false at the timeout |
| `flush(secs)`              | Promise: the stream's eof (a BigInt) once every publish arrived |
| `stats()`                  | The writer's counters, in one object |
| `close()`                  | Close the stream; drops what is held |

- A publish never waits.  The writer holds it, and a step of the main loop sends
  it once the stream is open, the gateway's pubcredit admits it and the
  out-buffers have room.  As a Node stream's `write()` does, a publish returns
  false once the writer and the out-buffers hold a megabyte; `ready()` then
  resolves when they drained.
- `flush` and `ready` wait forever with no timeout, resolve false at the
  timeout, and reject when the writer fails or the connection ends.
- `stats()` returns `name`, `seq` (the position the next publish takes, a
  BigInt), `held` (bytes not sent yet), `nack`, `npending`, `nlost`, `nreject`,
  `reason`, and `waitCredit` and `waitOut` in seconds.
- A Writer that JavaScript drops sends what it holds, then closes its stream.
  Held publishes keep the process alive until they went out.

```js
const w = x2.write("/public/prices");
for (const tick of ticks) {
    if (!w.publishJson(JSON.stringify(tick))) {
        await w.ready();
    }
}
console.log("eof", await w.flush(30));
```

### Reading
<a href="#reading"></a>
`read(spec, opts)` reads the streams SPEC names, as x2read takes them: a bare name
reads from the beginning and follows the stream, `name@0..eof` reads what the
stream holds at the open and ends, `name@eof..` follows new records only, and
`name[key]` and the other key forms read by key.  `opts.acklevel` is the acklevel
the fetch asks for, 1 by default, 0 for the live edge.

| Method           | Effect |
| ---------------- | ------ |
| `next(secs)`     | Promise: the next batch, an array of records; null at the end |
| `waitOpen(secs)` | Promise: each stream the open answered with, and its eof |
| `extend(end)`    | Raise the end of a range read of one stream |
| `close()`        | End the read |

- A record is a plain object: `seq` and `partSeq`, its positions on the stream
  and its partition; `seqTime`, the sequencer's clock, and `eventTime`, the
  message's event time (its `x2.EventTimeMsg`'s, else the publish time), in
  nanoseconds; `stream`, the name of its stream; `type`, the
  message's type number; and `data`, a Buffer with the body a program reads: the
  data of a raw, text or JSON message, through a keyed, headers or event-time
  wrapper, else the whole message.  Positions and times are BigInts.
- `next` and `waitOpen` wait forever with no timeout, resolve false at the
  timeout, and reject when the read fails or the connection ends.
- The reads hold at most `readbuf` bytes, 256 MB, that no `next` took.  Past it
  the connection's input waits, and a `next` on a read that holds nothing rejects,
  naming the reads that hold the bytes: take their records or close them.
- A Reader that JavaScript drops ends its read.  A pending `next()` or
  `waitOpen()` keeps its Reader alive until it settles.

```js
const r = x2.read("/public/prices@0..eof");
for (let batch; (batch = await r.next()) !== null; ) {
    for (const rec of batch) {
        console.log(rec.seq, rec.data.toString());
    }
}
```

### Cluster commands and metrics
<a href="#cluster-commands-and-metrics"></a>
| Function                         | Effect |
| -------------------------------- | ------ |
| `createStream(path, secs)`       | Create the stream PATH |
| `createKeyedStream(path, secs)`  | Create the stream PATH with a keyed index |
| `createDir(path, secs)`          | Create the directory PATH |
| `createPart(path, npart, secs)`  | Create PATH with NPART partition streams |
| `aclAdd(path, user, perm, secs)` | Set USER's rule on PATH to PERM, as `+rw` or `-c` |
| `aclDel(path, user, secs)`       | Remove USER's rule from PATH |
| `subscribeMetric(regx, rate)`    | A `Reader` of the metrics whose names match REGX |

- Each command sends one command line, as x2cli sends it, and returns a promise:
  true when the command's status is 0, false at the timeout (none by default).
  It rejects with the line, the status and the error text of the command or of
  the gateway that refused it, when its connection dropped, and when the
  connection ended before it went out.  After a timeout, or a dropped connection,
  the command may still have run: its effect is unknown.
- A command made before the login goes out at it.
- `subscribeMetric` subscribes the process once, to every node of the gateway set,
  coalesced to RATE reports a second (1 by default).  Each record is one x2
  metric message; its `data` is the whole message, and its `stream` is null.

### A native-api userproc
<a href="#a-native-api-userproc"></a>
A Node program runs as a native-api userproc: x2sup starts its command with
`-proc:<spec>` appended, and the program passes the spec to `connect({proc})`, which
connects over the shm pair x2sup made.  Its stdout goes to the userproc's output
stream.

```js
const proc = process.argv.find((a) => a.startsWith("-proc:")).slice("-proc:".length);
x2.connect({ proc });
```

### Checkpoint reader
<a href="#checkpoint-reader"></a>
A checkpoint reader reads its inputs into a state, emits records on its outputs,
and writes the state down as a checkpoint, so a restart resumes from the last
checkpoint with no record lost or read twice.  `connect` makes one with `cut` (the
cut entry every resume asks for its cut), `state` (the stream the snapshots go to),
`inputs` and `outputs` (arrays of stream names; the emits number the outputs in
that order).

| Function                     | Effect |
| ---------------------------- | ------ |
| `ckptRun(callbacks)`         | Run the reader; promise settles when it stops or fails |
| `ckptStop()`                 | Stop the run, as a SIGTERM does |
| `emit(data, out)`            | Emit a raw record on output OUT, 0 by default |
| `emitJson(text, out)`        | Emit one JSON value |
| `emitKeyed(key, value, out)` | Emit a keyed record; null deletes KEY |
| `emitMsg(bytes, out)`        | Emit one framed x2 message |
| `publishSnap(data)`          | Publish one record of the state |
| `checkpoint()`               | Take a checkpoint now |

- `callbacks` holds `onInput(rec)`, which reads one input record and may emit and
  take a checkpoint; `onSnap()`, which publishes the state with `publishSnap`;
  `onState(rec)`, which restores one record of the state a resume reads back,
  before the first input; and `onReset()`, which empties the state.  With
  `onReset`, a reader that loses its connection resumes from its cut in the same
  process; without it, the loss ends the run.
- The library calls each callback inside a pass and goes on only once it
  returned, since it places each output record by how much input was read.  So a
  callback runs synchronously.  A callback that returns a promise, as an `async`
  function does, fails as one that throws, with a `napix2.ckpt` error.
- A callback that throws ends the run: `ckptRun` rejects with what it threw, and
  the reader takes no further checkpoint, since the record it failed on was
  handed over.  Restart the program; it resumes from the last checkpoint, and
  `close` sends what was published before the failure.
- An emit places a record on an output by how many the reader has emitted there,
  so a restart that reads input again writes each record where it was.
- napix2 keeps Node's own SIGINT handling; call `ckptStop()` from a
  `process.on("SIGTERM")` handler.  A stop takes no checkpoint.

```js
x2.connect({ gw, cut: "/cut/sum", state: "/public/sum-state",
             inputs: ["/public/ticks"], outputs: ["/public/sums"] });
let sum = 0;
process.on("SIGTERM", () => x2.ckptStop());
await x2.ckptRun({
    onInput(rec) { sum += Number(rec.data); x2.emit(String(sum)); },
    onSnap() { x2.publishSnap(String(sum)); },
    onState(rec) { sum = Number(rec.data); },
    onReset() { sum = 0; },
});
```

### The loop
<a href="#the-loop"></a>
No call blocks the JavaScript thread.  libuv runs lib_x2cli's main loop: the
addon watches algo_lib's descriptor with a `uv_poll` handle and keeps a
`uv_timer` at the loop's next wake time.  When either fires, the addon runs one
pass of the steps, whose last step, napix2's own in place of algo_lib's wait,
polls without waiting and records the next wake time; then it settles the
promises the pass decided.  JavaScript runs between passes, so it never sees the
tables while a step changes them; a checkpoint callback is the one exception,
and it may only emit, publish its snapshot and take checkpoints.  A call that
queues work for a step asks for the next pass, and the ask holds when a
promise's continuation makes it at the end of a pass.

The handles hold Node's event loop open only while a promise is pending, so a
program that waits on nothing exits as any Node program does.

### Errors
<a href="#errors"></a>
A wrong option or a refused call throws an `Error` whose message starts with a
tag: `napix2.arg`, `napix2.connector`, `napix2.writer`, `napix2.reader`,
`napix2.ckpt`, `napix2.loop`, `napix2.promise` or `napix2.thread`.  A cluster
command rejects with its command line, status and error text.  A
library error during a pass ends the connection, and each pending wait rejects
with the reason.

### Caveats
<a href="#caveats"></a>
- A timer deadline less than 1 ms ahead fires up to 1 ms late, since `uv_timer`
  counts whole milliseconds.  Socket and shm events wake the loop at once.
- Node-API is a stable interface, but libuv's ABI is not promised; the addon uses
  only `uv_poll` and `uv_timer`, which libuv 1.x keeps stable.
- A crash in the C++ code ends the Node process.
- The heartbeat goes out from a pass, and a pass runs only between JavaScript
  tasks.  A synchronous task that runs longer than the gateway's heartbeat
  timeout, about 10 seconds, stops the heartbeat, and the gateway drops the
  connection as silent.  The program then sees a lost connection: the library
  reconnects within its `retry` budget and opens its streams again, an acked
  writer counts its unanswered publishes in `nlost`, a command in flight rejects
  with its effect unknown, and a checkpoint run resumes in place with `onReset`
  and ends without it.  Split long work with `await`, or move it to a worker.
- A checkpoint callback runs inside a step.  Inside it, every call but `emit` and
  its forms, `publishSnap`, `checkpoint`, `ckptStop` and the reads `connected`
  and `stats` throws `napix2.ckpt`; pyx2 refuses the same calls.
