## Tutorial 2: Writing and reading a stream
<a href="#tutorial-2-writing-and-reading-a-stream"></a>
In this tutorial you create a stream, write three lines to it and read them
back.  Then you create a directory of three streams, which is how X2 holds a
partitioned topic.  [Tutorial 1](/txt/x2sdk/tutorials/tut01.md) shows how to start and
stop the local instance.

The commands below are live.  `abt_md -tut` runs them in a sandbox when this page
is rebuilt, and the output shown is the output of that run.

### Starting the instance
<a href="#starting-the-instance"></a>
Start a fresh one-node instance in the background:

```
inline-command: x2sup -temp -daemon </dev/null >/dev/null
```

### Creating a stream
<a href="#creating-a-stream"></a>
A stream is a sequence of messages that only grows at its end.  Each message
has a position on the stream, its seq, and the first message is at seq 0.
`path -create` makes a stream at a path in the cluster's tree:

```
inline-command: echo 'path /public/hello -create' | x2cli
```

### Writing
<a href="#writing"></a>
`x2write` sends each line of its standard input to a stream as one message:

```
inline-command: printf 'first line\nsecond line\nthird line\n' | x2write /public/hello
```

`stream` shows what the stream now holds.  `nmsg` counts its messages and `size`
counts its bytes, headers included:

```
inline-command: echo 'stream /public/hello' | x2cli
from       perms  nmsg  size  id   path
x2txn-0-0  rw        3   119  1.6  /public/hello
```

### Reading
<a href="#reading"></a>
`x2read` prints the messages of a stream.  A range after `@` selects them by
seq, from the first seq up to the second, which is excluded.  `@0..3` reads all
three:

```
inline-command: x2read /public/hello@0..3
first line
second line
third line
```

`@1..2` reads one message, the one at seq 1:

```
inline-command: x2read /public/hello@1..2
second line
```

A range with no end, such as `@0..`, reads to the end of the stream and then
waits for more.  Run `x2read /public/hello@0..` in one terminal and `x2write
/public/hello` in another, and every line typed into the writer appears in the
reader.  Stop either one with Ctrl-C.

### A directory of streams
<a href="#a-directory-of-streams"></a>
`-npart` creates a directory with that many streams in it.  A Kafka topic with
three partitions is such a directory in X2:

```
inline-command: echo 'path /public/orders -create -npart:3' | x2cli
```

```
inline-command: echo 'ls /public/orders' | x2cli
from       flags  path           target  owner  comment
x2mon-0-0  srw    orders/part-0          anon
x2mon-0-0  srw    orders/part-1          anon
x2mon-0-0  srw    orders/part-2          anon
```

Each `part-N` is an ordinary stream.  `x2write` and `x2read` take its path the
same way they take `/public/hello`:

```
inline-command: echo 'order 1' | x2write /public/orders/part-1
```

```
inline-command: x2read /public/orders/part-1@0..1
order 1
```

### Stopping the instance
<a href="#stopping-the-instance"></a>
```
inline-command: echo 'runlevel -update -target:shutdown' | x2cli -r
from       runlevel  target
x2txn-0-0  service   shutdown
```

[Tutorial 3](/txt/x2sdk/tutorials/tut03.md) writes the same stream from a C++ program.
