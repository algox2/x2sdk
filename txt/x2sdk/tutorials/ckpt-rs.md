---
order: 16
---

## A checkpointing userproc in Rust
<a href="#a-checkpointing-userproc-in-rust"></a>

[Tutorial 4](/txt/x2sdk/tutorials/tut04.md) ran a reader inside the cluster,
stopped it in the middle of its input, and showed that it resumed from its
checkpoint.  That reader shipped with the SDK.  In this tutorial you read the
source of one and run it the same way.  The program is
[rs/x2/examples/counter.rs](/rs/x2/examples/counter.rs), about 80 lines of
Rust on the `rs/x2` client.  It reads a stream of numbers and keeps their count
and their sum.

### Before you start
<a href="#before-you-start"></a>

You need Rust 1.88 or newer, and a local X2 started as
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.  `sudo bin/x2sdk-prereq`
installs every toolchain of the SDK.  In the Docker image, a userproc starts
only under the seccomp profile that
[Userprocs in Docker](/txt/x2sdk/guides/local.md#userprocs-in-docker) gives.

Build the example from the `rs` directory, which holds the workspace.  The
binary goes to `build/cargo/release/examples/counter`:

```
$ (cd rs && cargo build --release --example counter)
```

### The streams
<a href="#the-streams"></a>

The counter reads one stream and writes two: its output, and the snapshot
stream that holds its checkpoints.  From the top directory, create the three,
and write ten numbers to the input:

```
$ printf 'path /public/numbers -create\npath /public/numbers_out -create\npath /public/numbers_state -create\n' | x2cli
$ seq 1 10 | x2write /public/numbers
```

### Running it in the cluster
<a href="#running-it-in-the-cluster"></a>

A userproc is a program that the cluster runs and restarts for you.
`userproc -create` records the command and starts it.  `--ckpt-every 4` asks
the counter for a checkpoint after every fourth input:

```
$ echo "userproc counter -t:native-api -create -cmd:'$PWD/build/cargo/release/examples/counter --ckpt-every 4'" | x2cli -r
```

The counter writes a line after every second input.  Read the first five
lines.  `x2read` waits until the fifth one exists:

```
$ x2read /public/numbers_out@0..5
n=2 sum=3
n=4 sum=10
n=6 sum=21
n=8 sum=36
n=10 sum=55
```

The snapshot stream holds the first checkpoint.  `x2.SnapInMsg` names how far
the input had been read, and the record after it is the counter's state, a
count of 4 and a sum of 10:

```
$ x2read /public/numbers_state@0..4
x2.SnapBegMsg  out_seq:2
x2.SnapInMsg  stream_id:1.6  seq:4
4 10
x2.SnapEndMsg
```

### Stopping it and starting it again
<a href="#stopping-it-and-starting-it-again"></a>

Stop the counter, write ten more numbers while it is away, and start it again:

```
$ echo 'userproc counter -stop' | x2cli -r
$ seq 11 20 | x2write /public/numbers
$ echo 'userproc counter -start' | x2cli -r
$ x2read /public/numbers_out@0..10
n=2 sum=3
n=4 sum=10
n=6 sum=21
n=8 sum=36
n=10 sum=55
n=12 sum=78
n=14 sum=105
n=16 sum=136
n=18 sum=171
n=20 sum=210
```

The counter stopped after ten inputs, and its last checkpoint was after eight.
The new process loaded the state of that checkpoint, a count of 8 and a sum of
36.  It read inputs 9 and 10 a second time and wrote `n=10 sum=55` again, at
the position that the line already held, and the cluster dropped that write as
a duplicate.  So the output holds each line once, as if the counter had never
stopped.

### The state and the input
<a href="#the-state-and-the-input"></a>

The rest of this page reads the source.  The counter's state is one struct:

```rust
struct Counter {
    n: u64,
    sum: u64,
    ckpt_every: u64,
}
```

A checkpoint reader is an `x2::Ckpt`, and the program gives it an app, a type
that implements `x2::CkptApp`.  The reader calls the app's `input` method once
for each input record, in order:

```rust
fn input(&mut self, cx: &mut CkptCx<'_>, rec: &Rec<'_>) {
    let text = String::from_utf8_lossy(rec.data);
    self.n += 1;
    self.sum = self
        .sum
        .saturating_add(text.trim().parse::<u64>().unwrap_or(0));
    if self.n.is_multiple_of(2) {
        let line = format!("n={} sum={}", self.n, self.sum);
        cx.emit(0, &x2::raw_record(line.as_bytes()));
    }
    if self.n.is_multiple_of(self.ckpt_every) {
        cx.checkpoint(self);
    }
}
```

`cx.emit(0, ...)` writes a record to the first output.  The app never chooses
the position of an output record.  The reader does, and it is what makes a
restart safe: a record written again after a restart goes to the position it
went to the first time.

For that to hold, the output must depend on the input alone.  `input` reads no
clock and no random number, so the same inputs give the same outputs in every
run.

### Taking a checkpoint
<a href="#taking-a-checkpoint"></a>

`cx.checkpoint(self)` takes a checkpoint now.  The reader calls the app's
`snap` method, which writes the whole state to the snapshot stream:

```rust
fn snap(&mut self, cx: &mut CkptCx<'_>) {
    let line = format!("{} {}", self.n, self.sum);
    cx.publish_snap(&x2::raw_record(line.as_bytes()));
}
```

The reader puts the `x2.SnapBegMsg`, `x2.SnapInMsg` and `x2.SnapEndMsg` records
around it, and then moves the cut, the entry under `/cut` that names the newest
checkpoint.  [checkpoint.md](/txt/x2/checkpoint.md) describes cuts and
snapshots.

### Resuming
<a href="#resuming"></a>

When the program starts, the reader asks the cut for the newest checkpoint.  It
calls `reset`, which empties the state, and then `state` once for each state
record of the snapshot:

```rust
fn state(&mut self, rec: &Rec<'_>) {
    let text = String::from_utf8_lossy(rec.data);
    let mut words = text.split(' ').map(|w| w.parse::<u64>().unwrap_or(0));
    self.n = words.next().unwrap_or(0);
    self.sum = words.next().unwrap_or(0);
}

fn reset(&mut self) -> bool {
    self.n = 0;
    self.sum = 0;
    true
}
```

Whatever `snap` writes, `state` reads back, so the two change together.  A
first run finds no checkpoint, so it starts with the empty state at the start
of the input.  The reader resumes the same way after a lost connection, with
no restart of the process.

### Main
<a href="#main"></a>

`main` names the cut, the snapshot stream, the inputs and the outputs, and
runs the reader:

```rust
let mut ck = Ckpt::new(
    &arg(&args, "--cut", "/cut/counter"),
    &arg(&args, "--snap", "/public/numbers_state"),
    &[&arg(&args, "--in", "/public/numbers")],
    &[&arg(&args, "--out", "/public/numbers_out")],
    app,
);
let mut opts = Options::new(&arg(&args, "--gw", ""));
opts.proc = x2::proc_arg();
match ck.run(&opts, vec![]) {
```

The cluster appends a `-proc:` argument to the command of a native-api
userproc.  `x2::proc_arg()` returns it, and with it the client attaches to the
gateway on the same node and needs no address.  The same binary runs outside
the cluster: give it `--gw $(x2cfg -gw)`, and it dials the gateway as the chat
room tutorials do.

### Cleaning up
<a href="#cleaning-up"></a>

```
$ echo 'userproc counter -del' | x2cli -r
```

### Where to go next
<a href="#where-to-go-next"></a>

- The [samples](/txt/x2sdk/getting-started.md#samples) are complete
  applications built on checkpoints: windows over event time, request and
  reply, change data capture and more.  Most are C++.
- The [support matrix](/txt/x2sdk/reference/languages.md) shows which languages
  have checkpoints today.
- The [Rust reference](/txt/x2sdk/reference/rs.md#checkpoint-reader) lists
  every method of `Ckpt`, `CkptApp` and `CkptCx`.
- [checkpoint.md](/txt/x2/checkpoint.md) explains which programs can be
  checkpointed, and what a cut holds.
