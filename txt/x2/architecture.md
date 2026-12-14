## Architecture
<a href="#architecture"></a>

This page describes an X2 cluster from your application's point of view: what
you connect to, how your records get their order and durability, how the
cluster scales as your traffic grows, and what your clients see when a machine
goes down.  If you are new to streams, paths and cuts, read
[How X2 thinks](/txt/x2/how-x2-thinks.md) first.

### The parts of a cluster
<a href="#the-parts-of-a-cluster"></a>

An X2 cluster is a set of nodes.  Each node is one machine or one container
that fails and recovers as a unit.  On each node, one supervisor starts and
watches four server processes alongside any programs you ask the cluster to run:

| process | role |
| ------- | ---- |
| `x2sup` | starts the node's processes and runs your [userprocs](/txt/x2/userproc.md) |
| `x2gw`  | accepts client connections for every protocol |
| `x2txn` | puts records into a single sequence |
| `x2cmt` | writes records to disk and serves lookups by key |
| `x2mon` | collects node metrics and raises [alarms](/txt/x2/alarm.md) |

You will see these five names in `ps`, in cluster metrics and in alarm
messages when you operate a node.  Your application only ever connects to a
gateway (`x2gw`).

### Gateways
<a href="#gateways"></a>

Any client can connect to any gateway on any node to read or write any stream
in the cluster.  Every gateway speaks Kafka, Core NATS and JetStream, MQTT,
Redis, Postgres logical replication, HTTP, WebSocket and X2's native protocol
([supported protocols](/txt/x2/protocols.md)).  The gateway authenticates each
connection and checks every read and write against the path tree's access rules
([authentication](/txt/x2/auth.md), [access control](/txt/x2/acl.md)).

Because every gateway can serve every stream, a Kafka client sees each gateway
as a broker that leads every partition.  Your producers and consumers can use
whichever gateway they reach first instead of hunting for a partition leader.
Point `bootstrap.servers` at your gateways, and each client reads and writes
through the connection it already holds, even as you add nodes to the cluster.

### Why X2 separates what Kafka fuses
<a href="#why-x2-separates-what-kafka-fuses"></a>

A Kafka broker does three jobs inside one process: it holds client connections,
it orders the messages of the partitions it leads, and it writes those messages
to disk and serves every read of them.  Because one process does all three, the
three jobs have to scale together, and every consumer reading history from a
busy partition competes with new writes on that partition's leader.

X2 puts client connections, ordering and disk storage into separate processes so
you can scale each one for the load you actually have:

- When you add more clients or push more bandwidth to consumers, you add
  gateways.
- When you add more independent workloads, you spread their partitions'
  ordering across more nodes.
- When you retain more history or serve heavier replay and key-lookup traffic,
  you add disk capacity.

That split also keeps readers from getting in each other's way.  A consumer
replaying an hour of history leaves the readers at the live edge of the stream
undisturbed, and a hundred consumers reading the same popular stream can fan
out across all the gateways in the cluster.

### Streams and partitions
<a href="#streams-and-partitions"></a>

