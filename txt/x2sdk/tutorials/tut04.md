## Tutorial 4: A reader that survives a restart
<a href="#tutorial-4-a-reader-that-survives-a-restart"></a>
A reader that keeps a running value, such as a count or a hash of everything it
has read, loses that value when its process stops.  Reading the input again
from the start brings the value back, but an input of a billion messages makes
that restart take hours.  A checkpoint stores the value together with the input
position that the value accounts for.  A restarted reader loads the value and
reads on from that position.

In this tutorial you run `samp_ckpt`, the smallest checkpointing reader that
ships with the SDK.  You stop it in the middle of its input, start it again,
and check that its output is the output of a run that never stopped.
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) shows how to start and stop the local
instance.

The commands below are live.  `abt_md -tut` runs them in a sandbox when this page
is rebuilt, and the output shown is the output of that run.

### Starting the instance
<a href="#starting-the-instance"></a>
```
inline-command: x2sup -temp -daemon </dev/null >/dev/null
```

### The streams
<a href="#the-streams"></a>
`samp_ckpt` reads one stream and writes two.  It keeps a hash of every input
message and a count of them, and it writes that pair to its output stream after
every second input.  It writes the same pair to a snapshot stream whenever it
takes a checkpoint.  Create the input, the output and the snapshot stream:

```
inline-command: printf 'path /public/clicks -create\npath /public/clicks_out -create\npath /public/clicks_state -create\n' | x2cli
```

Write ten messages to the input:

```
inline-command: seq 1 10 | x2write /public/clicks
```

### Running the reader in the cluster
<a href="#running-the-reader-in-the-cluster"></a>
A userproc is a program that the cluster runs and restarts for you.  A
native-api userproc talks to its gateway through shared memory on the same
node.  `userproc -create` records the program and starts it.  In the Docker
image, a userproc starts only under the seccomp profile that
[Userprocs in Docker](/txt/x2sdk/guides/local.md#userprocs-in-docker) gives.  Here
`-ckpt_every:4` asks for a checkpoint after every fourth input, and `-cut` names
the entry under `/cut` that points at the newest checkpoint:

```
inline-command: echo "userproc counter -t:native-api -create -cmd:'samp_ckpt -in:/public/clicks -out:/public/clicks_out -cut:/cut/counter -snap:/public/clicks_state -ckpt_every:4'" | x2cli -r
from       name     mode        state  target  parent    user  session  cwd  proc_id  pid  cmd  maxrestart  n_restart  backpressure  pending  confine     adopt_error  serve
x2txn-0-0  counter  native-api         start   x2gw-0-0                                         0                   0                         unconfined               N
```

Read the first five output messages.  `x2read` waits until the fifth one
exists, so the command returns once the reader has read all ten inputs:

```
inline-command: x2read /public/clicks_out@0..5
ams.SampCkptstate  hash:16628538912741132788  n_in:2
ams.SampCkptstate  hash:14119523948276707437  n_in:4
ams.SampCkptstate  hash:14579592372783100436  n_in:6
ams.SampCkptstate  hash:15914316774983829133  n_in:8
ams.SampCkptstate  hash:9293600749642623020  n_in:10
```

The snapshot stream holds one run of records per checkpoint.  The first run
brackets the state with `x2.SnapBegMsg` and `x2.SnapEndMsg`.  The
`x2.SnapInMsg` inside it names how far the input had been read, and the state is
the value after four inputs:

```
inline-command: x2read /public/clicks_state@0..4
x2.SnapBegMsg  out_seq:2
x2.SnapInMsg  stream_id:1.6  seq:4
ams.SampCkptstate  hash:14119523948276707437  n_in:4
x2.SnapEndMsg
```

### Stopping the reader and writing more input
<a href="#stopping-the-reader-and-writing-more-input"></a>
`-stop` takes the process away and keeps its definition:

```
inline-command: echo 'userproc counter -stop' | x2cli -r
```

The reader stopped after ten inputs, and its last checkpoint was after eight.
Write ten more messages while it is away:

```
inline-command: seq 11 20 | x2write /public/clicks
```

### Restarting from the checkpoint
<a href="#restarting-from-the-checkpoint"></a>
`-start` starts the process again under the same definition:

```
inline-command: echo 'userproc counter -start' | x2cli -r
```

The new process loads the state of the checkpoint after eight inputs.  It reads
inputs 9 and 10 a second time and writes the fifth output message again, under
the seq that the message holds already.  The gateway drops that write as a
duplicate.  The process then goes on with inputs 11 to 20:

```
inline-command: x2read /public/clicks_out@5..10
ams.SampCkptstate  hash:16103340741360593165  n_in:12
ams.SampCkptstate  hash:17275358846362730564  n_in:14
ams.SampCkptstate  hash:3232899146480333277  n_in:16
ams.SampCkptstate  hash:2464498048213017836  n_in:18
ams.SampCkptstate  hash:588963391764539044  n_in:20
```

The output stream holds ten messages, one per two inputs, with no duplicate:

```
inline-command: echo 'stream /public/clicks_out' | x2cli
from       perms  nmsg  size  id   path
x2txn-0-0  rw       10   985  1.7  /public/clicks_out
```

The hashes are the ones that a single run over all twenty inputs writes.  The
restart cost the reader two inputs of work.

### Stopping the instance
<a href="#stopping-the-instance"></a>
```
inline-command: echo 'runlevel -update -target:shutdown' | x2cli -r
from       runlevel  target
x2txn-0-0  service   shutdown
```

The source of `samp_ckpt` is `cpp/samp_ckpt/samp_ckpt.cpp`.  The checkpoint
itself is the work of `lib_x2cli`, and the program supplies three hooks: load one
state record, read one input record, and write the state when a checkpoint asks
for it.  [Checkpoints](/txt/x2/checkpoint.md) describes the mechanism.
