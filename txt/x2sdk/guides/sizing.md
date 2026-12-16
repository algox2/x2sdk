## Sizing a cluster
<a href="#sizing-a-cluster"></a>

This guide turns a workload's numbers into the values of a cluster file: how many
nodes, which instance type, and what drives.  Each figure names the cluster it was
measured on.  A figure computed from measured ones says so and shows its inputs.
[Describing a cluster](/txt/x2sdk/guides/cluster.md) tells how to write each value,
[Measuring a cluster's performance](/txt/x2sdk/guides/performance.md) how to check
the result under your own load, and [Tuning a cluster](/txt/x2sdk/guides/tuning.md)
what each setting costs.

### The numbers to start from
<a href="#the-numbers-to-start-from"></a>

| input          | sets |
| -------------- | ---- |
| write rate     | `npart`, the node count, the drives' write rate, the network |
| record size    | the bytes a store holds per record, `maxpayload` |
| retention      | `retmb` or `retsec`, the drive size |
| copies         | `ncmt` |
| readers        | `gwpernode`, the network |
| latency target | `perf`, the host type |

- Write rate: records a second and MB a second at the peak, summed over every
  writer.
- Retention: how many MB, or how many seconds, of records each partition keeps.
- Copies: how many nodes write each record to disk, and so how many node losses
  the data survives.
- Readers: how many read each stream, and from where.

### What runs on a node
<a href="#what-runs-on-a-node"></a>

x2topo places on each node one supervisor, one monitor, `gwpernode` gateways,
`txnpernode` txns, which sequence the partitions, and `cmtpernode` committers,
which write them to disk.  With `perf: Y` each of these processes takes a core of
its own and spins on it, so the host needs more vCPUs than the node has processes.
With `perf: N` the processes sleep when idle and share the host's cores.  Count a
node's processes from the rows x2topo prints:

```bash
x2topo -cfg:aws-amd64-4p -check > temp/topo.ssim
grep -c '^x2db.proc  proc:aws-amd64-4p\.x2[a-z]*-0-' temp/topo.ssim
```

A node of `aws-amd64-4p` runs 10 processes: the supervisor, the monitor, 4
gateways, 2 committers and 2 txns, on a 16-vCPU host.  A node of `aws-amd64-4`
runs 11 with `perf: N` on a 4-vCPU host.  On a host of a `perf: Y` cluster, the
deploy stops when the host has no more vCPUs than its node takes processes.

### How many nodes
<a href="#how-many-nodes"></a>

Three numbers set the node count: the copies, the partitions, and the rate each
node carries.

`ncmt` is the count of committers each partition has: the nodes that write each of
its records to disk.  By default they sit on nodes other than the partition's home
node, the node that sequences it, so with `ncmt: 2` every partition keeps
acklevel 2 for new writes through the loss of one node
([Where the copies sit](/txt/x2/data-safety.md#where-the-copies-sit)).  The home
node and two committers make three nodes, so a cluster that survives a node's loss
at acklevel 2 has at least three (computed from the placement above).
`aws-amd64-4p` keeps three copies on four nodes, `aws-amd64-4` two, and the
one-node samples one, which survives no node loss.  A node's `zone:` in the cluster
file spreads the copies over failure domains, such as availability zones.  The AWS
kit places every host in one cluster placement group, so its hosts share one zone.

`npart` partitions go round-robin over the nodes, and txn
`(P / nodes) % txnpernode` of the node sequences partition P.  So an `npart` that
is a multiple of the node count times `txnpernode` gives every txn the same number
of partitions: `aws-amd64-4p` has 8 partitions on 4 nodes of 2 txns each.  A
partition is sequenced by one txn, so the partition count bounds how far one
workload spreads.

Coming soon: the most records a second one partition takes on `aws-amd64-4p`, from a
throughput benchtest of one stream.

What the samples took.  The `ci-pub_cmt_%` benchtests write records that every
committer of the partition stores, as fast as the cluster takes them, for about
10 seconds; the figures are MB/s of payload, from
[Throughput](/txt/x2sdk/guides/performance.md#throughput):

| sample         | hosts         | `ci-pub_cmt_3k` | `ci-pub_cmt_128` |
| -------------- | ------------- | --------------- | ---------------- |
| `aws-amd64-1p` | 1 r8a.4xlarge | 591             | 651 |
| `aws-amd64-4`  | 4 c7a.xlarge  | 974             | 529 |
| `aws-amd64-4p` | 4 r8a.4xlarge | 1347            | 1069 |
| `aws-arm64-4p` | 4 r8g.4xlarge | 1391            | 1164 |

- `aws-amd64-4p` took 2M records a second of 128 B for 300 s, through 16 writers
  attached to the nodes' shared memory, and its writers waited for credit less
  than 0.01% of the run (`lat-load_2m`,
  [Latency under load](/txt/x2sdk/guides/performance.md#latency-under-load)).
- Four bare-metal servers, each one AMD EPYC 7702P with 256 GB, HDR InfiniBand and
  Samsung MZQL21T9 NVMe drives, took 4,400 MB/s in `ci-pub_cmt_3k` and 1,700 MB/s
  in `ci-pub_cmt_128`.
- Over OTLP, one m7a.4xlarge node stored about 870,000 trace spans a second, about
  150 bytes each, and four r7a.xlarge nodes about 1.4 million.

A 10-second test runs on the instance's burst bandwidth (see
[The drives](#the-drives)), so a rate the cluster holds for hours needs its own run.
Pick the sample whose figures pass your peak write rate, and run your own
benchtest on it for as long as your peak lasts
([Measuring your own workload](/txt/x2sdk/guides/performance.md#measuring-your-own-workload)).

Coming soon: the committed MB/s each sample holds for 300 s, from `ci-pub_cmt_3k` with
`-e nmsg` set for 300 s at its rate.

Coming soon: the figures of a cluster of more than four nodes, which no sample measures.

### Memory per node
<a href="#memory-per-node"></a>

x2topo prints each node's memory in its `x2db.x2node` row: `memmb`, the memory of
the node's processes, `hugemb`, the part of it in huge pages, and `shmmb`, the
shared memory between them.  Only a `perf: Y` cluster keeps its heaps in huge
pages, so a node of a cluster without perf has a `hugemb` near 0.

```bash
x2topo -cfg:aws-amd64-4p -check | grep '^x2db.x2node' | head -1
```

```
x2db.x2node  x2node:aws-amd64-4p.node-0  memmb:34458  hugemb:34458  shmmb:13665  ...
```

A node of `aws-amd64-4` reads `memmb:7210` and `shmmb:355`.  The caches make most
of it: `rxcachemb`, the record cache of the node's txns; `cmtcachemb`, each
committer's; `boardmb`, the shared-memory part of the record cache; and `dedupmb`.
`maxpayload` grows every lane and so `shmmb`
([Size the record allowance](/txt/x2sdk/guides/cluster.md#size-the-record-allowance)).

A host holds its nodes' `memmb` and `shmmb` plus 1 GB for itself.  The cluster
file states each host's RAM in GiB as `memgb`, beside `hostsize`: `memgb: 8` for
c7a.xlarge, 128 for r8a.4xlarge.  x2topo checks the nodes against it, and cuts the
caches to the largest share that fits, `cachepct`: `aws-amd64-4` on 8 GB hosts
runs at `cachepct:37`.  A host with no `memgb`, in the file or in an
`x2rdb.hwmodel` row of the inventory, is refused as `x2topo.hostram`.  The deploy
holds the figure to the live host: it stops when a host's MemTotal lies outside
90% to 100% of its `memgb`, before a node starts.  Change `memgb` with `hostsize`.

With 128 GB, r8a.4xlarge, the 4p nodes keep every cache whole, `cachepct:100`.
The same file on a 32 GB host, m7a.2xlarge with `memgb: 32`, cuts the caches to 66%, to
`memmb:23924` and `shmmb:9318`.  On an 8 GB host, c7a.xlarge with `memgb: 8`,
the caches cannot shrink enough, and the check refuses:

```
x2topo.check  topo:aws-amd64-4p  comment:'x2topo.hostmem  host:aws-amd64-4p.h1  hwlimit:host  x2node:aws-amd64-4p.node-0  demand_mb:8847  capacity_mb:8589  comment:"the memmb and shmmb of the x2 nodes plus the host reserve exceed their memory even with the caches cut to cachepct; use a larger host or hwlimit, or fewer processes a node"'
```

With `perf: Y` the deploy checks each host again before the node starts: its
memory against the node's `memmb`, which a `perf: Y` node takes whole at start.
With `perf: N` a node takes memory as it fills, so `memmb` is its ceiling.

### The drives
<a href="#the-drives"></a>

Each partition has one store on each of its committers' nodes, and partition 0,
which holds the cluster's command log, has one on every node.  A node holds
`1 + ceil((npart - 1) * ncmt / nodes)` stores on the volumes `disks.commit`
names, and x2topo counts `ceil(stores / volumes)` of them on each volume.  A node
of `aws-amd64-4p` holds `1 + ceil(7 * 3 / 4) = 7` stores, which x2topo counts as 4
on each of its two volumes.

A store grows to `retmb`.  Beside that it may hold `maxholdmb` more, the history
that one principal's cuts keep past retention (0 means as much as `retmb`),
`cmtfloormb` that a lagging copy holds back, and one open segment of `cmtsegmb`.  x2topo refuses a cluster whose
stores pass 80% of a volume, and names the largest `retmb` that fits.  On
`aws-amd64-4p`, 4 stores of `8000 + 8000 + 1000 + 500` MB need 70,000 MB of a
100 GB volume's 80,000; a `retmb` of 10,000 is refused:

```
x2topo.check  topo:aws-amd64-4p  comment:"retention does not fit the store volumes: their stores would pass 80% of a volume  retmb:10000  maxholdmb:10000  store_per_vol:4  need_mb:86000  maxgb:100  max_retmb:9250  x2node:aws-amd64-4p.node-0"
```

The check reads the `size` of each drive in the cluster file, `100G` as 100 GB,
and judges a node by its smallest drive.  A drive with no size goes unchecked.
`retmb: 0` keeps every record until the volumes fill, so x2topo refuses it once a
drive states a size.  `retsec` bounds a store by age instead; a store drops its
oldest records past either bound.  Partition 0 keeps every record whatever the
bounds say.

Each committer also keeps free space on each of its volumes, the smaller of
`storereservemb` (4096 MB) and `storereservepct` (5%) of the volume.  When the
free space falls below it, the committer holds the volume and the cluster refuses
publishes; the hold lifts on its own once retention frees the space.

#### How long a store keeps records
<a href="#how-long-a-store-keeps-records"></a>

A store holds each record's payload, its header and its index.  On one local node
at the default `autobatch`, 1M x2bench records of 128 B took 206 MB of store, and
200K records of 3 KB took 618 MB: about 210 bytes a record at 128 B and 3,090 at
3 KB.  A store reaches `retmb` after

```
retmb * 10^6 / (records a second / npart * bytes a record)   seconds
```

On `aws-amd64-4p` at 2M records a second of 128 B, each of the 8 partitions takes
250,000 records a second, about 52 MB/s, so `retmb: 8000` keeps about the last
150 seconds; at 100K records a second, about the last 50 minutes (computed from
the figures above).

#### The write rate a drive takes
<a href="#the-write-rate-a-drive-takes"></a>

Every committer of a partition writes each record, so a node writes
`write MB/s * ncmt / nodes`, spread over its volumes (computed).  At 2M records a
second of 128 B, about 420 MB/s with headers, a node of `aws-amd64-4p` writes about
315 MB/s, about 160 MB/s on each volume.

#### EBS volumes
<a href="#ebs-volumes"></a>

On AWS the kit makes each drive of the cluster file a gp3 EBS volume at
1,000 MB/s and 16,000 IOPS.  The instance meters all its volumes together: an
r8a.4xlarge moves 625 MB/s to EBS at its baseline and up to 1,250 MB/s in bursts
([Instance types](#instance-types)).  So a node's sustained write rate stays under
its instance's EBS baseline, whatever its volumes allow.  An EBS volume also meters
operations: one operation moves up to 256 KiB, so a reader that catches up from old
records reads at the volume's IOPS when its reads are small; the store reads old
records in large spans.

Coming soon: the MB/s a node of `aws-amd64-4p` writes for 300 s before its committers lag,
against the 625 MB/s EBS baseline.

#### NVMe drives
<a href="#nvme-drives"></a>

On AWS the kit makes an EBS volume for every drive the file lists, so it uses no
instance-store NVMe, which the types with a `d` and the `i` families carry, and
whose data does not survive a stop of the instance.  On hosts you make yourself, a
drive that names a local device, such as `nvme1n1` or a partition `nvme1n1p1`, is
formatted and mounted as the file says.  `lat-amd64-4p` keeps its data on two
partitions of each host's second NVMe drive.

Coming soon: the committed MB/s one node writes for 300 s to a local NVMe drive, against
the same run on gp3.

### The network
<a href="#the-network"></a>

EC2 meters an instance's network as a whole, over all its interfaces, at a
baseline and up to a burst.  Each record crosses the network from the client to its
gateway's node, from its home node to each committer node, and from a reader's
gateway to the reader.  On the samples' `int` network, unicast, the home node sends
one copy per committer; on a multicast `int` it sends one.  So a node sends and
receives about `write MB/s * ncmt / nodes` between nodes, plus its share of the
clients' writes and reads (computed).  At 2M records a second of 128 B, about
420 MB/s with headers, a node of `aws-amd64-4p` sends and receives about 315 MB/s,
2.5 Gbit/s, each way between nodes, under the r8a.4xlarge's 7.5 Gbit/s baseline.

A worker host limits a benchmark too: tests of 3 KB records stop at about 1.5 GB/s
on one c7a.xlarge worker and 1.8 GB/s on one c8a.4xlarge
([Throughput](/txt/x2sdk/guides/performance.md#throughput)).

### Checking the size on a running cluster
<a href="#checking-the-size-on-a-running-cluster"></a>

The metrics show whether a running cluster has the size its load needs;
[Monitoring a cluster](/txt/x2sdk/guides/monitoring.md) says how to read them,
and its [metric table](/txt/x2sdk/guides/monitoring.md#metric-table) lists
every metric with its Prometheus series.

- Memory: [`vmrss_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) and
  [`hugetlb_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) per process
  against the node's `memmb`, and
  [`mem_avail_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table), the
  memory a host has left.
- Drives: [`storage_used_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table)
  against [`storage_total_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table)
  per volume, which levels off once the stores reach their retention;
  [`ret_hold`](/txt/x2sdk/guides/monitoring.md#metric-table) is 1 while a cut
  holds a partition's store past its retention, and
  [`gw_produce_refused`](/txt/x2sdk/guides/monitoring.md#metric-table) with
  reason `held` counts the publishes refused while a committer holds a volume
  short of its reserve.
- Write rate: [`append_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table)
  per sequencer is the ingest, and
  [`cmt_write_bytes`](/txt/x2sdk/guides/monitoring.md#metric-table) per
  committer what each node's drives take; a partition's
  [`cmt_lag`](/txt/x2sdk/guides/monitoring.md#metric-table) that grows says its
  copies write slower than it takes records.
- Network:
  [`bw_in_allowance_exceeded`](/txt/x2sdk/guides/monitoring.md#metric-table),
  [`bw_out_allowance_exceeded`](/txt/x2sdk/guides/monitoring.md#metric-table)
  and [`pps_allowance_exceeded`](/txt/x2sdk/guides/monitoring.md#metric-table)
  rise on AWS when the instance's network allowance, not the cluster, bounds
  the load.

[Tuning a cluster](/txt/x2sdk/guides/tuning.md) names, for each angle of
performance, the metrics that show it.

### Instance types
<a href="#instance-types"></a>

The types the samples use, and types with local NVMe beside them, as
`aws ec2 describe-instance-types` gives them in us-east-1.  Network is Gbit/s at
baseline and burst; EBS is MB/s at baseline and burst.

| type         | arch  | vCPU | GiB | network  | EBS       | NVMe GB | role in the samples |
| ------------ | ----- | ---- | --- | -------- | --------- | ------- | ------------------- |
| c7a.xlarge   | amd64 | 4    | 8   | 1.6/12.5 | 156/1250  |         | node of `aws-amd64-4` |
| r8a.4xlarge  | amd64 | 16   | 128 | 7.5/15   | 625/1250  |         | node of the amd64 p samples |
| r8a.8xlarge  | amd64 | 32   | 256 | 15/15    | 1250/1250 |         |  |
| r8g.4xlarge  | arm64 | 16   | 128 | 7.5/15   | 625/1250  |         | node of the arm64 p samples |
| c8a.4xlarge  | amd64 | 16   | 32  | 7.5/15   | 625/1250  |         | worker |
| c8g.4xlarge  | arm64 | 16   | 32  | 7.5/15   | 625/1250  |         | worker |
| c8a.large    | amd64 | 2    | 4   | 0.9/12.5 | 81/1250   |         | x2ui host |
| r8gd.4xlarge | arm64 | 16   | 128 | 7.5/15   | 625/1250  | 950     |  |
| i7i.4xlarge  | amd64 | 16   | 128 | 9.4/25   | 625/1250  | 3750    |  |
| i8g.4xlarge  | arm64 | 16   | 128 | 9.4/25   | 625/1250  | 3750    |  |

To weigh another type, print its figures:

```bash
aws ec2 describe-instance-types --instance-types r8a.4xlarge --query 'InstanceTypes[].[VCpuInfo.DefaultVCpus,MemoryInfo.SizeInMiB,NetworkInfo.NetworkCards[0].BaselineBandwidthInGbps,EbsInfo.EbsOptimizedInfo.BaselineThroughputInMBps,PhcSupport]' --output text
```

and check, for a node host:

1. Its vCPUs pass the node's process count, with `perf: Y`.
2. Its memory holds the nodes' `memmb` and `shmmb` plus 1 GB.
3. `PhcSupport` reads `supported`: the kit places every host on hardware with the
   AWS PTP clock, and refuses a type without it.
4. It has the architecture of the file's `hostsize`, as every host of the cluster
   does.
5. Its network baseline passes the node's traffic, and its EBS baseline the node's
   write rate.

Then `x2sdk/conf/tofu/capacity.sh` finds the zones that can start every machine of
the cluster, and the deploy makes them
([Make the ssh key and check the capacity](/txt/x2sdk/guides/deploy.md#make-the-ssh-key-and-check-the-capacity)).