Every stream lives inside one partition ([paths](/txt/x2/path.md)).  The
partition is the unit the cluster places on a node, orders, retains on disk and
recovers after a failure.  All of the streams in the same partition share a
single sequence, so every reader sees their records interleaved in the exact
same order ([How X2 thinks](/txt/x2/how-x2-thinks.md#order-is-decided-once)).
Streams in different partitions are ordered independently, which lets the
cluster spread them across different nodes.

When you design your paths, group streams into one partition whenever a reader
needs to rely on the relative order of their records.  Put streams into
separate partitions when they carry unrelated work that you want to scale
across nodes.

### A write, end to end
<a href="#a-write-end-to-end"></a>

```
 producer                                           readers
    |                                                  ^
    | 1. publish                           deliver at  |
    v                                   chosen acklevel|
 +------+     +--------------------------------------------+
 | x2gw | --> | cluster:                                   |
 +------+     |   2. assign seq and timestamp (acklevel 1) |
              |   3. copy to a second node    (acklevel 2) |
              |   4. write to disk and update indexes      |
              +--------------------------------------------+
```

When a producer writes a record, the record moves through four stages in the
cluster.  Both the producer and each reader choose which stage a record must
reach before they act on it:

1. **Publish.**  Your producer sends a record to a stream through any gateway.
   On the native protocol, and on other protocols that carry producer sequence
   numbers, the gateway drops any duplicate that the connection has already
   sent ([idempotency](/txt/x2/idempotency.md)).
2. **Ordered.**  The cluster assigns the record its permanent `seq` on the
   stream and stamps it with the time.  One node holds the record at this
   point, which X2 calls `acklevel` 1.
3. **Held on two nodes.**  A second node receives the record, bringing it to
   `acklevel` 2.  From this point on, the record survives the loss of any
   single node.
4. **Stored on disk.**  The nodes that store the partition write the record to
   disk and update the stream's [indexes](/txt/x2/index.md).

How a producer hears back depends on the protocol you use.  A Kafka producer
with `acks=1` gets its reply at stage 2, while one with `acks=all` gets its
reply at stage 3.  On the native protocol, the gateway stays silent when a
write succeeds and sends a reply only when it refuses a write.  A native
producer that wants confirmation reads the stream back at the `acklevel` its
workflow needs ([data safety](/txt/x2/data-safety.md)).

### A read
<a href="#a-read"></a>

To read a stream, a client connects to any gateway — or attaches over shared
memory when running on a node as a userproc — and asks for the stream path, a
starting position, a stopping position and an `acklevel`.  The cluster delivers
the matching records in sequence order as each record reaches that `acklevel`.

One read API covers both live tailing and historical replay.  A reader that
starts at the end of a stream receives each new record as it arrives.  A reader
that starts earlier receives the stored records first and then continues into
new arrivals on the same request.  If a reader slows down, it falls behind at
its own pace while fast readers keep moving and the stream keeps every record
within its retention window.  When your application needs a point lookup on an
indexed stream, it can also read the latest record for a key straight from disk
([reading a key-value stream](/txt/x2/kvstream.md)).

### The control plane is a stream
<a href="#the-control-plane-is-a-stream"></a>

X2 runs without ZooKeeper or a separate metadata service.  Every fact about the
cluster — streams, partitions, users, ACLs and nodes — is written as a record
on `/sys/cmd`, and a change takes effect across the cluster once its record
lands there
([How X2 thinks](/txt/x2/how-x2-thinks.md#the-cluster-runs-on-its-own-streams)).

### Failure and recovery
<a href="#failure-and-recovery"></a>

When a node fails, the cluster records the loss on `/sys/cmd` and continues
ordering that node's partitions on surviving nodes.  Clients connected to
gateways on surviving nodes keep their connections open.  Clients that were
connected to the failed node's gateway reconnect to another gateway and resume
from their last position or [checkpoint](/txt/x2/checkpoint.md).

A gateway that crashes restarts on its node, and the node keeps its data and its
userprocs running.  The gateway's clients lose their connections and sessions,
reconnect to it or another gateway, and resume the same way.  A gateway that
crashes past its restart budget takes its node down.

What happens to in-flight records during a failover depends on the `acklevel`
they had reached before the node went down
([data safety](/txt/x2/data-safety.md)):

- Every record that reached `acklevel` 2 stays at its `stream@seq` address
  across the failure.  A reader at `acklevel` 2 continues reading without a gap
  or a rollback.
- A record that had only reached `acklevel` 1 on the lost node goes down with
  that node, and the surviving node that takes over the partition will assign
  that `seq` to a new record.
- If a reader at `acklevel` 1 has already consumed one of those lost records,
  the cluster stops that read immediately so the reader never builds state on a
  record that was replaced.  The supervisor restarts a userproc from its last
  checkpoint, while an external native client sees its read end with
  `Source_canceled` so it can rewind to a saved position.  Kafka, NATS and MQTT
  clients always read at the cluster's promised `acklevel`, where every
  delivered record is kept.

While a node loss leaves a stream with fewer copies than its promised
`acklevel`, the cluster continues to accept writes and raises the
`redundancy_low` [alarm](/txt/x2/alarm-code.md) until the node comes back or
you replace it.

### Where to go next
<a href="#where-to-go-next"></a>

- [How X2 thinks](/txt/x2/how-x2-thinks.md): streams, paths, cuts and userprocs.
- [How X2 works](/txt/x2sdk/how-x2-works.md): the full index of platform
  documentation.
- [Data safety](/txt/x2/data-safety.md) and
  [idempotency](/txt/x2/idempotency.md): `acklevel`, deduplication and failover
  guarantees.
- [Cut and checkpoint](/txt/x2/checkpoint.md): how a reader saves its place and
  state.
- [Supported protocols](/txt/x2/protocols.md) and
  [userprocs](/txt/x2/userproc.md): connecting external clients and running
  programs inside a node.
