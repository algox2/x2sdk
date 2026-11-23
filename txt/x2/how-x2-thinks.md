## How X2 thinks
<a href="#how-x2-thinks"></a>

X2 is built around a handful of ideas. Once you see how they fit together, the rest of the system is pretty easy to guess. This page walks through each one and points you to the docs that go deeper. Read it after the first two [tutorials](/txt/x2sdk/getting-started.md), once you have started a local X2 and written and read a stream yourself.

### Everything is a stream, named by a path
<a href="#everything-is-a-stream-named-by-a-path"></a>

In X2, everything is a stream, the same way everything in Unix is a file. A stream is an append-only sequence of messages. Every message gets a position on its stream called its `seq`, starting at `0`, so `/public/orders@5` is the address of the sixth message on `/public/orders`.

All of your streams live in one tree rooted at `/`, alongside directories, links, and ACLs. We call X2 an operating system because you can interact with it like one: `x2cli` is a shell over that tree, where `ls`, `cd`, `path -create`, and `acl` work on paths the way their Unix cousins work on files ([paths](/txt/x2/path.md), [access control](/txt/x2/acl.md)).

Because the tree is the whole namespace, there is no separate topic or partition object to plan out. When you ran `path /public/orders -create -npart:3` in [Tutorial 2](/txt/x2sdk/tutorials/tut02.md), all you made was a directory with three streams in it, `part-0` to `part-2`. A Kafka topic at `/topic/orders` is just a stream or a directory of `part-N` streams at that path, or a link to one.

### Order is decided once
<a href="#order-is-decided-once"></a>

Distributed apps are usually hard to write because different services see the same inputs in different orders. X2 settles that order up front. Any number of producers can write to a stream at the same time, through any gateway. The cluster puts those messages into a single sequence, and every reader sees that exact order. Once a message is settled across the cluster, its `stream@seq` address never changes.

That shared order is what applications build on. Components don't call each other directly; they talk through streams. A matching engine reads orders and writes fills, and a clearing service reads the fills. Two copies of a deterministic program reading the same stream reach the same state, and a crashed component just replays the stream from where it left off to get right back where it was ([cut and checkpoint](/txt/x2/checkpoint.md)).

When several streams need one shared order across all of them, you put them in the same partition. A partition is itself a stream, and the streams embedded in it share its single sequence ([paths](/txt/x2/path.md#containers-by-path-and-by-embedding)).

### The cluster runs on its own streams
<a href="#the-cluster-runs-on-its-own-streams"></a>

There is no separate control plane on the side. When you run `path /public/hello -create` in `x2cli`, the client sends a request on `/sys/req`. Every cluster decision — creating a stream, assigning a partition, or changing a node's state — becomes a committed record on `/sys/cmd`, and the cluster applies `/sys/cmd` in order. Your command finishes once its record lands on `/sys/cmd`.

So inspecting the cluster is just reading a stream. The streams that control the cluster live under `/sys`, and you don't have to leave `x2cli` to look inside them: `read /sys/cmd@-5..` prints the last five commands the cluster ran, including the ones you just typed.

### Readers keep their place in streams too
<a href="#readers-keep-their-place-in-streams-too"></a>

A reader's progress is a position on each stream it reads. X2 records that progress as a cut — a message mapping each stream to a position — and points to it from an entry under `/cut` (or `/group/<id>/cut` for a Kafka consumer group). While an entry points at a cut, retention holds the messages at or above those positions so a stopped reader doesn't come back to missing history.

If your reader keeps state in memory, like running totals or an order book, replaying from `0` after a crash can take hours. Instead, the reader takes a checkpoint: it writes a snapshot of its state to a stream of its own, and records a cut that points to that snapshot alongside the input positions it accounts for. After a restart, it loads the snapshot and reads on from the cut, so it neither loses records nor counts them twice ([cut and checkpoint](/txt/x2/checkpoint.md), [Tutorial 4](/txt/x2sdk/tutorials/tut04.md)).

### Many protocols, one stream
<a href="#many-protocols-one-stream"></a>

X2 has a lot of entry points because we want to meet you where you are. A gateway speaks Kafka, Core NATS and JetStream, MQTT, Redis, Postgres logical replication, HTTP and WebSocket, and X2's native protocol. They all read and write the same streams underneath, so a consumer on one protocol reads what a producer wrote on another. You can point existing Kafka or NATS apps at an X2 gateway unchanged, and move to the X2 API when you need what only the native protocol offers ([supported protocols](/txt/x2/protocols.md)).

### Programs run outside the cluster or inside it
<a href="#programs-run-outside-the-cluster-or-inside-it"></a>

A client can run anywhere and reach the cluster through a gateway. The client libraries in this repo, and userland tools like `x2cli`, `x2read`, and `x2write`, are all ordinary clients.

When you want your code right next to the data without a network hop, you can run it inside the cluster as a userproc. The cluster starts the program for you, wires it to streams over shared memory, and can restart it after a crash. In the default text mode, any Unix command can read lines on `stdin` from one stream and write lines on `stdout` to another. When you need a full X2 client over shared memory, you run a `native-api` userproc, which is how the SDK's sample apps run ([userprocs](/txt/x2/userproc.md)).

### Where to go next
<a href="#where-to-go-next"></a>

[Architecture](/txt/x2/architecture.md) shows how a cluster puts these ideas to work, and [How X2 works](/txt/x2sdk/how-x2-works.md) lists every page that goes deeper into them.
