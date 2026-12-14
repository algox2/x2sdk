## Operating a cluster without a window
<a href="#operating-a-cluster-without-a-window"></a>
Move a partition, drain a volume and take a node out of service while
producers keep writing.  Each move keeps every record a producer wrote, and
the cluster keeps answering writes during the move.  Each command below
needs root, or write on its `/sys/cap/<noun>` path.  Watch a move with the
alarms and metrics of [Monitoring a cluster](/txt/x2sdk/guides/monitoring.md).

### What a write's answer promises
<a href="#what-a-write-s-answer-promises"></a>
A Kafka produce at `acks=all` and a JetStream publish are answered once a
second node holds the record, so no single node loss takes back an answered
record.  Every other
write is answered while one node holds it, or not answered at all.
[What a write acknowledgment promises](/txt/x2/data-safety.md#what-a-write-acknowledgment-promises)
gives the whole table.

### Move a partition to another node
<a href="#move-a-partition-to-another-node"></a>
```bash
echo "part /sys/txn/part-1 -update -prefer:2" | x2cli -r
```

The partition's sequencer hands it to a txn on node 2: the old one closes its
epoch and the new one opens the next.  Writes queued during the handover land
in the new epoch.

### Drain a volume
<a href="#drain-a-volume"></a>
```bash
echo "storage %node-1:% -update -state:readonly" | x2cli -r
echo "storage %node-1:% -update -state:online" | x2cli -r
```

`readonly` stops the volume's committers taking new records.  The cluster
keeps answering writes through the partition's other copies, and readers keep
reading.  `storage_degraded` stands while the volume is drained.  `online`
returns the volume, and its committers copy what they missed from the peer
copies.

### Take a node out of service
<a href="#take-a-node-out-of-service"></a>
```bash
echo "node node-1 -update -state:stopping" | x2cli -r
```

`stopping` moves every partition the node sequences to the other nodes, and
then the node's supervisor exits.  A client connected to that node's gateway
loses its connection then and reconnects through another node's gateway; a
Kafka client finds the new leader from the cluster's metadata.  Start the node
again as it was started, such as with
`x2sup -initdir:<dir> -proc:<cluster>.x2sup-1-0`, and it rejoins.
`offline` takes the node down without the handover.

### Measured times
<a href="#measured-times"></a>
Step `gracefulmove` of test `node.lifecycle` runs each move on three nodes of one host over
unicast, with a producer writing 1000 records a second through the whole run,
and checks that the stream holds every record exactly once.  A time runs from
the command to the moment the test reads the state named.

| move                        | state reached                         | seconds |
| --------------------------- | ------------------------------------- | ------- |
| `part -update -prefer`      | the partition opens on the new node   | 0.02 |
| `storage -state:readonly`   | the volume reads readonly             | 1.0 |
| `storage -state:online`     | the copy reaches its peer copy        | 2.0 |
| `node -state:stopping`      | every partition opens on another node | 0.7 |
| `node -state:stopping`      | the node's supervisor exits           | 1.0 |
| node start after `stopping` | every node up, every partition open   | 10 |

- Times are from four runs of a release build on one host; each run gave the
  same figures within 0.01 seconds.
- A cluster of separate hosts adds the network round trips to each move.
