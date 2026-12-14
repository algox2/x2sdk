## Data Safety
<a href="#data-safety"></a>

This file explains when X2 can lose data, what the cluster does to
prevent it, and what a user must understand to get the guarantee they
need.  The mechanisms described here are the acklevel — the count of
nodes that hold a message — and the rules that gate consumption and
durability on it, and the answer to each kind of write
([What a write acknowledgment promises](#what-a-write-acknowledgment-promises)).

### What the acklevel counts
<a href="#what-the-acklevel-counts"></a>

A producer writes a message through a gateway.  The cluster sequences the
message and keeps copies of it on several nodes.  A consumer anywhere reads the
sequenced stream through its local node.

The acklevel of a message is the number of distinct nodes that hold it.  A
message just sequenced exists on one node — acklevel 1.  Once a second node holds
it, the message is at acklevel 2.

Node count is the measure because a node is the failure domain: two
copies on one node die together, and a copy on disk promises nothing
a copy in RAM does not until the node holding it is a different one.

### What a write acknowledgment promises
<a href="#what-a-write-acknowledgment-promises"></a>

Each kind of write is answered at one acklevel.  No answer waits for a disk
flush; the acklevel counts nodes, and a copy in a node's memory counts.

| write                                       | answered when                      | a loss of one node after the answer |
| ------------------------------------------- | ---------------------------------- | ----------------------------------- |
| Kafka produce at `acks=all` (`-1`)          | acklevel 2: a second node holds it | loses no answered record |
| JetStream publish (the PubAck)              | acklevel 2: a second node holds it | loses no answered record |
| Kafka produce at `acks=1`                   | acklevel 1: sequenced              | can cancel the record |
| native `UGPubMsg`, MQTT QoS 1 or 2          | acklevel 1: sequenced              | can cancel the record |
| Kafka `acks=0`, native `Seqmsg`, MQTT QoS 0 | never                              | can cancel the record |

- On a cluster of one node, the acklevel 2 answers come at acklevel 1, the most
  that node can reach.
- A partition whose committers stand on fewer live nodes than the promise, after
  a recorded node loss, refuses `acks=all` with `NOT_ENOUGH_REPLICAS` before it
  sequences the record, and answers `NOT_ENOUGH_REPLICAS_AFTER_APPEND` for a
  record sequenced before the loss.  A JetStream publish gets
  `JSInsufficientResourcesErr` in both cases.  `acks=1` keeps writing, reads keep
  going on the copy that is left, `redundancy_low` is raised, and `part -addcmt`
  restores the second copy.
- A writer that needs a record to survive a node loss uses `acks=all`, or reads
  the record back at acklevel 2.
- Step `ackkill` of test `kafka.outage` kills the node that sequences a topic
  under `acks=all` load, and finds every answered record.

In Kafka terms, `min.insync.replicas` is 2, the nodes an `acks=all` answer waits
for, and a topic's `replication.factor` is `ncmt`, the disk copies of each
partition.  Metadata lists as a partition's replicas a broker on each node that
holds its records, the appender's and each committer's, and a broker in each
zone none of those covers, so a consumer reads in its own zone (protocols.md).
A node of no zone is a zone of its own, so an unzoned cluster lists a broker on
every node.  The list can be longer than the factor, and Kafka admin tools read
its length as the factor.

### The loss scenario
<a href="#the-loss-scenario"></a>

Consider a consumer reading at acklevel 1 — the live edge.  The cluster
sequences a message and the consumer reads it immediately, before any other node
holds it.  The consumer acts on the message: it fills an order, answers a
client, writes to an external system.  Then the node that sequenced the message
dies.  No surviving node holds the message, so the failover that recovers the
partition cancels it as unrecoverable history.  The external side effect now
rests on a message the cluster does not contain and will never replay.

The general statement: data is lost when an effect escapes the
cluster at an acklevel that does not survive the failures that then
occur.  The message itself was never the problem — its producer still
holds it and can resubmit; the problem is the consumed copy, because
consumption cannot be taken back.

The protection is to consume at acklevel 2 or higher.  A consumer reading at
acklevel 2 is shown a message only once two nodes hold it, so any single node
loss leaves a copy, the failover finds that copy, and the message survives
instead of being canceled.  Nothing the consumer acted on can be unsaid.
Delivery at acklevel 2 costs little time: a reader on the second node sees the
message the moment that node holds it, and a reader elsewhere follows within a
configurable delay of the order of a hundred microseconds.

### The command stream
<a href="#the-command-stream"></a>

Cluster decisions — stream creation, partition assignment, node state — travel
on /sys/cmd, and every node commits /sys/cmd.  The cluster never applies a
decision at acklevel 1, so the knowledge behind every applied decision survives
the node that produced it.  The result is that the cluster's own state is its
most redundant data, and recovery never depends on the survival of any one node.

### The effective acklevel
<a href="#the-effective-acklevel"></a>

A promise can outrun the cluster's ability to keep it.  When a node
dies, new messages cannot reach acklevel 2 until the cluster heals:
the stream's copies sit on one node fewer.  The effective acklevel of a
stream is the level its surviving copies can still enforce, and when it
falls below the promised level the cluster raises the redundancy_low
alarm — a major alarm, because the failure budget is spent: one more
loss can lose acked data.

A loss first appears as a suspicion.  While the loss is only suspected,
no guarantee weakens: a subscriber's read at acklevel 2 stops at the watermark of
what two nodes actually hold, because a partitioned minority must not decide
that the cluster shrank.  Once the cluster records the loss, new messages are
acked on the copies that can still exist.  The read proceeds at that
redundancy, and `redundancy_low` is the notice that the promise is running below
its level.  A message that reached acklevel 2 stays acked at every lower
redundancy, so nothing a consumer acted on can be unsaid.  The cluster's own
repair work proceeds at the effective level throughout, because recovery must not
stall waiting for the node whose loss it is repairing.

A suspected loss holds the writers too.  A txn keeps each record in its cache
until a settlement quorum of committer nodes stores it (stream settlement), so
a partition with as many committers as the promise stops its writers within one
band when one committer freezes.  `commit_stall` names that committer, and the
stall ends when it resumes, or when its supervisor restarts it past its
heartbeat timeout (60 seconds for x2cmt).  A dead committer's disk still holds
what it stored, so its last position counts: when its node is gone for good, the
stall ends when the operator removes the committer (`part -delcmt`), or when the
nodes recorded down leave fewer nodes up than the promise.
That stall is the price of the promise.  A partition with more committers than
the promise (three at acklevel 2) keeps publishing while one of them freezes.

What is already acked stays acked.  A message that reached acklevel 2
was acked at it, and reaching acklevel 2 is a fact no node loss can unsay: the
count includes the copies on the dead node's disk, so history acked
before the loss remains readable at acklevel 2 while the node is
down.  Only the level of new messages is limited by the failure.

### Where the copies sit
<a href="#where-the-copies-sit"></a>

By default a partition keeps its copies on nodes other than its home node, the
node that sequences it.  Take one node down.  A partition that lost a copy still
has the home node and the other copy's node holding every new record, and a
partition that lost its home node is taken over by a node that holds a copy, so
every partition keeps offering acklevel 2 to new writes through a single loss.

A cluster file gives each node a `zone:`, the failure domain of its host, such as
an availability zone.  A partition's copies go to distinct nodes first and then
to distinct zones, the home node's zone counted, so with `ncmt:2` and `cmthome`
off in three zones every zone holds every record, and with `cmthome` on the second
copy sits in another zone; either way the loss of a zone loses no answered record.
A node with no zone is a zone of its own, so a cluster without zones spreads its
copies over its nodes.  The zone is read where a copy is placed: at genesis, at
`part -create` and at `part -addcmt:any`; a placed copy stays where it is.

The topology's `cmthome` puts a partition's first disk copy on its home node
instead, and `part -addcmt:any` prefers the home node the same way.  Steady
state is unchanged: two disk copies, acklevel 2.  What changes is the failure
budget.  After one node loss the surviving copy of every affected partition
shares a node with the home, so those partitions accept new writes at acklevel 1
and raise redundancy_low until the node returns.  Set it where the interconnect
makes the extra copy expensive and running one loss at reduced redundancy is
acceptable.  On a multicast topology (`mc:Y`) each record is sent once whatever
the number of receivers, so `cmthome` adds no speed there and only reduces what
the cluster survives; leave it off.  It is `update:N`, fixed when the filesystem
is created (`topo -update` refuses it), so the choice is made at genesis, and
`part -addcmt:any` reads the value the filesystem was created with.

### Reading ahead of replication inside a partition
<a href="#reading-ahead-of-replication-inside-a-partition"></a>

A matcher reading an order log at acklevel 2 sees each order only after a
second node holds it.  Its trades go back into the same partition, and a
clearing system reading them at acklevel 2 waits for a second node again.  The
first wait buys clearing nothing, because clearing only needs to know that no
trade it reads rests on a canceled order.

Inside one partition that guarantee comes from the partition itself.  A trade
is sequenced after the order it was computed from, and a failover cancels a
suffix of the partition's log.  So a trade is canceled whenever the order it came
from is.  The cluster also drops a publish that was computed from a record that
has since been canceled, which catches a trade still in flight when the node
died.  The other escape is a reader whose state already holds canceled orders,
and the next section shows how the cluster restarts it.

That makes a reader below the promised acklevel safe to run, and fast.  On the
partition's home node it reads each record from memory, and its publish is sequenced
there directly, with no network hop.  What it gives up is continuity.  A
failover that cancels records it read restarts it from its last checkpoint.  It
takes no checkpoint of its own, so it resumes from the cut a twin at the
promised acklevel writes.
Run the two as a pair that co-appends one output stream under two replica tags:

```bash
userproc fast -t:native-api -create -cmd:'samp_meng -in:/ex/order -out:/ex/tape -cut:/cut/meng -snap:/ex/state -replica:A -acklevel:1'
userproc safe -t:native-api -create -cmd:'samp_meng -in:/ex/order -out:/ex/tape -cut:/cut/meng -snap:/ex/state -replica:B -ckpt_every:1000'
```

The fast replica writes almost every record of the tape, and the partition drops
the safe replica's copies.  After a failover the safe replica's records land
without a gap.  A reader outside the partition reads the tape at acklevel 2,
which also covers the orders each trade came from.  The speculation stays inside
one partition: two partitions fail over independently, so a hop to another
partition reads at the promised acklevel.

### Restarting a reader from its checkpoint
<a href="#restarting-a-reader-from-its-checkpoint"></a>

Take the matcher above, reading its order log at acklevel 1.  It has been
delivered orders up to position 1500 when the partition's home node dies, and the
failover cancels every order above 1400.  The new home node sequences other
orders at 1400 and up.  The matcher's book now holds a hundred orders no history
contains, and the next record it would read sits at a position it already
consumed.

The node that serves the read sees both halves of that: it delivered 1500, and
now the new record for 1400 arrives.  So the cluster detects a canceled read
where delivery happens, the same way for every reader.

The cluster ends the read at once, so the matcher is delivered none of the new
records.  The userproc's supervisor then kills the process and forks it again
from its last checkpoint.  The restart does not count against the userproc's
`-maxrestart` budget, since the failure was the cluster's.  An external client on
the native protocol has no supervisor, so its gateway ends its read and tells it
`Source_canceled`, and the client reads again from a position it trusts.  A
client of any other protocol, such as NATS, Kafka or MQTT, has no message that
could say this, so its gateway reads for it at the promised acklevel, where
nothing it is delivered can be canceled.

Only a failover that cancels records a reader was delivered restarts anyone.  A
graceful move cancels no record, and a restarted reader reads through the
boundary on a fresh read, so a reader is restarted once per such failover.  A
checkpoint is taken only at the promised acklevel, so the cut a reader resumes
from never names a canceled record.

### What the user decides
<a href="#what-the-user-decides"></a>

The acklevel is policy, chosen per read.  The choice trades latency
against what a failure may cost:

- acklevel 1 delivers at the live edge.  Below the cluster acklevel a
  message is still its producer's property: the producer holds it
  until acked and resubmits it after a failure, so nothing is lost
  from the producer's point of view — but a consumer's action at this
  level can rest on a message a node loss cancels.  Use it where an
  action is harmless to repeat or cheap to abandon: telemetry,
  metrics, monitoring views.
- acklevel 2 delivers what survives any single node loss.  Use it
  wherever the consumer's action escapes the cluster: order flow,
  fills, anything a downstream system will treat as a fact.

Two things must be understood to operate the system safely.  First,
the guarantee is counted in nodes: a cluster of one node can never
offer acklevel 2, and a cluster that has lost a node offers it again
only when the node returns or is replaced.  Second, redundancy_low is
the alarm that says the guarantee is running on its last copy —
respond to it as an urgent capacity problem, because until the
cluster heals, one more failure reaches acked data.
