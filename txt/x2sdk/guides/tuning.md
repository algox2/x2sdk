## Tuning a cluster
<a href="#tuning-a-cluster"></a>

A cluster's performance has six angles: median latency, tail latency, throughput,
durability, recovery and cost.  A setting that moves one angle moves others, so
this guide gives, for each angle, the settings that move it, where each is set,
what it does, and how to measure the effect.  Measure each change as
[Measuring a cluster's performance](/txt/x2sdk/guides/performance.md) gives it,
on one deploy, against the same benchtest at the defaults, three runs a setting.

Every figure below names the cluster it was read on.  A figure from hardware
other than the AWS samples names that hardware; read it as the direction and
size of an effect, and measure it again on your own hosts.

### Where a setting lives
<a href="#where-a-setting-lives"></a>

| place            | when it applies                  | how to change it |
| ---------------- | -------------------------------- | ---------------- |
| the cluster file | the instance's first state       | a new instance |
| the topology     | at once, in every process        | `topo -update` |
| a partition      | at once, on the partitions named | `part` |
| the client       | each read or write               | the client's call |
| the host         | when the machine is made         | its type, `deploy.yml` |

- The cluster file is read when `x2fs -create` makes the instance
  ([Describing a cluster](/txt/x2sdk/guides/cluster.md)).  To change a value
  the topology cannot update, edit the file, check it with `x2topo -cfg:<cluster> -check`,
  make a new instance, and deploy it as a new cluster.
- `topo -update` applies an attribute to the running cluster
  ([topo](/txt/protocol/x2cmd/topo.md)); `maxpayload` alone waits for a
  restart of every node ([Size the record allowance](/txt/x2sdk/guides/cluster.md#size-the-record-allowance)).
  `topo -w` lists the attributes `-update` can set, with their values.
- `part -create` adds a partition, `part -addcmt` adds a copy to one,
  `part -update -retmb -retsec` sets one partition's retention, and
  `part -update -prefer` moves its sequencing to another node
  ([Operating a cluster without a window](/txt/x2sdk/guides/operate.md)).

Set a live attribute through the tunnel the deploy printed, as root:

```bash
x2() { X2INITDIR=temp/deploy/$cluster bin/x2cli -gw:127.0.0.1:21061 -env:$cluster -r; }
echo 'topo -w' | x2                          # the live attributes and their values
echo 'topo -update -ucdelayus:25' | x2       # change one
```

The settings, with the topology's default and what the AWS p samples
(`aws-amd64-4p`, `aws-arm64-4p`) set:

| setting       | default     | p samples   | where |
| ------------- | ----------- | ----------- | ----- |
| `ucdelayus`   | 0 us        | 0           | live |
| `cmtackus`    | 100 us      | 100         | live |
| `appendhbus`  | 1000 us     | 1000        | live |
| `holegraceus` | 100 us      | 100         | live |
| `backstopus`  | 500000 us   | 500000      | live |
| `autobatch`   | 8192 B      | 8192        | live |
| `fragbytes`   | 0           | 0           | live |
| `retmb`       | 0 MB        | 8000        | live, per partition |
| `retsec`      | 0 s         | 0           | live, per partition |
| `cmtsnapshot` | 0           | 0           | live |
| `maxpayload`  | 65536 B     | 1048576     | live, at a restart |
| `perf`        | N           | Y           | cluster file |
| `int` kind    | eth_unicast | eth_unicast | cluster file |
| `ext` kind    | kernel      | kernel      | cluster file |
| `npart`       | 8           | 8           | cluster file; `part -create` adds |
| `txnpernode`  | 1           | 2           | cluster file |
| `gwpernode`   | 1           | 4           | cluster file |
| `cmtpernode`  | 2           | 2           | cluster file |
| `ncmt`        | 2           | 3           | cluster file; `part -addcmt` adds |
| `rxcachemb`   | 6144 MB     | 12256       | cluster file |
| `sockbuf`     | 33554432 B  | 8388608     | cluster file |
| `cmtpacekb`   | 4096 KB     | 4096        | cluster file |
| `cmthome`     | N           | N           | cluster file |

The `int` kind is `kind` on the `int` network: `eth_unicast`, `eth_mcast` or
`ib_mcast`, which sets the topology's `nettype` and `mc`.  The `ext` kind is
`kind` on the `ext` network: the network stack the gateways serve clients on,
`kernel`, `vma` or `xlio`, which sets `netstack`.

### Reading the metrics
<a href="#reading-the-metrics"></a>

Each angle below ends with the metrics that show it: the metric's name, which
`metric` in x2cli shows ([metric](/txt/protocol/x2cmd/metric.md)), its
Prometheus series, and how to read it.
[Monitoring a cluster](/txt/x2sdk/guides/monitoring.md) says how to read both
views, and its [metric table](/txt/x2sdk/guides/monitoring.md#metric-table) and
[latency histograms](/txt/x2sdk/guides/monitoring.md#latency-histograms) list
every metric, with its type, unit, Prometheus family and labels.

```bash
echo 'metric %lat-gw_deliver-p99%' | x2      # one quantile of each gateway's delivery latency
echo 'metric %append_bytes%' | x2            # each sequencer's ingest
```

- An x2cli row names the object and the metric, such as
  `x2gw-0-3.lat-gw_deliver-p99`.  `vlast` is the last value; for a counter,
  `rate` is its movement over the last completed second, and `n` counts its
  updates, or for a bytes-and-messages counter its messages.
- In Prometheus a counter is `<family>_total`, a gauge is `<family>`, and a
  bytes-and-messages counter is `<family>_bytes_total` and
  `<family>_msgs_total` ([Series names](/txt/x2sdk/guides/monitoring.md#series-names));
  take a rate over the scrape interval.
- A latency histogram shows in x2cli as `<proc>.lat-<hist>-<q>` with `<q>` one
  of p50, p90, p99, p999, p9999, min, max, over the last completed second; in
  Prometheus it is the summary `x2_latency_seconds{proc,lathist,quantile}`,
  in seconds.  Read it per process; a quantile of one process does not add to
  another's.
- A per-partition metric, such as `cmt_lag` or `ret_hold`, shows only to a
  caller that may read the metrics; an anonymous scrape gets the cluster's
  totals alone ([Access to the full page](/txt/x2sdk/guides/monitoring.md#access-to-the-full-page)).

The histograms below time a record's path: `rx_arrive` on the txns, and
`gw_arrive` and `gw_deliver` on the gateways, count from the record's
sequencing; `store_write`, `store_sync` and `store_read` time one write, flush
and read of a committer's store
([Latency histograms](/txt/x2sdk/guides/monitoring.md#latency-histograms)).

### Median latency
<a href="#median-latency"></a>

A record's median latency is the path from a writer's send to a reader's
arrival with nothing queued: the gateway, the sequencer, the fabric between
nodes, and the reader's gateway.

**`ucdelayus`**, live.  On a unicast network (`int` kind `eth_unicast`), a node
sends a data record to each receiver in a datagram of its own, and packs the
records that follow into it up to the link's MTU.  `ucdelayus` is the longest a
partly filled datagram waits for more records; a full one goes at once, and 0
sends it at the end of the pass that filled it.  Control traffic never waits,
and a multicast network has no such wait.  At a low rate a datagram rarely
fills, so each record waits out the whole delay.  On `aws-amd64-4p`, at 1K
msg/s, a `ucdelayus` of 25 added 25 us to p50 at both levels
([The settings table](#the-settings-table)).

**`cmtackus`**, live.  A node that holds a copy of a record tells the others in
a quick heartbeat, and `cmtackus` is the least interval between two of a
holder's quick heartbeats; an advance after a quiet interval goes out at once.
A read at acklevel 2 waits for that news, so it can wait up to one `cmtackus`
more than a read at acklevel 1, unless the reader's own node holds a copy,
whose txn takes the record over shared memory.  A larger `cmtackus` sends fewer
heartbeats: on a four-node bare-metal cluster on InfiniBand (AMD EPYC 7702P
hosts), each txn handled 87K heartbeat messages a second at 100 and 23K at
1000, at about 1.5 us each.  On `aws-amd64-4p`, at 1K msg/s, a `cmtackus` of
1000 moved p50 less than three runs of one setting spread.

**`appendhbus`**, live: the same least interval for the heartbeats of the node
that appends a stream, whose emitted records already carry its progress.

Coming soon: the effect of `appendhbus` 1000 against 100 and 10000 on lat-ack_128_1k and lat-ack_128_50k at acklevels 1 and 2, three 300 s runs each on `aws-amd64-4p`.

**`perf`**, cluster file.  `perf: Y` takes every performance option the host
can pay for: processes spin rather than sleep, heaps sit on huge pages, and the
txn's cache is prefaulted.  A node whose host has
fewer cores than it needs runs as `perf: N` would, and its supervisor logs
`lib_x2.core_short` with the two counts.  Under `perf: N` a process that idles
sleeps, and the next record waits for it to wake.  The samples whose name ends
in p set `perf: Y`; `aws-amd64-4` keeps N
([The sample clusters](/txt/x2sdk/guides/deploy.md#the-sample-clusters)).

Coming soon: lat-ack_128_1k and lat-idle on `aws-amd64-4p` with `perf: N` against Y, three 300 s runs each.

**The network between nodes** (`int` kind), cluster file.  On the bare-metal
cluster above, whose nodes connect over both InfiniBand and Ethernet, the CI
benchtests read these p50/p99 in us, each the median of three passes at the
benchtest's own count:

| benchtest         | `ib_mcast` | `eth_mcast` | `eth_unicast` |
| ----------------- | ---------- | ----------- | ------------- |
| `lat-ack_128_1k`  | 35.8/75.8  | 52.2/79.9   | 54.3/160 |
| `lat-ack_128_50k` | 71.7/129   | 88.1/117    | 79.9/217 |
| `lat-idle`        | 62.5/88.1  | 67.6/92.2   | 52.2/143 |
| `lat-load_1m`     | 67.6/109   | 71.7/143    | 67.6/184 |
| `lat-load_10m`    | 109/336    | 125/418     | 129/467 |

Unicast keeps about the median of multicast and raises p99 by a tenth to
double it, since a node sends each copy to each receiver in turn.  The AWS
samples run `eth_unicast`.

**The network stack of the gateways** (`ext` kind), cluster file.  `kernel`
serves clients on the kernel's sockets.  `vma` (Mellanox VMA) and `xlio`
(NVIDIA XLIO) are kernel-bypass libraries for NVIDIA network cards; each takes
a 4000 MB buffer pool from the host's huge pages, and `xlio` adds hardware TLS
offload.

Coming soon: lat-ack_128_1k with the `ext` kind `kernel` against `xlio`, on hosts with a ConnectX card, three 300 s runs each.

**The host's interrupt moderation.**  `deploy.yml` runs `x2tune` on each host
at every run, just before it runs the node, and x2tune turns off adaptive rx interrupt
moderation on the node's ENA data interfaces and sets the rx delay to 0, so a
packet interrupts the host as soon as it lands; `x2tune` prints what it found,
such as adaptive with a 20 us delay.  The setting lasts until the host
reboots; run `deploy.yml` again after a reboot.  On the eks target the node
pod's init container `tune` runs the same x2tune at every start of the pod, a
reboot's included.

**The host's placement and clock.**  The AWS kit puts every machine of a
cluster in a cluster placement group inside a precision-time group, so the
machines sit close together on hardware with the AWS PTP reference clock.  A
latency timed between two hosts carries the offset of their clocks, about 15 us
RMS over NTP; one worker that both writes and reads carries none
([Clocks](/txt/x2sdk/guides/performance.md#clocks)).

**The reader's acklevel**, per read.  A read at acklevel 2 delivers a record
once a second node holds it ([Durability](#durability)).  On `aws-amd64-4p`,
level 2 added 8 to 13 us to p50 at the defaults: 72 against 80 us at 1K
msg/s, 100 against 113 us at 50K msg/s.

**Metrics.**  The p50 of [`gw_deliver`](/txt/x2sdk/guides/monitoring.md#latency-histograms) on the reader's gateway is the
cluster's share of a reader's median; [`rx_arrive`](/txt/x2sdk/guides/monitoring.md#latency-histograms) p50 on the txns shows the
fabric's share, and [`gw_arrive`](/txt/x2sdk/guides/monitoring.md#latency-histograms) p50 what the gateway adds before it writes.
A change of `ucdelayus` or `cmtackus` moves `gw_deliver` p50 by about the
change at a low rate; a level 2 read adds the time to the second copy to it.
[`clock_maxerror_ns`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_node_clock_maxerror_ns`, which Prometheus reads in seconds) is the error bound the host's
clock states, which a latency timed between two hosts can carry.

### Tail latency
<a href="#tail-latency"></a>

The tail is p99, p99.9 and the maximum: the records that queued behind other
work, waited for a lost datagram, or met a paused process.

**Load.**  A light stream's p99 and p99.9 grow with the load beside it while
its p50 holds; [Latency under load](/txt/x2sdk/guides/performance.md#latency-under-load)
gives the figures on `aws-amd64-4p` from 1K to 2M msg/s.

**Pauses of a node.**  In three of more than forty 300 s runs on
`aws-amd64-4p`, every writer on one node finished 0.24 to 0.27 s late, and the
run's maximum, and in two runs its p99.9, carry the pause.  The pause fell on a
different node each time.

**A restart over full stores.**  On `aws-amd64-4p`, after every node restarted
over stores already at `retmb`, `lat-load_1k` read p99 3.1 to 3.7 ms and p99.9
5.1 to 5.9 ms with p50 unchanged, against 143 and 193 us on the same cluster
started from its first state.

**Run-to-run spread at 50K msg/s.**  On `aws-amd64-4p`, the p99 of
`lat-ack_128_50k` fell into two groups, about 170 to 230 us and about 320 to
385 us, and the runs of every variant of the settings table fell on both sides.
Three runs a cell cannot tell whether a setting causes the upper group.

**`holegraceus` and `backstopus`**, live.  A txn that sees a gap in a partition
waits `holegraceus` (10 times that at the end of its cache) before it asks
another node for the missing record, and a node asks again after at most
`backstopus`.  A lost datagram therefore costs its records at least
`holegraceus`.

**`sockbuf`**, cluster file: the receive and send buffer of each socket between
nodes.  A burst that overruns it drops datagrams, and their readers recover the
records by asking for them.  The kernel caps the size at `net.core.rmem_max`
and `net.core.wmem_max`; 0 keeps the kernel's default.

**`rxcachemb`**, cluster file: the record cache of a node's txns, split evenly
among them, of which a node runs the share of its host's memory that x2topo
gives (`cachepct`).  A reader behind the cache reads from a committer's store,
whose reads cost more than a cache hit.

Coming soon: the p99 of a reader behind the cache against one at the live edge, with lat-ack_128_1k on `aws-amd64-4p`.

**Metrics.**  The p99, p999 and max of [`gw_deliver`](/txt/x2sdk/guides/monitoring.md#latency-histograms), [`gw_arrive`](/txt/x2sdk/guides/monitoring.md#latency-histograms) and
[`rx_arrive`](/txt/x2sdk/guides/monitoring.md#latency-histograms) show the tail at each process; a max that one node's processes
share, and the other nodes' do not, points at that node.
[`nonvoluntary_ctxt_switches`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_proc_nonvoluntary_ctxt_switches_total`) is a
process's preemptions: a rate above zero on a node's x2 processes means
something else ran on their cores.  [`store_sync`](/txt/x2sdk/guides/monitoring.md#latency-histograms) max on the committers shows a
volume's slow flushes.  [`gw_conn_congested`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_gw_conn_congested`) counts a
gateway's connections whose out buffer is past its high-water mark: a reader
that falls behind and queues behind itself.

### Throughput
<a href="#throughput"></a>

Throughput is the records and bytes a second the cluster takes and serves.
The processes that bound it are the sequencer of each partition (x2txn), the
committers that store each copy (x2cmt), and the gateways (x2gw).  On the
bare-metal cluster above, at 128 B records with a `maxpayload` of 990000, a
sequencer that only appended
took about 1.5M records a second, and one that also kept two backup copies
about 630K of its own; a committer spent about 2.7 us a record, so sixteen
committers bound the cluster near 3.5M records a second.

**`npart`**, cluster file, and `part -create`, live: the partition count,
placed round-robin over the nodes.  Each partition has one sequencer, the
first process to saturate under a committed write load, so more partitions
spread that work over more sequencers.

**`txnpernode`**, cluster file: the txns each node runs.  Partition P goes to
txn (P / nodes) mod `txnpernode` of its node, so more txns add rate only when
`npart` exceeds the node count.  On the bare-metal cluster above, 32
shared-memory writers spread over the four nodes wrote 128 B records to 64
streams on 16 partitions, and 16 readers on one node read them all: 1.7M msg/s
at `txnpernode: 1` and 5.5M at 4.  More txns send more heartbeats: 155K to 166K
heartbeat messages a second per sequencer at 4 against 23K to 32K at 1, in a
run of 3 KB records with four committers a node.

**`gwpernode`** and **`cmtpernode`**, cluster file: the gateways and the
committers each node runs.

Coming soon: ci-pub_gw_128 and ci-pub_cmt_3k on `aws-amd64-4p` at `gwpernode` 1, 2 and 4 and `cmtpernode` 1 and 2, three runs each.

**`autobatch`**, live.  A gateway packs a run of writes from one session to one
stream into one record, up to `autobatch` bytes rounded to whole fragments of
the link; 0 sends one message a record.  On the bare-metal cluster above, 16
TCP writers of 128 B records to 16 streams, each record stored twice, read
2.0M to 2.2M msg/s at 1200 bytes and 3.0M to 3.1M at 3900, one InfiniBand
frame.

**`maxpayload`**, live at a restart: the largest record a client may submit.
Each lane and cache chunk grows with it.  On a cluster on one development host,
at 128 B records, `maxpayload` 4096 read 508K msg/s, 65536 read 555K and
1048576 read 391K.  The p samples set 1048576 for OpenTelemetry batches
([Size the record allowance](/txt/x2sdk/guides/cluster.md#size-the-record-allowance)).

**`fragbytes`**, live: a record above this many bytes travels cut into
fragments; 0 lets the sending interface decide.

**`cmtpacekb`**, cluster file: the step, in KB, at which a committer starts the
writeback of what it wrote; 0 turns pacing off.  The right step follows the
device the volume sits on.

Coming soon: ci-pub_cmt_3k on `aws-amd64-4p` at `cmtpacekb` 0, 4096 and 16384, three runs each.

**The workers.**  A benchmark that moves more than one worker's network
carries needs more workers
([Throughput](/txt/x2sdk/guides/performance.md#throughput)).

**Metrics.**

- [`append_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_txn_append_bytes_total`, `x2_txn_append_msgs_total`) on each x2txn:
  the bytes and records a second each sequencer took.  A partition whose rate
  stops growing while others grow is its sequencer's limit; more `npart` or
  `txnpernode` spreads it.
- [`deliver_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_gw_deliver_bytes_total`) on each x2gw: what the
  gateways wrote to readers; [`cmt_write_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_cmt_write_bytes_total`) on
  each x2cmt: what the committers stored, about `ncmt` times the ingest.
- [`pps_allowance_exceeded`](/txt/x2sdk/guides/monitoring.md#metric-table), [`bw_in_allowance_exceeded`](/txt/x2sdk/guides/monitoring.md#metric-table) and
  [`bw_out_allowance_exceeded`](/txt/x2sdk/guides/monitoring.md#metric-table) on each node's network (`x2_intf_*_total{intf}`,
  on AWS ENA): a rate above zero means the instance's network allowance, not
  the cluster, bounds the run; a larger instance or more nodes lifts it.
- [`gw_produce_refused`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_gw_produce_refused_total{reason}`, x2cli
  `<gw>.refuse/<reason>`): writes a gateway refused; `toobig` is a record over
  `maxpayload`, `held` a partition whose storage is held.
- [`gw_conn_congested`](/txt/x2sdk/guides/monitoring.md#metric-table): readers slower than the rate; their own throughput is
  the limit.

### Durability
<a href="#durability"></a>

Durability is how many nodes hold a record before anyone sees it, and how much
history the stores keep.  The acklevel of a record is the number of nodes that
hold it, and no answer waits for a disk flush: a copy in a node's memory counts
([Data Safety](/txt/x2/data-safety.md)).

**The acklevel of a write and a read.**  A Kafka produce at `acks=all` and a
JetStream publish are answered once a second node holds the record; a Kafka
produce at `acks=1`, a native publish and MQTT QoS 1 and 2 once the record is
sequenced.  A reader chooses its acklevel per read: level 1 delivers at the live
edge, level 2 delivers what survives the loss of any one node, at the cost in
[Median latency](#median-latency).

**`ncmt`**, cluster file, and `part -addcmt`, live: the committers of each
partition, each storing one copy.  With as many committers as the promised level, a
committer that freezes stops the partition's writers within one band until it
resumes, or until its supervisor restarts it past its heartbeat timeout of 60
seconds.  With one more (three at level 2, as the p samples set) the partition
keeps taking writes while one committer freezes.

**Zones**, cluster file: a host's `zone:` names its failure domain, such as an
availability zone.  A partition's copies go to distinct nodes, then to distinct
zones, so with copies in three zones the loss of a zone loses no answered
record.  `cmthome: Y` puts the first copy on the node that sequences the
partition, so one node loss leaves the partition writing at acklevel 1.

**`rampart`**, cluster file: a pattern over partition numbers whose partitions
keep no committer and hold their records in memory alone.

**Retention**, `retmb` and `retsec`, live for the topology or one partition: the
megabytes and the seconds of committed records each partition's store keeps;
the oldest go first.  x2topo, `topo -update` and `part -create` refuse a
retention whose stores do not fit their volumes: each store grows to `retmb`,
plus the cuts a principal holds (`maxholdmb`, `retmb` when 0), plus what a
lagging copy holds back (`cmtfloormb`), plus one storage file (`cmtsegmb`), and
a volume's share of the node's stores must stay within 80% of it.  `retmb: 0`
keeps every record, so it is refused once a volume states its size.  On
`aws-amd64-4p` at 2M msg/s of 128 B records, each of the 8 partitions took
about 32 MB/s and reached `retmb` 8000 in about four minutes.

**`cmtsnapshot`** and **`cmtsnapshotms`**, live: the commits between a store's
durable checkpoints, and the most milliseconds a commit waits for a checkpoint
that covers it.

Coming soon: what `cmtsnapshot` and `cmtsnapshotms` cost in throughput and in a committer's restart time, with ci-pub_cmt_3k on `aws-amd64-4p`.

**Metrics.**  [`cmt_lag`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_cmt_lag{part}`, x2cli
`<txn>./sys/txn/part-N.cmt_lag`) is, per partition, the records between the
end of the partition and its slowest committer; it stays near zero while every
copy keeps up, and a growing value is a copy falling behind.  [`store_sync`](/txt/x2sdk/guides/monitoring.md#latency-histograms) on
the committers times each flush to the volume.  [`storage_used_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) and
[`storage_avail_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) per volume show what the stores hold against what is
free; [`storage_online`](/txt/x2sdk/guides/monitoring.md#metric-table) is 1 while a volume takes commits.  [`ret_hold`](/txt/x2sdk/guides/monitoring.md#metric-table) is 1
while a cut holds a store over its retention, and [`ret_forfeit`](/txt/x2sdk/guides/monitoring.md#metric-table) 1 while the
partition trims past a copy that lagged past `cmtfloormb`.

### Recovery
<a href="#recovery"></a>

Recovery is the time the cluster takes to serve every partition again after a
node stops or a partition moves, and the time a copy takes to catch up.

On three nodes of one host, with a writer at 1000 records a second, a
partition move opened on its new node in 0.02 s, a node taken out of service
moved its partitions in 0.7 s, and a node started again had every partition
open in 10 s ([Measured times](/txt/x2sdk/guides/operate.md#measured-times)).
A cluster of separate hosts adds the network's round trips to each move.

A copy that falls behind, or a volume returned to service, catches up by
reading its peers' stores.  An EBS gp3 volume serves 3000 operations a second
at its baseline, and a committer reads a run of consecutive records, up to
1 MB, in one read, so a catch-up of 128 B records proceeds at about 200K
records a second, about a minute for a band of 10M records.

**`cmtfloormb`**, cluster file: how many MB past the retention a lagging copy
may hold back the others' trimming; 0 sets no bound.

**`holegraceus` and `backstopus`** set how soon a node asks again for records
it missed ([Tail latency](#tail-latency)).

Coming soon: the time `aws-amd64-4p` takes to serve every partition after `node -state:offline` under lat-load_100k, and how `backstopus` and `holegraceus` move it.

**Metrics.**  [`node_online`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_node_online`) and [`storage_online`](/txt/x2sdk/guides/monitoring.md#metric-table)
(`x2_storage_online`) turn 0 and back to 1 with a node and a volume; the time
between is the outage.  [`elect_reach`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_mon_elect_reach`) is the electors a
monitor reaches.  A copy catching up shows as its partition's [`cmt_lag`](/txt/x2sdk/guides/monitoring.md#metric-table)
falling to zero; [`cmt_read_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_cmt_read_bytes_total`) and [`seg_read`](/txt/x2sdk/guides/monitoring.md#metric-table)
(`x2_cmt_seg_read_total`) are what the peers' stores serve it.  While reads coalesce,
`seg_read` stays about two orders below the records served.

### Cost
<a href="#cost"></a>

A cluster's cost is its hosts, its volumes and its network.  `aws-amd64-4`
runs four c7a.xlarge hosts (4 cores, 8 GB) with `perf: N`: its nodes share cores and take
memory as they fill.  `aws-amd64-4p` runs four r8a.4xlarge hosts (16 cores,
128 GB) with `perf: Y`, each node taking about 36 GB and the cores the host
does not keep for its system.  With four times the cores and sixteen times the
memory a host, the p sample moved 1.2 to 2.9 times the MB/s on the CI
benchtests, and the 3K tests on `aws-amd64-4` stop at its one worker's network
([Throughput](/txt/x2sdk/guides/performance.md#throughput)).

The volumes cost by size and by the IOPS and MB/s they are provisioned for.  A
store's writes are sequential and large, and a catch-up's reads coalesce, so
the MB/s of a volume bounds both before its IOPS do.

The host type, the node count and the drives set what a cluster costs;
[Sizing a cluster](/txt/x2sdk/guides/sizing.md) picks them from a workload.

Coming soon: the latency of lat-ack_128_1k and lat-load_100k on `aws-amd64-4` against `aws-amd64-4p`, three 300 s runs each.

**Metrics.**  [`vmrss_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) and [`hugetlb_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) (`x2_proc_vmrss_bytes`,
`x2_proc_hugetlb_bytes`) per process and [`mem_avail_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table)
(`x2_node_mem_avail_bytes`) per node show the memory a node uses and has left;
[`storage_used_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) against [`storage_avail_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) the volume a retention
needs.  The allowance counters of [Throughput](#throughput) say whether a
smaller instance's network would bound the load.

### The settings table
<a href="#the-settings-table"></a>

What each setting costs on `aws-amd64-4p` with the bench `aws-amd64-4p-pub`, in
us from a writer's send to a reader's arrival.  The benchtests `lat-ack_128_1k`
and `lat-ack_128_50k` run one paced, acked writer of 128 B records, at 1K and
50K msg/s, and one reader, both on worker `w1`; the
level of each column is the acklevel the reader fetches at.  The nodes and the worker ran the
native runtime, from the release's `x2sdk-full` tarball, on a cluster started
from its genesis.  Each run lasts 300 s: `nmsg` is
300K at 1K msg/s and 15M at 50K msg/s.  Each cell is the median of three runs,
p50/p99/p99.9:

| variant                     | 1K, level 1 | 1K, level 2 | 50K, level 1 | 50K, level 2 |
| --------------------------- | ----------- | ----------- | ------------ | ------------ |
| defaults (0, 100)           | 72/143/209  | 80/135/176  | 100/168/201  | 113/193/258 |
| ucdelayus 25                | 96/143/225  | 104/160/217 | 100/352/352  | 113/233/303 |
| cmtackus 1000               | 72/135/176  | 76/135/193  | 96/352/369   | 100/319/352 |
| ucdelayus 25, cmtackus 1000 | 96/152/233  | 100/152/242 | 100/369/418  | 104/193/258 |

Every run's writer got an ack for each record it sent, at the paced rate.  At
1K msg/s, a `ucdelayus` of 25 adds about 25 us to p50 at both levels, more than
three runs of one variant spread.  Its effect on p99 and p99.9, and every effect
of a `cmtackus` of 1000, stays within that spread.  At 50K msg/s, a run's p99
was either about 170 to 230 us or about 320 to 385 us, and the runs of each
variant fell on both sides, so three runs tell no variant apart from another
there.

To reproduce the table, open the tunnel that the deploy printed for the first
node, and set each variant through it:

```bash
ssh -o UserKnownHostsFile=temp/deploy/$cluster/known_hosts -o StrictHostKeyChecking=yes \
  -f -N -L 127.0.0.1:21061:<ctrl address>:21061 ubuntu@<address>
x2() { X2INITDIR=temp/deploy/$cluster bin/x2cli -gw:127.0.0.1:21061 -env:$cluster -r; }
echo 'topo -update -ucdelayus:0 -cmtackus:100' | x2     # defaults
echo 'topo -update -ucdelayus:25 -cmtackus:100' | x2    # ucdelayus 25
echo 'topo -update -ucdelayus:0 -cmtackus:1000' | x2    # cmtackus 1000
echo 'topo -update -ucdelayus:25 -cmtackus:1000' | x2   # both
```

After each `topo -update`, run each column three times, with `tarball` the
path of the release's `x2sdk-full` tarball; under a container runtime, and on
the eks target, whose nodes run as pods, leave out
`-e runtime=native -e x2_tarball=$tarball`:

```bash
(cd x2sdk/conf/deploy && for t in lat-ack_128_1k:300K lat-ack_128_50k:15M; do for level in 1 2; do for run in 1 2 3; do
  ansible-playbook bench.yml -e cluster=$cluster -e bench=$bench -e x2_image=$server -e runtime=native -e x2_tarball=$tarball \
    -e benchtest=${t%%:*} -e workers=w1 -e acklevel=$level -e nmsg=${t#*:}
done; done; done)
```

Read p50, p99 and p99.9 from the `report.x2bench_run` line of each run, and the
writer's rate from `PUBMSG/S`
([The report](/txt/x2sdk/guides/performance.md#the-report)).
