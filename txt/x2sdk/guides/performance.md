## Measuring a cluster's performance
<a href="#measuring-a-cluster-s-performance"></a>

x2bench measures a cluster: it starts writers and readers, moves a chosen load
through the gateways, and reports the rates and the latency it saw
([x2bench](/txt/exe/x2bench/README.md)).  A benchtest is a named load: one row of
`ssimfile:atfdb.benchtest` and one row of `ssimfile:atfdb.benchflow` per hop.  The
SDK carries the benchtests that CI and the sample clusters run, and you add your
own rows beside them.  This guide gives what the samples measured and how to
measure your own workload.  [Tuning a cluster](/txt/x2sdk/guides/tuning.md) gives
the settings that move each figure, and
[Deploying a cluster on AWS](/txt/x2sdk/guides/deploy.md#run-a-benchmark) gives
the playbook, `bench.yml`, that runs a benchtest against a sample cluster.
[Sizing a cluster](/txt/x2sdk/guides/sizing.md) turns these figures into a node
count, an instance type and drives.
[Monitoring a cluster](/txt/x2sdk/guides/monitoring.md) gives the metrics that
show a run from the cluster's side, such as each hop's latency histogram.

### The cluster measured
<a href="#the-cluster-measured"></a>

The latency figures come from `aws-amd64-4p` with the bench file
`aws-amd64-4p-pub`: four r8a.4xlarge nodes with `perf: Y` and 8 partitions, and
two c8a.4xlarge workers, `w1` and `w2`
([The sample clusters](/txt/x2sdk/guides/deploy.md#the-sample-clusters)).
The topology keeps `ucdelayus` and `cmtackus` at their defaults, 0 and 100.
Every run sets `-e workers=w1`, so one worker host runs the writer and the reader
whose latency x2bench reports ([Clocks](#clocks)).

Every node and the worker ran one build of X2, unpacked from its
`x2sdk-full` tarball by the native runtime
([Pick the container runtime](/txt/x2sdk/guides/deploy-ssh.md#pick-the-container-runtime)),
on a cluster made fresh for the runs.

The figures below are the median of three runs of 300 s each.  Set the run
length with `-e nmsg`: a paced benchtest runs for `nmsg` over its fastest rate
([Run length](#run-length)).

### Latency under load
<a href="#latency-under-load"></a>

What a load costs the latency of a light stream.  Each `lat-load_<rate>`
benchtest runs a probe: one writer of 128 B records at 1K msg/s through the
first node, and its reader through the second, both on worker `w1`.  Beside the
probe, 16 writers on the nodes attach to shared memory and write the load, at the
rate the benchtest names in total, into `/public/load-0` to `/public/load-15`,
which nobody reads.  The latency cell is p50/p99/p99.9 in us from the probe
writer's send to its reader's arrival.  The achieved load is the records the load
streams took over the time between their first and last record.

| benchtest       | load   | nmsg | achieved | p50/p99/p99.9 us | max us |
| --------------- | ------ | ---- | -------- | ---------------- | ------ |
| `lat-load_1k`   | 1K/s   | 300K | 1.00K/s  | 96.3/143/193     | 306 |
| `lat-load_100k` | 100K/s | 30M  | 100.0K/s | 96.3/168/225     | 563 |
| `lat-load_1m`   | 1M/s   | 300M | 1.000M/s | 100/201/303      | 1900 |
| `lat-load_2m`   | 2M/s   | 600M | 1.998M/s | 104/233/573      | 11500 |

Each cell is the median of its figure over the three runs, taken alone.  No
gateway refused a record, and no load writer spent more than 0.002% of a run
waiting for credit.  At 2M/s the load carries 256 MB/s of 128 B payloads, about
32 MB/s into each of the 8 partitions.

Two of the twelve runs held one pause of about a quarter second, each on one
node.  In a 100K/s run, the four load streams written on one node ended
236-238 ms after the other twelve, and the probe's maximum read 237 ms; in a
1M/s run, the three streams of another node ended 246 ms late, and the maximum
read 247 ms.  The median of three leaves both out of the table.

To reproduce the table, run each benchtest three times at its row's `nmsg`.
The figures came from this loop, with `tarball` the path of the release's
`x2sdk-full` tarball; under a container runtime, and on the eks target, whose
nodes run as pods, leave out `-e runtime=native -e x2_tarball=$tarball`:

```bash
(cd x2sdk/conf/deploy && for t in lat-load_1k:300K lat-load_100k:30M lat-load_1m:300M lat-load_2m:600M; do for run in 1 2 3; do
  ansible-playbook bench.yml -e cluster=$cluster -e bench=$bench -e x2_image=$server -e runtime=native -e x2_tarball=$tarball \
    -e benchtest=${t%%:*} -e workers=w1 -e nmsg=${t#*:}
done; done)
```

Read the probe's p50, p99 and p99.9 from the `report.x2bench_run` line of each
run ([The report](#the-report)), and the achieved load as
[The rate the cluster took](#the-rate-the-cluster-took) gives it.

### Throughput
<a href="#throughput"></a>

What `bench.yml` measured with each sample's own bench file, in MB/s: what the
publishers wrote, or what the readers read for the `sub` tests.  The bench files
of the p samples run all of `ci-%`, and that of `aws-amd64-4` the nine that CI
runs on its AWS cluster of the same shape
([Captured figures by hardware](#captured-figures-by-hardware)).  Each test runs
at its own `nmsg`, as fast as the cluster takes it.

| benchtest        | 1p   | 4p   | arm64-4p | 4 |
| ---------------- | ---- | ---- | -------- | --- |
| ci-pingpong_128  | 557  | 361  | 564      | 299 |
| ci-pub_cmt_128   | 651  | 1069 | 1164     | 529 |
| ci-pub_cmt_3k    | 591  | 1347 | 1391     | 974 |
| ci-pub_gw_128    | 989  | 1875 | 1948     | 827 |
| ci-pub_gw_3k     | 1791 | 3369 | 3513     | 1495 |
| ci-pub_txn_128   | 663  | 1889 | 1705     | 823 |
| ci-pub_txn_3k    | 1787 | 3507 | 3435     | 1495 |
| ci-sub16x_cmt    | 1855 | 2460 | 2464     |  |
| ci-sub16x_txn    | 1858 | 2375 | 2428     |  |
| ci-sub1x_cmt     | 1241 | 2403 | 2413     | 1385 |
| ci-sub1x_txn     | 620  | 2067 | 2311     | 714 |
| ci-zshm_ps4_1k   | 116  | 645  | 565      |  |
| ci-zshm_ps50_500 | 601  | 849  | 1064     |  |

The tests that move 3K messages stop at what a worker host's network carries:
about 1.5 GB/s on the one c7a.xlarge worker of `aws-amd64-4`, and 1.8 GB/s on the
one c8a.4xlarge worker of `aws-amd64-1p`.  A cluster that takes more than one
worker's network needs more workers: list them in the bench file's `workers`.

To reproduce a column, run the sample's bench file as it stands:

```bash
(cd x2sdk/conf/deploy && ansible-playbook bench.yml -e cluster=$cluster -e bench=$bench -e x2_image=$server)
```

### Captured figures by hardware
<a href="#captured-figures-by-hardware"></a>

CI gates every change on what the canned benchtests give on six four-node
clusters, against figures captured on each: a throughput test fails below a
floor of its captured MB/s, and a latency test above a ceiling of its captured
p50 or p99 ([x2bench](/txt/exe/x2bench/README.md)).  The captured figures show
what each test gives on that hardware.  Each throughput figure is the median of
the capture's passes, read with every receive cache emptied first: MB/s that
the publishers wrote, or that the readers read for the `sub` tests.

| benchtest        | c7a  | c8g  | 4484PX | 7702P IB | 7702P eth | 7702P ethuc |
| ---------------- | ---- | ---- | ------ | -------- | --------- | ----------- |
| ci-pingpong_128  | 284  | 195  | 416    | 1308     | 1139      | 1034 |
| ci-pub_cmt_128   | 465  | 730  | 353    | 1701     | 1782      | 1864 |
| ci-pub_cmt_3k    | 744  | 616  | 567    | 4414     | 5224      | 3846 |
| ci-pub_gw_128    | 1646 | 1652 | 1250   | 7004     | 6826      | 7088 |
| ci-pub_gw_3k     | 2983 | 2988 | 2259   | 14023    | 14351     | 14166 |
| ci-pub_txn_128   | 1424 | 1575 | 1246   | 1396     | 1417      | 1489 |
| ci-pub_txn_3k    | 2979 | 2986 | 2267   | 8205     | 8340      | 8663 |
| ci-sub16x_cmt    |      |      | 834    | 4193     | 3982      | 4398 |
| ci-sub16x_txn    |      |      | 1094   | 3101     | 3149      | 3267 |
| ci-sub1x_cmt     | 2041 | 2500 | 1955   | 1916     | 1744      | 1893 |
| ci-sub1x_txn     | 766  | 779  | 1051   | 1727     | 2526      | 2580 |
| ci-zshm_ps4_1k   |      |      | 369    | 2440     | 2195      | 1750 |
| ci-zshm_ps50_500 |      |      | 466    | 3572     | 3872      | 3092 |

- c7a: four c7a.xlarge nodes (4 vCPU, 8 GB) with `perf: N`, as `aws-amd64-4`
  has, over Ethernet unicast and the kernel's network stack; workers on
  c7a.xlarge.
- c8g: the same on four c8g.xlarge nodes (Graviton4, 4 vCPU, 8 GB).
- 4484PX: four bare-metal EPYC 4484PX hosts (24 threads, 96 GB) with
  `perf: Y`, over 10G Ethernet multicast and the kernel's network stack.
- 7702P IB: four bare-metal EPYC 7702P hosts (64 cores, 256 GB) with `perf: Y`,
  over 200G InfiniBand and the VMA network stack.
- 7702P eth and 7702P ethuc: the same hosts over 100G Ethernet (ConnectX-6),
  multicast and unicast.

The latency benchtests were captured on the EPYC 7702P hosts, each at its own
`nmsg` (10 to 25 s), in us; a run reports its worst batch, and these tests run
one batch:

| benchtest       | IB p50/p99 | eth p50/p99 | ethuc p50/p99 |
| --------------- | ---------- | ----------- | ------------- |
| lat-idle        | 62.5/88.1  | 67.6/92.2   | 52.2/143 |
| lat-load_1k     | 60.4/84    | 60.4/92.2   | 60.4/168 |
| lat-load_100k   | 62.5/92.2  | 67.6/113    | 64.5/152 |
| lat-load_1m     | 67.6/109   | 71.7/143    | 67.6/184 |
| lat-load_10m    | 109/336    | 125/418     | 129/467 |
| lat-ack_128_1k  | 35.8/75.8  | 52.2/79.9   | 54.3/160 |
| lat-ack_128_50k | 71.7/129   | 88.1/117    | 79.9/217 |
| lat-ack_1k_1k   | 52.2/75.8  | 54.3/117    | 54.3/125 |
| lat-ack_1k_50k  | 225/287    | 193/270     | 225/303 |

### Clocks
<a href="#clocks"></a>

A writer stamps each message with its send time, and the reader subtracts it
from the arrival time.  With `-e workers=w1`, x2bench puts every worker on `w1`,
so one clock stamps both ends and the figure holds no offset between hosts.  A
writer and a reader on two hosts add what remains of the offset between their
clocks, and `lat_nneg` counts the messages whose writer's clock ran ahead.

The sample machines run stock Ubuntu, which lacks the driver of the ENA PTP
hardware clock, so a machine has no `/dev/ptp_ena` even in the precision-time
group.  Two hosts then agree through Amazon Time Sync over NTP, within about
15 us RMS.  A run that times across hosts with the hardware clock needs AlgoX2's
fleet AMI, which carries the ENA driver.

### Latency inside the cluster
<a href="#latency-inside-the-cluster"></a>

x2bench times a message from its writer to its reader.  To see where the time
goes, read the latency histograms the cluster's own processes keep.  Each
process times a hop per record into a histogram, closes a window each second,
and serves its p50, p90, p99, p99.9, p99.99, minimum and maximum as metrics:

```bash
echo 'metric %lat% -ssim' | x2cli -r
```

| hop               | process   | span |
| ----------------- | --------- | ---- |
| `lat-rx_arrive`   | txn       | sequencing to the record's landing in the txn's cache |
| `lat-gw_arrive`   | gateway   | sequencing to a fetch taking the record |
| `lat-gw_deliver`  | gateway   | sequencing to the write to the client's connection |
| `lat-store_write` | committer | one write to the commit store |
| `lat-store_sync`  | committer | one fdatasync of the commit store |
| `lat-store_read`  | committer | one read of the commit store |

A span that starts at sequencing reads on one clock only on the node that
sequenced the record; on another node it carries the two hosts' clock offset.
The sniffer x2snf times client requests on the wire, such as a publish to its
ack and a Kafka request to its response.

On the four EPYC 7702P hosts over InfiniBand, with the load paced at 1M records
a second across the cluster, 40% of what that load shape saturates at, and
the writers, the sequencer and the reader on one node:

| span                                                | p50   | p90    | p99 |
| --------------------------------------------------- | ----- | ------ | --- |
| writer's stamp to sequencing                        | 12 us | 40 us  | 187 us |
| sequencing to a reader, through the gateway and TCP | 86 us | 376 us | 653 us |

At saturation the first span's median read 122 ms, all of it queueing in the
writer's socket and the produce ring: pace a load for a latency reading.

### The canned benchtests
<a href="#the-canned-benchtests"></a>

The SDK carries four families of benchtests:

- `ci-%`: throughput.  Each writes as fast as the cluster takes it, through one
  path: `pub_gw` to the gateway alone, `pub_txn` to the partition's txn, `pub_cmt`
  through the commit copies, `sub` readers from the txn or the commit copies,
  `pingpong` a round trip through an echo, and `zshm` workers that attach to the
  nodes' shared memory.  CI gates each on its MB/s.
- `lat-ack_<size>_<rate>`: one paced writer of acked records and one reader, at
  1K or 50K msg/s, with 128 B or 1 KB records.
- `lat-idle`: a 1K msg/s probe written through the first node and read through
  the second, on an idle cluster.
- `lat-load_<rate>`: the `lat-idle` probe beside a load of 16 shared-memory
  writers ([Latency under load](#latency-under-load)).

Every benchtest the SDK carries:

```
inline-command: for k in $(acr dev.pkgkey:x2sdk/atfdb.benchtest:% -field:pkgkey | sed 's,^x2sdk/atfdb.benchtest:,,'); do acr "atfdb.benchtest:$k" -report:N; done | ssimfilt -field:benchtest -field:nmsg -field:msgsize -field:comment -t
BENCHTEST         NMSG   MSGSIZE  COMMENT
ci-pingpong_128   20M    128      pub -> ping -> echo -> pong -> sub, one un-barriered batch; sustained publish outruns the commit-ack return
ci-pub_cmt_128    15M    128      full txn 2x commit, message-rate-bound
ci-pub_cmt_3k     5M     3K       full transactional path with 2x commits
ci-pub_gw_128     100M   128      raw TCP->gateway, message-rate-bound
ci-pub_gw_3k      16M    3K       raw TCP->gateway: gateway drops the publish
ci-pub_txn_128    50M    128      publish-to-txn, message-rate-bound
ci-pub_txn_3k     16M    3K       owning txn acks, nothing committed
ci-sub16x_cmt     5M     1K       cmt -> TCP
ci-sub16x_txn     5M     1K       txn -> TCP
ci-sub1x_cmt      5M     1K       cmt -> TCP
ci-sub1x_txn      5M     1K       txn -> TCP
ci-zshm_ps4_1k    4M     1024     fanout 4, 1k, shm
ci-zshm_ps50_500  50M    500      20 socket producers over every gateway write 50 streams; 12 shm consumers read them
lat-ack_128_1k    25K    128      ack latency: one paced acked writer at 1K msg/s, 128B, one reader
lat-ack_128_50k   1250K  128      ack latency: one paced acked writer at 50K msg/s, 128B, one reader
lat-ack_1k_1k     25K    1024     ack latency: one paced acked writer at 1K msg/s, 1KB, one reader
lat-ack_1k_50k    1250K  1024     ack latency: one paced acked writer at 50K msg/s, 1KB, one reader
lat-idle          10K    128      latency of a 1K msg/s probe written through node 0 and read through node 1, on an idle cluster
lat-load_100k     1M     128      the lat-idle probe beside 100K msg/s of load from 16 shm writers
lat-load_10m      100M   128      the lat-idle probe beside 10M msg/s of load offered by 16 shm writers
lat-load_1k       10K    128      the lat-idle probe beside 1K msg/s of load from 16 shm writers
lat-load_1m       10M    128      the lat-idle probe beside 1M msg/s of load from 16 shm writers
lat-load_2m       20M    128      the lat-idle probe beside 2M msg/s of load from 16 shm writers

```

`x2bench -mode:list` prints the same tests with their workers, and beneath them
the command that runs each test alone.  It reaches no cluster:

```bash
x2bench -mode:list -benchtest:lat-%
```

### Measuring your own workload
<a href="#measuring-your-own-workload"></a>

A benchmark of your own is a benchtest of your own: one `atfdb.benchtest` row,
which gives the count and size of the messages, and one `atfdb.benchflow` row
per hop, keyed `<benchtest>:<position>` from 1, which gives the workers, the
streams and the pace ([Flows](/txt/exe/x2bench/README.md#flows)).  Add them to
the SDK tree with `acr -insert -write`, from its top.  This one runs 4 writers of
512 B records at 20K msg/s in total over 4 streams, and 2 readers that time each
message:

```bash
acr -insert -write -check <<'EOF'
atfdb.benchtest  benchtest:my-orders_512  nmsg:600K  msgsize:512  nbatch:1  gate:latency  comment:"4 writers of 512 B records at 20K msg/s in total, 2 readers"
atfdb.benchflow  benchflow:my-orders_512:1  source:4  dest:"O=/public/orders:4"  rate:20K  comment:"the writers"
atfdb.benchflow  benchflow:my-orders_512:2  source:O  dest:2  comment:"the readers"
EOF
x2bench -mode:list -benchtest:my-orders_512
```

A paced benchtest is `gate:latency`; one that writes as fast as it can is
`gate:throughput`.  `x2bench -mode:list` resolves the rows and refuses a wrong
one before any cluster sees it.

Try it first on a local instance ([Starting a local X2](/txt/x2sdk/guides/local.md#starting-a-local-x2)).
x2bench signs in as the user `bench`, which a new instance holds disabled:

```bash
x2sup -temp -daemon
echo 'user bench -update -enable:Y' | x2cli -r
x2bench -benchtest:my-orders_512
```

On one host this run printed, its run line shortened:

```
x2bench-835-0 report.x2bench_run  name:my-orders_512  dur_sec:30.0009  pub_msgs:600000  pub_bytes:307200000  pub_sec:30.0009  sub_msgs:600000  ...  lat_nmsg:600000  lat_p50_usec:54.3  lat_p99_usec:152  lat_p999_usec:270  lat_max_usec:561.452  lat_nneg:0
x2bench: test results:
BENCHCAP               MSGSIZE  NPUB  NSUB  FANIN  FANOUT  PUBMB/S  PUBMSG/S  SUBMB/S  SUBMSG/S  P50US  P99US  COLD
x2-my-orders_512/dev1      512     4     2      1       1       10     19999       11     19999     54    152  Y
```

A one-off try needs no row: give the flows on the command line.  This one runs
the same load for 5 s:

```bash
x2bench -flow:'4,O=/public/orders:4,rate:20K' -flow:'O,2' -msg_size:512 -nmsg:100K
```

On a deployed cluster, run it by name through the playbook.  x2bench runs from
the SDK tree, so it reads the rows you added there:

```bash
(cd x2sdk/conf/deploy && ansible-playbook bench.yml -e cluster=$cluster -e bench=$bench -e x2_image=$server \
  -e benchtest=my-orders_512 -e workers=w1)
```

#### Run length
<a href="#run-length"></a>

A paced benchtest runs for `nmsg` over the rate of its fastest writer group: the
fastest group writes all of `nmsg`, and each slower one writes its share at its
own rate, so every writer stops at the same time.  `my-orders_512` runs
600K / 20K = 30 s.  An unpaced benchtest runs until its writers have written
`nmsg`.  `-e nmsg=<n>` for `bench.yml`, or `-nmsg:<n>` for x2bench, overrides the
row's count.

The reader's figure rests on the messages it timed.  At 1K msg/s, a 10 s run
times 10K messages, and its p99.9 rests on the 10 slowest; a 300 s run rests it
on 300.  A stall of a quarter second that comes once in minutes shows only in a
run of minutes.  Run a latency test for 300 s or more before reading its p99.9
or its maximum.

#### The report
<a href="#the-report"></a>

x2bench prints a `report.x2bench_batch` line as each batch ends, a
`report.x2bench_run` line as each test ends, and a results table at the end
([x2bench](/txt/exe/x2bench/README.md)).  The fields to read:

| field             | line  | meaning |
| ----------------- | ----- | ------- |
| `lat_p50_usec`    | run   | median latency, us from a writer's send to a reader's arrival |
| `lat_p99_usec`    | run   | 99th percentile latency |
| `lat_p999_usec`   | run   | 99.9th percentile latency |
| `lat_max_usec`    | run   | the slowest message |
| `lat_nmsg`        | run   | messages the readers timed; 0 means no latency figure |
| `n_reject`        | run   | publishes the cluster refused |
| `pub_wait_credit` | batch | writers' mean share of the batch spent waiting for the gateway's credit |
| `pub_wait_out`    | batch | writers' mean share of the batch spent on a full out buffer |
| `PUBMSG/S`        | table | messages a second the writers wrote |
| `SUBMSG/S`        | table | messages a second the readers read |

A reader times each message it reads at the live edge as its arrival less the
send time its writer stamped in it; a reader of a range reads what was written
before and times nothing.  Each worker records the times in a histogram whose
quantiles are bucket values good to about 3%, with a bottom step of 0.5 us; the
maximum is exact.  A batch takes the worst reader's figures, since quantiles of
two readers do not merge, and the run line carries the worst batch's.  A
message stamped after it arrived came from a writer whose clock runs ahead: it
counts as 0 and in `lat_nneg`.  A paced writer that keeps its
rate writes `PUBMSG/S` equal to the rate, so a lower figure, or a
`pub_wait_credit` above 0, says the cluster held the writers back.

#### The rate the cluster took
<a href="#the-rate-the-cluster-took"></a>

`PUBMSG/S` counts what the writers wrote.  To read what the cluster took, read
the first and last record of each stream the test wrote, and divide the records
by the time between the earliest and the latest `seq_time`.  Through the tunnel
that the deploy printed for the first node:

```bash
x2r() { X2ENV=$cluster X2INITDIR=temp/deploy/$cluster bin/x2read -gw:127.0.0.1:21061 -r -q -hdronly -format:ssim "$@"; }
for k in $(seq 0 15); do x2r "/public/load-$k@-1..eof"; done   # each stream's last stream_seq; before and after a run
x2r "/public/load-0@<seq>..<seq+1>"                              # the seq_time of record <seq> of /public/load-0
```

On a local instance, drop the function and run `x2read -r -q -hdronly
-format:ssim '/public/orders-0@-1..eof'`.

#### How many runs make a result
<a href="#how-many-runs-make-a-result"></a>

Run each test three times and take the median of each figure.  Runs of one deploy differ, and two deploys of one build
differ more: compare two settings on one deploy, by changing the setting live
([Tuning a cluster](/txt/x2sdk/guides/tuning.md)), and repeat the comparison on a
second deploy before you trust a difference smaller than the spread of its
runs.

How far the figures move:

- A throughput pass of 8 to 10 s moves 4 to 5% from the next on a shared
  cluster, and a rare pass falls to a tenth; the median of ten passes moves
  about 5% from one deploy to the next.
- On the EPYC 7702P hosts over InfiniBand, `lat-ack_128_1k` read a p50 of 56
  and 47 us and a p99 of 328 and 121 us on two deploys of one build.
- In the three 300 s runs of each row of
  [Latency under load](#latency-under-load), p50 moved by at most 8 us and p99
  by at most 25 us, while p99.9 ran from 270 to 639 us at 1M/s and the maximum
  from 2.8 to 27 ms at 2M/s.

#### A client of your own
<a href="#a-client-of-your-own"></a>

x2bench speaks X2's own protocol, and with `-netproto` the NATS and OTLP
facades ([x2bench options](/txt/exe/x2bench/README.md#-netproto)).  To measure a
Kafka or NATS app as it stands, point its clients at a gateway
([Moving a Kafka app to X2](/txt/x2sdk/guides/kafka.md)), stamp each record with
its send time, and time it where a reader on the same host reads it.

Apache Kafka's own performance tools run against a gateway as they run against
a broker.  On a local instance
([Starting a local X2](/txt/x2sdk/guides/local.md#starting-a-local-x2)), with
Apache Kafka 3.9.0's tools on the path, make a topic of four partitions for the
rate and one of one partition for the round trip, then run each tool:

```bash
KAFKA=$(x2cfg -gw:kafka-0)
printf 'path /public/kperf -create -npart:4\npath /topic/kperf -create -linkto:/public/kperf\n' | x2cli
printf 'path /public/ke2e -create -npart:1\npath /topic/ke2e -create -linkto:/public/ke2e\n' | x2cli
kafka-producer-perf-test.sh --topic kperf --num-records 2000000 --record-size 128 --throughput -1 --producer-props bootstrap.servers=$KAFKA acks=1
kafka-consumer-perf-test.sh --bootstrap-server $KAFKA --topic kperf --messages 2000000
kafka-e2e-latency.sh $KAFKA ke2e 10000 1 128
```

On one Xeon W-2155 host (10 cores, 20 threads), the instance and the tools
sharing it, the median of three runs of each:

| tool                        | figure |
| --------------------------- | ------ |
| kafka-producer-perf-test.sh | 714K records/s, 87 MB/s; latency 1.4 ms average, 11 ms p99 |
| kafka-consumer-perf-test.sh | 1.65M records/s, 201 MB/s while fetching; 440K records/s counting the group's 3.3 s join |
| kafka-e2e-latency.sh        | 0.36 ms average; p50 0 ms, p99 1 ms, p99.9 3 ms |

`kafka-e2e-latency.sh` sends one record, waits until its consumer reads it,
and sends the next, so it times a record with nothing queued ahead of it; it
prints its percentiles in whole milliseconds.  A client fed from a pipe adds
the time it takes to read the pipe: kcat producing lines from a script stamped
its records 5 to 7 ms after the script wrote them, so time a stock client with
its own tools.

x2bench with `-netproto:otlp` posts OpenTelemetry traces over OTLP/HTTP from
telemetrygen.  From two c7a.xlarge load hosts, one X2 node on an m7a.4xlarge
(16 vCPU) stored about 870,000 spans a second, and four r7a.xlarge nodes stored
about 1.39 million, with no export refused.
