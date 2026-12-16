## x2bench - X2 pub/sub benchmark tool
<a href="#x2bench"></a>

x2bench measures the pub/sub throughput of an X2 cluster.  It publishes
and reads bench streams over `lib_x2cli` (the same protocol path as
`x2write`/`x2read`) from a pool of worker processes and reports the
achieved MB/s and msg/s.

You run x2bench at one of three scopes, from narrowest to widest:

- **Single run** — one ad-hoc measurement built from the command line
  (`-flow`, `-msg_size`, `-nmsg`, ...).  No table.
- **Test driver** (`-benchtest:<regx>`) — run every test in the
  `atfdb.benchtest` table whose name matches the regex, over one
  worker pool, against the already-running cluster, and print a results
  table.
Both run against a cluster that is already running.

The SDK's guides give the benchtests the SDK carries, what they measured on the
sample clusters and how to add one of your own
([Measuring a cluster's performance](/txt/x2sdk/guides/performance.md)), and the
settings that move each figure ([Tuning a cluster](/txt/x2sdk/guides/tuning.md)).

`-mode` is orthogonal to scope and selects what a run is *for*: a plain
measurement (`run`), a baseline capture (`capture`), a pass/fail gate
against a baseline (`cmp`), or a table listing (`list`).

### Syntax
<a href="#syntax"></a>
```usage
x2bench: X2 pub/sub benchmark tool
Usage: x2bench [options]
    OPTION            TYPE    DFLT               COMMENT
    -in               string  "data"             Input directory or filename, - for stdin
    -proc             string  ""                 (worker) How this process attaches: <proc_id>, or a key:value list
    -mode             enum    run                Operation mode (run|capture|cmp|list|baseline)
    -flow...          string                     One flow: SOURCE,DEST then any number of key:value attrs; repeat for a pipeline
    -wname            string  "x2bench-0-0"      Proc id this process uses on cmd_stream and in reports
    -nmsg             string  ""                 Total messages; overrides each selected benchtest's own count
    -nbatch           int     10                 Number of batches
    -nrep             int     1                  Passes over the selected tests; capture (at least 3) and cmp take each median
    -msg_size         string  "1K"               Message size
    -cmd_stream       string  "/public/perfcmd"  Command stream for worker coordination
    -acklevel         int     1                  Ack level this run measures against: the level each reader fetches at
    -benchtest        regx    ""                 Run benchtest records matching this regex; empty = one run from the cmdline
    -local                                       Spawn the workers on this host, one process per worker
    -cmplat           double  1.5                cmp mode: p50 latency ceiling as a multiple of the captured lat_p50_us
    -cmplat99         double  4                  cmp mode: p99 latency ceiling as a multiple of the captured lat_p99_us
    -name             string  ""                 Benchcap env key that capture writes and cmp compares against
    -cmptime          int     3600               cmp mode: cap each test's runtime in seconds, using the captured rate
    -cmpthresh        double  0.85               cmp: floor on median MB/s, fraction of captured mbsec, where the row has none
    -runid            string  ""                 capture: run id of the benchrun row; empty = the UTC time
    -nkeep            int     10                 capture, baseline: newest benchrun rows kept per benchcap; older are deleted
    -token            string  ""                 Present this token outright, instead of finding one for -user
    -user             string  ""                 Authenticate as this principal, using a stored token; empty = bench
    -r                                           Authenticate as root; shorthand for -user:root
    -hbtimeout        int     60                 Idle-drop deadline sec every connection of the run asks for; 0 = framing default
    -cut                      Y                  Cut the partitions each test publishes to, so retention keeps its output
    -backpressure     string  ""                 shm workers: lag band A-B, in records, of a reading worker's claim
    -gw               string  ""                 (worker) Gateways the worker attaches to, derived from the flow
    -netproto         string  "x2"               Protocol of a command-line run (x2|nats|otlp); a benchtest has its own
    -datagw           string  ""                 (worker) Gateway dealt to this worker (intf:port)
    -attach           enum    sock               (worker) What the worker's data plane rides on, from the flow's attach (sock|shm)
    -pubcredit                Y                  (worker) Follow the gateway's pubcredit (Y) or write blindly (N)
    -ack                                         (worker) Publish each record as a UGPubMsg and count its GUAckMsg
    -env              string  ""                 Cluster an address -gw reaches; picks the stored token
    -tlsconf          string  ""                 (orchestrator) x2db.tlsconf row: dial -gw over TLS
    -knownhosts       string  ""                 (orchestrator) Host key file that worker ssh checks strictly; empty: ssh's own
    -client_endpoint  string  ""                 (facade) URL the clients send to; empty = the dealt gateway
    -client_opts      string  ""                 (facade) Options appended unchecked to each client's command line
    -hellosec         double  60                 Seconds the pool waits for every worker hello before the first batch
    -verbose          flag                       Verbosity level (0..255); alias -v; cumulative
    -debug            flag                       Debug level (0..255); alias -d; cumulative
    -trace            string  ""                 Trace expression: log categories to enable, as category[:filter],...
    -help                                        Print help and exit; alias -h
    -version                                     Print version and exit
    -signature                                   Show signatures and exit; alias -sig
```

### Flows
<a href="#flows"></a>

A test's topology is a set of flows, one per hop of the pipeline.  A flow names
where its messages come from, where they go, and how they move: `-flow` on the
command line, one value per hop, or a row of `atfdb.benchflow` keyed
`<benchtest>:<position>`.  The whole pipeline runs at once.

One flow is written `SOURCE,DEST` followed by any number of `KEY:VALUE`
attributes, all separated by commas:

```bash
x2bench -flow:'16,/public/bench:16,fanin:4,attach:sock' -msg_size:128 -nmsg:15M
```

An endpoint — the source or the destination — is one of three things.  A **proc
group** is a worker count and nothing else, `16`.  A **stream group** is a
stream path, optionally with a count that expands it, `/public/bench:16`.  A
**name** is a group an earlier flow bound.  A stream path holds a `/` and a proc
group is a number, which is what tells the three apart.

Every flow joins exactly one proc group to one stream group, and the direction
says what those procs do: procs as the source publish to the stream group, procs
as the destination read it.

What the group's workers ride on is the flow's `attach` column: `sock` (the
worker dials a data gateway) or `shm` (the worker runs as a uproc and reaches
its node-local gateway over the shm bridge) — see *Two attachments* below.  A
flow that gives none attaches over a socket, and the attachment is read from the
flow that spells the group out.

A stream group's `:COUNT` expands the path into `NAME-0 .. NAME-(N-1)`; a path
with no count is one stream.  A path holding a `%` is a SQL regex matched against
streams that already exist on the cluster, and nothing is created for it.  To
measure a set of streams that sit where you chose, create them first and point a
flow at them by pattern: `path -create /public/one-0 ... -parent:/sys/txn/part-1`
puts forty streams on one partition, and a flow reading `/public/one-%` reads
them without creating anything.

A `/dev/gen-*` group as a source is a generator the cluster fills, so no flow
publishes to it; a `/dev/null-*` group as a destination is a sink, so no flow
reads it.

#### Naming a group so another flow can use it
<a href="#naming-a-group-so-another-flow-can-use-it"></a>

Write `NAME=` in front of either endpoint and that group answers to `NAME` in
every other flow of the test.  Naming is what joins flows into a pipeline: a
publisher and a subscriber over one stream group are two flows, and the name is
what says they mean the same streams.

```bash
x2bench -flow:'8,B=/public/bench:16,fanin:4,attach:sock' -flow:'B,8,fanout:4,attach:sock'
```

A literal defines a group and a name refers to one, so spelling the same stream
path out in two flows is an error, and that is what keeps one group's attributes
in one place.  Eight publishers and eight subscribers both written `8` are, by
the same rule, two distinct groups of eight.

A proc group named by two flows reads one stream group and writes another, which
is a relay.  That is how an echo stage is written:

```bash
x2bench -flow:'2,P=/public/ping:2,attach:sock' \
        -flow:'P,E=2,attach:sock' \
        -flow:'E,Q=/public/pong:2' \
        -flow:'Q,2,attach:sock'
```

Two producers write `/public/ping`; two procs read ping and republish onto
`/public/pong`; two more read pong.

#### What a flow's attributes say
<a href="#what-a-flow-s-attributes-say"></a>

Each attribute describes one side of a flow, so each has exactly one home, and
x2bench refuses one written on the wrong side.

| attribute        | on a flow that | means |
| ---------------- | -------------- | ----- |
| `fanin:N`        | publishes      | writers per stream; merges several producers onto one stream and leaves the message total alone |
| `fanout:N`       | reads          | readers per stream; each reader receives every message, so this multiplies the delivered volume |
| `shape:NAME`     | either         | the traffic shape of the group's pace (*Pacing and traffic shapes* below) |
| `rate:N`         | either         | the group's rate in messages per second: a producer's writes, or a reader's reads; absent means as fast as the cluster allows |
| `pubcredit:Y\|N` | publishes      | whether the producers write only what their gateway's pubcredit covers (`Y`, the default) or write blindly, as a client that ignores the credit does (`N`); comparing the two separates what flow control costs the producers from what it costs the gateway |
| `ack:Y\|N`       | publishes      | whether each record goes out as a `UGPubMsg` the gateway answers with a `GUAckMsg` (`Y`) or as a `Seqmsg` it does not (`N`, the default); a worker reports a batch once every publish is answered, and the run fails unless every one came back `Success` (`n_ack` on the run report); acked writes are what the resident sniffers time as `lat-x2_ack`; on a nats run, `Y` makes each publish wait for its ack (`pub sync`) |
| `run:N`          | publishes      | messages a writer sends to one stream before it turns to the next, 100 by default; the gateway merges a run into one publish, so `run:1` makes every message its own record, as a client that writes each stream in turn does |
| `offset:K`       | reads          | the reader batch offset (*Reading historical data* below) |
| `node:N\|N`      | either         | the nodes this group's uprocs run on; absent means every node of the cluster |
| `gw:SET`         | either         | the gateways this group's workers attach to, and how they choose among them; absent means every gateway of the attachment |
| `impl:NAME`      | either         | the client the group's workers run on: `cpp`, the default, for the C++ client, `rs` for Rust, `go` for Go, `py` for Python on pyx2 (*Workers in other languages* below) |

#### Workers in other languages
<a href="#workers-in-other-languages"></a>

`impl:NAME` runs a group's workers on another language's client, so a run
measures that client.  The program is the `atfdb.impltarget` row
`NAME/x2bench`: `build/cargo/release/rsx2bench` for `rs` and
`build/go/gox2bench` for `go`, each built with the row's `build` command, and
`py/pyx2bench.py` for `py`.  List them with
`acr atfdb.impltarget:%/x2bench`.  The impl `cpp` is x2bench itself, and
x2bench refuses an impl that has no x2bench program.  Give `impl` where the group is spelled out,
as `attach`; one test may mix impls.  A pingpong over shm on the Rust client is

```bash
x2bench -flow:'2,P=/public/ping:2,attach:shm,impl:rs' -flow:'P,E=2,attach:shm,impl:rs' \
        -flow:'E,Q=/public/pong:2' -flow:'Q,2,attach:shm,impl:rs'
```

A worker runs the program from its node's release directory, at the path the
row names.  Only the C++ worker runs a facade flow (nats, otlp).

`gw` says which gateways a flow uses.  A selector is a node index `N` or one
gateway proc `N-P`, and several joined by `|` are one set: `gw:'1-1|2|3-1'` is
x2gw-1-1, every gateway on node 2, and x2gw-3-1.  The workers of that flow are
dealt over that set alone, so one flow loads one gateway while another loads a
different one:

```bash
x2bench -flow:"8,/public/heavy:8,attach:sock,gw:1" -flow:"2,/public/light:2,attach:sock,gw:2"
```

With no `gw` at all, a socket flow's workers are handed every data gateway of
the cluster under the `home` policy, so each stream is published through its
native gateway, and each read goes through a gateway close to its partition.  Each
worker starts on a gateway dealt to it in turn, so a sink or a generator, which
have no such node, spread over the gateways evenly.  A worker holds a
connection to each gateway its streams live on, and the placement happens while
it opens its streams, so it costs the measurement nothing.  A worker's report
line names the gateway each of its streams is on (`gw`).  A set named
without a policy word deals its gateways one per worker instead, gateway proc
before node: the first worker takes gateway 0 of the first node, the second
gateway 0 of the next, and a node's gateway 1 comes only after every node's
gateway 0.

A policy word -- `first`, `random`, `home` or `lb`, words `x2write -gw` takes --
says how the flow's workers choose within the set, so `gw:'2|3,home'` puts each
stream on its native gateway, out of node 2's and node 3's.
A value carrying a comma is quoted, since a flow's attributes are
comma-separated.  Two spellings of one set are one placement class, so `gw:3|1` and
`gw:1|3` share a worker pool.

A socket worker applies the policy itself as it opens each stream.  A worker on
the shm bridge cannot, since it stays on the gateway it was spawned on, so the
orchestrator applies what it can of the policy when it spawns the worker and
deals its streams:

| policy                                     | socket group                                                                                                          | shm group |
| ------------------------------------------ | --------------------------------------------------------------------------------------------------------------------- | --------- |
| `home`, or no `gw` at all                  | each stream moves to its native gateway                                                                               | workers run on the nodes that host the group's streams, in proportion to the streams each node hosts, and each writes streams of its own node |
| `first`                                    | each worker starts on the gateway dealt to it and deals its stream opens over the set in turn from there              | every worker runs on the set's first gateway |
| `random`, or gateways named with no policy | each worker stays on the gateway dealt to it                                                                          | workers are dealt the set's gateways in turn |
| `lb`                                       | each worker starts on the gateway dealt to it and moves once to the least loaded one, whatever node hosts its streams | refused, since a uproc cannot move its connection |

Under `home` a shm group places only what it can: a stream hosted outside the
group's nodes, or on a node holding fewer of the group's workers than the stream
wants writers, goes to the group's least loaded worker, as a socket worker's
stream whose home is outside its set stays where the worker dialed.  Only a group
that publishes, reads nothing, has a whole `fanin` and is alone in its placement
class is placed by home.  Any other shm group, including a publisher that shares
its class with a reading group, is spawned and dealt in turn.

`node` places a uproc group: `node:0` runs its workers on node 0's gateways,
`node:2|3` spreads them over nodes 2 and 3, and no `node` at all spreads them
over every node; within those nodes the group's gateway policy places them
(above), so twenty publishers under `home` over twenty streams hosted 4, 5, 6
and 5 to a node run 4, 5, 6 and 5 to a node.  The node list is a set: `node:3|2` and `node:2|2|3` name the same placement as `node:2|3` and share its pool.  A socket group runs on the worker hosts and names no node.  The
groups of one test may differ in attachment and placement, so forty socket
publishers feeding ten shm subscribers that all read on node 0 — the shape
that loads one node with every reader it has — is

```bash
x2bench -flow:'40,B=/public/bench:40,attach:sock' -flow:'B,10,node:0,attach:shm'
```

`acr atfdb.benchtest:<name> -t` prints a test with its flows beneath it, which is
the pipeline as x2bench reads it.  `x2bench -mode:list -flow:...` resolves flows
given on the command line and prints the worker counts and fanin/fanout they came
to, without contacting a cluster — which is how a flow list is checked for sense.

A stream belongs to one stream group.  A test naming the same stream in two
groups would have the pipeline both write and read it — an echo republishing into
its own input loops forever — so x2bench rejects it and points at the name that
joins the two flows instead.

#### Reading historical data
<a href="#reading-historical-data"></a>

A flow that reads may carry a batch offset, `offset:K`.  Without one, its readers
follow their streams: each attaches at the eof it observes when the test's
streams open and reads whatever the producers publish next.  A follow reader
therefore sees only fresh data, which makes following the wrong tool for a test
that means to measure the reading of historical data: how old the data is would
depend on how closely the reader happens to trail the writers on that particular
run.

The batch offset pins the age of every message read.  The orchestrator knows each
stream's eof at the start of the test (the workers report the eofs their opens
observe) and each stream's per-batch write quota, so the message range any batch
published is a pure function of the batch number.  A flow marked `offset:K` is
issued, in each batch, the range published `K` batches earlier — every message it
reads is `K` batches old by construction, independent of relative worker speeds.

An offset run is `K` batches longer than `nbatch`, to cover both edges of the
shifted window.  In the first `K` batches the readers are issued an empty range
and complete trivially while the producers publish; in the last `K` batches the
producers are issued a zero quota and complete trivially while the readers consume
the final ranges.  With `K` equal to `nbatch` the two sides never overlap: the
whole volume is published first and read afterwards (`cx-refillread_3k`).  With
`offset:1` the sides overlap in every middle batch, the readers draining the
previous batch while the producers advance the frontier
(`cx-refillrace_3k`).  Two consequences of the issued ranges: a pipeline carrying
an offset waits for every participant's report before advancing to the next batch
(an un-offset pipeline lets a lagging reader trail without stalling the
publishers), and such a pipeline may hold only pure producers and offset
consumers, since only a quota'd producer's per-batch write ranges are computable.

A run reports two figures.  PUB sums every worker's writes and SUB every worker's
reads, so a relay counts once on each side and a publish-only test reports a SUB
of zero.  Every worker must move exactly the count its batch assigned it, and a
worker that writes or reads any other count fails the run, naming the worker,
the batch and both counts.

Each batch prints a `report.x2bench_batch` line with both rates as it ends, and
every run ends with a results table, one row per test, in MB/s and messages a
second.  The batch line also carries `pub_skew` and `sub_skew`, 1 less the
shortest worker's batch time over the longest on that side: 0 when every worker
finished together, near 1 when some finished early and one dragged.  A schedule
that starves some publishers moves the same bytes in the same time as a fair one,
so the rates cannot tell them apart and the skew can.  The run line carries the
worst batch's skew.  Skew also counts a writer that was slow on its own, so each
writer times how long the platform held it back, waiting for pubcredit or on a
full out buffer.  The batch line reports each wait as the writers' mean share of
their batch time (`pub_wait_credit`, `pub_wait_out`) and the spread of the total
across writers (`pub_wait_spread`), which is near 0 on a platform that holds every
writer back equally.  Loss on the network raises `pub_wait_out` without any fault
in the platform.  `cx-fairgw_1k` is the test built to show it: sixteen
writers over every gateway and thirty-two readers on one, so that gateway
carries both the readers' deliveries and the grants that pace the writers on it.

A reader that follows the live edge also times every message it reads, from
the send time its writer stamped on it to its arrival, and the batch line carries
the worst reader's `lat_p50_usec`, `lat_p99_usec`, `lat_p999_usec` and
`lat_max_usec`.  The run line and the table carry the worst batch's.  The writer
and the reader may run on different worker hosts, whose clocks are synchronized,
so the figure carries what offset remains between them, and `lat_nneg` counts
the messages whose writer's clock ran ahead.  A backlog or batch-offset reader is
not timed.

```
BENCHCAP         MSGSIZE  NPUB  NSUB  FANIN  FANOUT  PUBMB/S  PUBMSG/S  SUBMB/S  SUBMSG/S  P50US  P99US  COLD
x2bench/dev1/x2      128     2     2      1       1        2     19980        4     19980    117    168  Y
```

`-mode:cmp` adds each side's floor, each latency's ceiling and a RESULT column,
and `-mode:list` shows the captured baselines with their floors and ceilings.  Place a proc group with the `attach`,
`node` and `gw` attributes of its flow; the options marked `(worker)` at the end
of `-help` are the orchestrator's, set on each worker it spawns.

#### Reading a run's output afterwards
<a href="#reading-a-run-s-output-afterwards"></a>

Every partition a test publishes to is cut at its eof before the first batch, so
retention keeps everything the test writes.  Each cut lives in an entry under
`/cut/x2bench`, named for the test and the partition, and it stays until the next
x2bench run starts and deletes every entry there.  Read the run's streams by name;
the read finds every record the run wrote, however far past its partitions'
retention the run went:

```bash
echo 'ls /cut/x2bench' | x2cli -r              # the cuts the last run left
x2read '/public/bench-%@..eof'                 # a -flow run's output to /public/bench
x2bench -cut:N -flow:...                       # take no cut, leaving retention free
```

A cut holds retention for every stream of its partition, so the cluster keeps what
a run wrote until the next run.  Delete an entry with `path -del` to release it
sooner.

### Pacing and traffic shapes
<a href="#pacing-and-traffic-shapes"></a>

By default a publisher writes as fast as its out buffer and its pubcredit
allow, and a reader reads as fast as the cluster delivers, so a run
measures the rate the cluster will accept.  A group can instead be given a rate
and a shape, so the run measures what the cluster does under a *chosen* load
rather than the largest one it can sustain — the operating point production
actually runs at, which saturation never is.  A paced producer offers that load,
and a paced reader consumes at it, which is how a slow consumer is modeled.

```bash
x2bench -flow:'8,/public/bench:8,shape:opra,attach:sock'            # OPRA shape, unbounded
x2bench -flow:'8,/public/bench:8,shape:opra,rate:2M,attach:sock'    # the same, offering 2M msg/sec
x2bench -flow:'4,/public/a:4,shape:steady,rate:500K,attach:sock' -flow:'4,/public/b:4,shape:poisson,rate:1M,attach:sock'
x2bench -flow:'8,B=/public/bench:8,attach:sock' -flow:'B,8,rate:100K,attach:sock'   # readers consuming 100K msg/sec
```

A flow with no `shape` is `steady`, and one with no `rate` is unbounded.  The
pair belongs to the proc group and stands on one of its flows: a producer's
publishing flow, or the reading flow of a group that reads.  A relay is paced on
the flow it reads, since its writes follow its reads, and a pace on the flow it
publishes is refused, as is a pace on both of a group's flows.  The rate is the
whole group's, divided over the streams it drives.

A paced reader asks for what its pace owes and no more: once its last fetch has
arrived, it fetches one message per deadline that has passed, then waits for the
next deadline.  A reader whose deliveries arrive slower than its pace falls
behind its schedule and restarts it, the way a publisher held back by a full out
buffer does, so a long stall is never repaid as one burst.

A facade run (nats, otlp) refuses a pace, since its client has no way to hold one, except a
steady rate on an otlp pure producer, which otlptraf holds with its `-rate`.  A reader
attached over shm refuses one too, since its deliveries come in whole records
of up to a hundred messages and overshoot every fetch.

`atfdb.benchprofile` is the table of named shapes; list them with
`acr atfdb.benchprofile:%`.  Four ship today:

- **steady** — a constant inter-message interval.  The baseline the other shapes are read against.
- **poisson** — independent exponential arrivals at the rate's mean.  What an uncoordinated population of clients offers: nearly smooth at a high rate, and genuinely bursty at a low one, which is what such a population actually does rather than a limitation of the model.
- **onoff** — a square wave: the full on-phase rate for a fraction (`duty`) of each cycle (`period`), silence or a low floor (`quiet`) for the rest.
- **opra** — a market-data shape: random bursts arriving over a quiet floor, each decaying linearly from its peak toward `decay` of that peak.

Every shape's long-run mean rate equals the offered rate exactly: switching shape
at a fixed rate reshapes traffic in time, never its volume, so a run of a given
`nmsg` takes about the same wall time whichever shape it names, and two runs
differing only in shape are a controlled comparison of shape alone.  A paced
worker sleeps until its next deadline, at least a millisecond, and measures the
deadlines after it from that one, so the latency of the wake is not added to the
interval: a worker that wakes sends what the sleep owes and is back on schedule,
and the achieved rate is the offered one until the cluster or the worker host
cannot keep up.

At a fixed offered rate the achieved MB/s is not a measurement of the cluster's
capacity — it mostly just echoes the rate back.  So a benchtest names what it
measures in `gate`: `throughput`, the default, or `latency`.  `-mode:capture`
and `-mode:cmp` refuse a throughput test whose flows pace a group, naming the
test.  A latency test is paced on purpose, and capture and cmp take its p50 and
p99 and leave its MB/s alone.

### Every test begins cold
<a href="#every-test-begins-cold"></a>

What the tests before a test left warm in the cluster decides how fast it reads,
so the same test reads differently depending on what ran before it.  x2bench
therefore clears the cluster's read caches before each test starts, and waits
until every node has answered.  Every start clears: a fresh test and an `-nrep`
pass.

The clear needs w on `/sys/cap/cache`.  The `bench` principal holds it, along
with c on `/sys/cap/userproc` for the worker pool, and x2bench speaks as `bench`
when no `-user`, `-r`, `-token` or exported `X2TOKEN` names another principal.
Its token is minted
with the cluster's others when the instance is created, so a run against a local
instance or a cluster whose tokens this host holds needs no flag.  `bench` is
disabled when the cluster is created, and x2's `root` enables it once per cluster
with `user bench -update -enable:Y`.  Until then the gateway refuses the login
and closes the connection, and x2bench prints `x2bench.login_refused` with that
remedy.  A local worker (`-local`) logs in as the principal that `-user` or
`-r` names, with the token it finds by name on the same host, and a worker that
names none is anon.  The principal's `x2db.tblbounduser` rows then raise its
sessions' table bounds on the gateway: `bench` holds 8192 fetches
and 16384 stream roles per session, `root` 8192 and 65536, where anon holds 256 and 4096.  A cluster that
refuses the clear still runs the test, against whatever the previous tests left
warm, and the reading says so:

```ssim
report.x2bench_run  name:ci-sub1x_txn  ...  cold:N
x2bench.rxcache_clear  benchtest:ci-sub1x_txn  cold:N  comment:"clear refused (the principal needs w on /sys/cap/cache, or a node is recorded down); measuring against a warm cache"
```

A baseline captured warm is not comparable with a reading taken cold, so the
regime rides both: a capture records it on the baseline row (`atfdb.benchcap
cold`), and a comparison fails a `cold:N` reading outright rather than judging a
warm number against a cold floor.  The result line carries both regimes
(`cold`, `cap_cold`), so a baseline captured before the regime existed reads as
such.

### How x2bench runs
<a href="#how-x2bench-runs"></a>

**Single run.**  With `-benchtest` empty, x2bench
runs one test synthesized from the command line: it builds the topology
from the `-flow` list (see *Flows* below), sends `-nmsg` messages of
`-msg_size` in `-nbatch` batches, and reports the achieved throughput.
Use this to probe a specific shape that is not in the table.

**Test driver (`-benchtest:<regx>`).**  x2bench loads every
`atfdb.benchtest` record whose name matches the regex, runs them in
turn over a shared worker pool, and prints one results table for the
set, as every run does.  This is the normal way to run the CI suite (`-benchtest:ci-%`)
against a cluster that is already up.  A test reuses the pool while the
pool holds enough workers of each attachment and placement the test
asks for, so the suite is a few minutes rather than a respawn per test;
the pool is torn down and respawned only where a test wants workers the
pool does not hold (see *Three attachments* below).

**Group repeat (`-nrep`).**  A single run or a test-driver run makes
one pass over its selected tests by default.  `-nrep:N` replays the
whole selection N times over the same worker pool, so one invocation
drives a long endurance run with no per-iteration respawn — for
example `-benchtest:cx-% -nrep:100` sweeps the matched set 100 times
against the same workers.  This is distinct from `-nbatch`, which is
the per-test batch count within a single pass: each test still runs
its own `atfdb.benchtest.nbatch` batches (or the command-line
`-nbatch` for a synthesized single run) on every pass.  The results
table reports each figure's median over the passes, and capture and cmp
take the same medians.

**Variants.**  One environment runs under several variants, each with
baselines of its own.  An `atfdb.benchenv` row names a variant and the
`topo_opts` that deploy it.  Deploy the cluster with those options and with
`nickname:<variant>`, so its `x2env` names the variant, and run x2bench against
it with `-name:<variant>`.

**A refused publish ends the test.**  A gateway that will not take a
publish answers it with a reject, and a reject is cheap: no bytes reach a
partition, and the answer comes back in microseconds.  A test whose
publishes were refused therefore finishes early having moved almost
nothing, and the MB/s it divides those few bytes by is enormous — around
15,000 has been seen.  That number is a measurement of how fast the
cluster refuses, and it arrives in the units of throughput, so the floor
gate clears it and `-mode:capture` would write it into the table as a
baseline.  So a nonzero reject count ends the run in every mode, at the
batch that saw it, naming the test, how many publishes were
refused, the reason the cluster gave for the first of them, and the rate
that would otherwise have been reported.  Each batch report carries the
same `n_reject` and `reason` pair as the batch completes, so the log also
says which batch was refused rather than only that the test was.

### Modes
<a href="#modes"></a>
`-mode` selects what a run is for.  The first three run the matched
tests and differ in what happens to the results; `list` runs nothing.

- `-mode:run` (default) — run and report.  No floor gate, nothing
  written.
- `-mode:capture` — run every selected test three times, or `-nrep` times when
  that is more, then upsert each test's figures into `ssimfile:atfdb.benchcap`
  under the key `<netproto>-<test>/<name>`.  A latency test's row takes its
  `lat_p50_us` and `lat_p99_us`, each the median over the passes.  A throughput
  test adds one `atfdb.benchrun` row, `<key>@<runid>`, with this run's median
  MB/s, pass count and cache regime, and its benchcap row becomes the baseline
  of the key's newest `-nkeep` (10) runs: the median of their medians, the run
  and pass counts, the majority regime, and a floor fraction per side from the
  runs' spread (`pub_thresh`, `sub_thresh`): the lowest run over the median,
  less 0.08, at most 0.90, from three runs on.  A fraction from 0.75 up to
  `-cmpthresh` stands, since a floor above a key's own clean runs fails them,
  and x2bench prints `x2bench.spread_low`.  A fraction under 0.75 keeps the row
  at 0, so the gate takes `-cmpthresh`, and x2bench prints
  `x2bench.spread_wide` with exit code 1.  Older runs of the key are
  deleted.  `-runid` names the run in the form of the UTC time,
  `YYYYMMDDTHHMMSS`, which is the default; another form fails as
  `x2bench.bad_runid`, since -nkeep keeps the ids that sort last.  Two
  captures in one checkout race on `benchrun.ssim` and `benchcap.ssim`: run
  one at a time (each CI job has its own checkout).  `x2bench.capture` prints each test's previous
  figures beside this run's (`old_pub_mbsec:...  new_pub_mbsec:...`), and
  `x2bench.baseline` the key's new baseline, so a silent re-baseline can't
  slip by.  The write goes through `acr
  -merge`, so capturing a subset of tests, or capturing on a different
  environment, never drops other rows.
- `-mode:baseline` — rebuild the benchcap row of each throughput key of
  `-name` (and `-benchtest`) from its benchrun rows, as a capture does, and
  delete its runs past `-nkeep`.  It runs nothing.  A CI capture prints each
  benchrun row it writes, and the job prints the env's benchcap and benchcapopt
  rows beside them, so the rows of a capture on a remote env load with
  `acr -insert -write`, and `-mode:baseline` turns them into the baseline.  Load
  the benchcapopt rows too: a baseline with client options and no row stops
  with `x2bench.benchcapopt_changed`.
  A `-name` with no `atfdb.benchenv` row fails as `x2bench.baseline_nokey`,
  and one whose keys hold no benchrun row as `x2bench.baseline_norun`.
- `-mode:cmp` — run, then gate.  cmp runs only the tests that have a
  captured baseline for `-name` (the benchcaps recorded for that
  environment); a benchtest with no baseline there has nothing to
  compare against, so it is skipped and named on an
  `x2bench.nobaseline` line.  When no selected test has a baseline,
  cmp fails with `x2bench.cmp_nobaseline`.  cmp runs `-nrep` passes and
  judges each test on its median over them.  A throughput test whose median
  MB/s falls below its row's `pub_thresh` or `sub_thresh` of its captured
  `mbsec`, or below `-cmpthresh` (default 0.85) when the row holds 0, or a
  latency test whose median `lat_p50_usec` rises above `-cmplat` (default 1.5)
  times its captured `lat_p50_us`, or whose median `lat_p99_usec` rises above
  `-cmplat99` (default 4) times its captured `lat_p99_us`, is marked FAIL and
  x2bench exits non-zero.  A pass that misses the gate prints the cluster's
  delivery-path counters (`x2bench.diag`) and decides nothing.  `-cmptime`
  caps each test's runtime in seconds, using the captured rate.  On a shared
  cluster a throughput pass of 8-10 seconds moves 4-5% (CV) against the next,
  and the rare pass collapses to a tenth, which the median ignores; the median
  of ten passes moves 5% (sd) from one deploy to the next.  A floor of 0.85
  passes a clean rerun and fails a drop of 25%; a drop of 10-15% fails only
  some of the time.  A floor fraction from the runs' spread fails a drop of
  1 - fraction (10-15%) and passes every run it came from.  A latency median moves more between deploys: on one
  InfiniBand env `lat-ack_128_1k` read a p50 of 56 and 47 us and a p99 of 328 and 121 us on
  two deploys of one build, so p99 takes the looser ceiling.  The CI gate
  (atf_ci `envx2_perf%`) runs `ci-pingpong_128`, `ci-pub_txn_128`,
  `ci-zshm_ps50_500`, `ci-pub_cmt_3k` and `lat-ack_128_1k`, five passes each.
- `-mode:list` — print the matched tests (all of them when `-benchtest`
  is empty) in the same table the run modes produce, minus the RESULT
  column; the MB/S and MSG/S columns show the captured baseline of the
  `-name` env.  Beneath the table, one line per test is the command that runs
  that test alone, ending in its name.  Purely local: no cluster contact,
  nothing runs.

Every run mode prints the same line before each test it starts, so a test seen
in a long run can be run again by itself:

```
# x2bench -flow:$'16,/public/bench:16,fanin:4' -nmsg:5M -msg_size:3K  # ci-pub_cmt_3k
```

The line carries the test's flows, message count, size and batch count, and the
options of the run that change what a test does: `-in`,
`-cmd_stream`, `-acklevel`, `-backpressure`, `-cut`, `-local`,
`-user` and `-r`.  A flow's comment is left out.  The test's gate is not an
option, so a latency test run this way reports its latency and gates on
nothing.

`-name` is the benchcap key for whichever mode uses it.  When empty, it
defaults to the cluster's own identity, so a bench pointed at a cluster
knows which environment it is talking to without extra flags.  A capture is
refused when `-name` and `x2env` differ, so a variant's numbers land only
under that variant.

### The tables
<a href="#the-tables"></a>
Three ssimfiles in `data/atfdb/` drive the table scopes:

- `atfdb.benchtest` — the test definitions (`ci-%`): message size and count,
  batch count, the protocol (`netproto`) its data plane speaks, the url (`client_endpoint`) a
  facade test's clients send to when it is not the dealt gateway, and the options
  (`client_opts`) of the client a facade test spawns.  A test loads them as `-netproto`,
  `-client_endpoint` and `-client_opts`, so one queue can mix protocols, endpoints and client
  settings, and the pool respawns when one changes.  Each test's `nmsg` is sized so the test runs long enough to
  reach steady state at the reference environment's throughput, short enough
  that the full suite stays a few minutes.  `gate` says whether a capture and
  a cmp take the test's MB/s or its latency.  The `lat-%` tests are
  `gate:latency`.
- `atfdb.benchflow` — one row per hop of a test's pipeline, keyed
  `<benchtest>:<position>` (see *Flows* above), carrying the endpoints, the
  worker counts, fanin/fanout, the attachment and the placement.  A test's
  flows select its worker attachments and placement.  A test reuses the live
  pool while it covers them; one the pool does not cover tears it down and
  respawns, so keep tests of one attachment adjacent in the catalog and put the
  largest first.
- `atfdb.benchcap` — captured measurements, keyed `<netproto>-<test>/<env>`
  (e.g. `x2-ci-sub2x_txn/dc1-2.eth`), least variable part first: one set of
  figures per protocol, test and environment.  Written by `-mode:capture`,
  compared against by `-mode:cmp` — and cmp's set of tests to run *is* these
  rows for the `-name` environment, so the table doubles as the gate's work
  list.  Every part is a reference: `<netproto>` to `dev.netproto`, `<test>`
  to `atfdb.benchtest`, `<env>` to `atfdb.benchenv`.
- `atfdb.benchrun` — one throughput capture run, keyed `<benchcap>@<runid>`:
  its median MB/s per side, its pass count and its regime.  A key holds at
  most `-nkeep` (10) runs: a capture or `-mode:baseline` deletes the older
  ones.
- `atfdb.benchcapopt` — the options a baseline was captured with, one row per
  benchcap that has some: the test's `client_endpoint` and `client_opts`.  A
  baseline captured with none has no row.  A capture and `-mode:baseline` write
  the row beside the benchcap row.  A capture, a cmp or a rewrite of a key whose
  row's options differ from its benchtest row's stops with
  `x2bench.benchcapopt_changed`, which names the `acr -del` of the baseline: its
  runs measured another load.
- `atfdb.benchenv` — environment variants, keyed by the benchcap env
  label (`dc1-2`, `dc1-2.eth`, `dc1-2.ethuc`).  Each row records the base
  env (the key up to the first `.`) and the `topo_opts` that produce the
  variant — `nettype:int` for Ethernet, `nettype:int,mc:N` for Ethernet
  unicast, and so on.
- `atfdb.benchbasis` — an env gated against another env's baselines.
  `<ci-env>.eth  basis:<ref-env>.eth` makes a cmp or list with
  `-name:<ci-env>.eth` read `<ref-env>.eth`'s rows and print an `x2bench.basis` line.  A capture
  under an env with a basis fails with `x2bench.capture_basis`; capture
  under the basis instead.

### Worker placement
<a href="#worker-placement"></a>
A socket worker runs on a worker host of the cluster's instance.  The
instance names its worker hosts in `data/atfdb/benchhost.ssim`, under the
instance directory that `x2cfg -p` reports as `initdir`.  The file holds one
`atfdb.benchhost` row per host:

```
atfdb.benchhost  benchhost:x2w@bench-1.example.com  dir:release  comment:""
atfdb.benchhost  benchhost:x2w@bench-2.example.com  dir:release  comment:""
```

The key `benchhost` is the ssh destination, `<user>@<host>`, and `dir` is the
directory a worker runs in.  An empty `dir` is the login directory.  x2bench
deals the workers round-robin over the rows, and starts each one with
`ssh -o BatchMode=yes -o ConnectTimeout=10 <user>@<host> bash -c '<command>'` in its `dir`,
holding the session's stdin open so that the worker ends when x2bench does.  So each host must
accept the ssh login with no password, and ssh must know its host key: from
`~/.ssh/known_hosts`, or from the file that `-knownhosts` names.  A line that is not an
`atfdb.benchhost` row stops the run with `x2bench.bad_benchhost`.

A deploy of your own writes the file.  An instance with no such file, and
`-local`, put every worker on the local host (plain bash, no ssh).  The workers
still connect to the cluster's gateways.

Each worker host must hold the x2 binaries in its directory, the same release
that runs the cluster.  x2bench uploads nothing, so refresh the worker binaries
yourself when you point x2bench at a cluster.

#### Container workers
<a href="#container-workers"></a>

A row that names an image (`imgtag`) runs each of its workers in a short-lived
container of that image on the host.  x2bench then sends the host
`exec sudo -n podman run` of the worker, built from the row: the namespace, slice, CPUs
and memory node, the podman options, the environment of the row's network stack from the
x2db netstack rows of the instance, read with its benchhost rows, and the uverbs device of each virtual
function the row names, with `rdma_cm`, so the worker gets none of the gateways' devices
on the same host.  Before it opens its gateway session, x2bench reads from each such host a pool can reach, over
ssh the release directory's absolute path and owner, and each function's uverbs device
from its sysfs directory; a function with none stops the run with
`x2bench.benchhost_noverbs`.  The worker runs as the release's owner, under the host's
`/etc/passwd` and `/etc/group`.  The host needs only sudo and podman; the worker image provides
x2bench's libraries.  x2rel fills the fields from the x2w node's inventory: the
image of the rspec its inventory names for worker containers and that rspec's
podman options and volumes, less those naming a per-node value such as the node's
name; the namespace and functions of its load generators; the slice, CPUs
and memory node of its `poolcpu`; and the deployed topology and its stack.

#### Two attachments: sock and shm
<a href="#two-attachments-sock-and-shm"></a>

A worker reaches the cluster over one of two attachments, and the flow's
`attach` column decides which.  `sock` and `shm` differ only in how the worker
attaches to a data gateway.  The roster of assignable ports comes from
the cluster's gateway-port query: a `sock` group rosters on the real
native-x2 ports, and a uproc group on the shared-memory twin x2bench
synthesizes for every gateway proc, named `<gwproc>/x2shm-0`, modeling
the fact that the same gateway also accepts node-local clients over the
shm bridge.  A group that names a node rosters on
that node's gateways alone.  Each group's workers round-robin their
roster, and a uproc publishing group under `home` takes the gateways of the
nodes that host its streams, so the flows — not a separate flag — choose
attachment and placement, and one pool holds workers of every kind they name.

A worker's attachment is fixed at spawn, so the pool serves a later test
only while it holds enough workers of each attachment and placement that
test asks for.  When it does not, the orchestrator tears the pool down
and respawns it: quit is published to the old workers, and the spawn
waits for the quit's committed echo on the command stream — the new
workers subscribe past it, so they can never receive the old pool's
quit.  Order the catalog so tests of one attachment sit together and the
respawns stay at the attachment boundaries.

A worker assigned a TCP port is an ordinary process that dials
`intf:port`; the orchestrator holds its stdin open, and the worker
exits when that pipe closes, so it cannot outlive the run.  A worker
assigned an shm twin is spawned as a uproc on the platform — x2bench
issues the `userproc` verb for the twin's gateway proc with `-t:native-api`.
The platform starts the worker as a native-X2 client, wires it a
shared-memory bridge to that gateway, and injects the bridge spec into the
worker's `-proc`.  The verb goes out
on the orchestrator's own session with `-session:self`, so the platform kills the
worker when that session dies — the shm counterpart of the TCP worker's
stdin tether.  The worker carries no `-gw` — the bridge spec already
names the connection.  `-backpressure` rides the verb when given, so a worker
that reads claims the hold on what it reads and a run measures a claiming
reader; a worker that only publishes reads nothing and claims nothing.  Its
`lib_x2cli` connection then carries the same bench
traffic — the `Seqmsg`/`TrafMsg`/`Record` publish path, the
`cmd_stream` control channel, and the subscriber fetches — to the
gateway over shmem rather than TCP.  The two attachments differ only in how
the worker reaches the gateway, so the shm selection measures the in-platform
client path against the same test table used for TCP.

The per-test worker map shows each worker's attachment in its GW
column: the `intf:port` it dials, or `:shm` for a worker on a twin
(the NODE column then names the gateway node the uproc runs on).
The shmem and TCP client paths reach different throughput, but their
baselines coexist naturally: a shm test is its own benchtest row (its
flows name the shm attachment) with its own benchcap key, gated like any
other.

`-netproto:nats` measures the facade instead of the native protocol, and it
measures it with the reference NATS client.  `nats` is the natscli binary, which
embeds nats.go, so what such a run reports is what an ordinary NATS client gets
from the gateway.  A worker spawns one client per stream per batch; the client
publishes or consumes that batch's count and writes its measurement to a csv,
and the worker reads that when the client exits.  The binary comes from
`dev.extpkg nats`, and the `x2w` image carries it because the worker hosts are
where it runs.

The worker keeps its bus where every worker keeps it -- a `lib_x2cli`
connection carrying the `cmd_stream` hello, ready and report lines -- and the
client it spawns dials the gateway's NATS port, which is where every message the
test measures goes.  The two endpoints sit on the same gateway proc: the worker
is assigned a nats port and dials the x2 port beside it for control, so a
reading names one gateway however the two planes are split.

A stream group of a facade test is a JetStream stream.  The orchestrator
creates each one before the workers begin, capturing the subject of the
layer's stream path -- `/public/bench-0` is the subject `public.bench-0`
captured by the stream `public-bench-0`, stored at
`/nats/stream/public-bench-0`.  A subject no stream captures is dropped with
a `+OK`, so a bench that skipped the create would measure how fast the
gateway discards.

A publisher runs `nats bench js pub`, and its flow's `ack` picks its mode: `ack:Y`
runs `sync`, which waits for each message's ack, which is the guarantee a stream sync gives the
native transport at acklevel 1, and the default runs `async`, which pipelines them.  A reader runs
`nats bench js consume` off a durable consumer named for the worker and the
stream, so each batch continues where the last one stopped.

The batch's rate is the window the client measured, which its csv carries, and
not the worker's own clock: starting a process costs about a second, and a rate
over that window would report fork and exec as facade latency.  The csv also
carries the client's latency spread, and the worker logs the average and the
99th percentile beside each batch as `x2bench.nats_run`.

Two things a facade test cannot ask for, because the client cannot carry them:
a shape and a rate, whose only counterpart is a sleep between publishes.  A test that
names a pace is refused rather than run at a shape it would not hold.  The one
exception is an otlp producer at a steady rate, which otlptraf's `-rate` holds.

A facade publisher may run either mode.  The gateway holds a produce for every publish awaiting its
ack, and it stops reading a session whose produce queue is at the bound, so an
unbounded publisher is held by TCP instead of growing the gateway: on dc1-3,
five publishers sending a gigabyte in ten batches finish all ten at about
250 MB/s.  An unbounded run raises `proc_mem_high` on the gateways it reaches,
so give the producer `ack:Y` on a cluster somebody else is using.

`-netproto:otlp`, or a benchtest row with `netproto:otlp`, measures the gateway's OTLP
route with otlptraf, the OTLP/HTTP load
sender (txt/exe/otlptraf/README.md).  x2bench sets the endpoint, the units of an export
(`-batch`), the exports (`-max`) and the rate; every other otlptraf option comes from
`-client_opts`.  So `-client_opts:-signal:logs` sends log records, and with no `-signal`
otlptraf sends traces.  otlptraf exports OTLP/HTTP protobuf, as most OTLP clients
do.  The route rides the gateway's http ports (`ssimfile:dev.netprotocarrier`), so an
otlp worker is dealt an http data port.  One message is one unit of otlptraf's `-batch`
(`report.otlptraf.n_unit`): a trace, which by otlptraf's default holds two spans, a log
record, or a metric.  For each stream and batch a
worker runs otlptraf at the flow's `rate:` or unthrottled,
and credits the units and bytes of the exports the gateway took, which the run's
`report.otlptraf` line reports, when it exits.  An export carries 128 units (a trace
export of two-span traces is 256 spans, about 18 KB), which fits the default message
allowance of 64 KB;
when a batch's count is no multiple of 128, a second run of one export sends the rest.  Each
item a run was handed that the gateway did not take is a reject: the items of a failed
export, or the rest of a run that died.  A run sends with `-max`, so an export that finds
`-inflight` full goes out on a later tick and loses no item.  The batch is timed from the first run's spawn, which
counts its start.

The route appends each export to the stream that the `x2db.otlpsink` row of the
token's principal names.  So before the workers begin, the orchestrator makes one
bench principal per stream, `otb` and the head of the path's hash: the user, a
write grant on the stream, the sink rows (the stream's dedup window and the
`x2db.otlpsink` row) and a write token that expires in a day.
The `open` directive hands each writer its stream's token, and the worker gives it
to otlptraf in its environment alone (`OTEL_EXPORTER_OTLP_HEADERS`), never on its
command line.  A second run
finds the principals made.

An otlp run has producers alone: an export lands in its stream as one record of
many spans, which no reader of this worker counts yet.  The worker runs the
`bin/otlptraf` beside it, which every release that holds x2bench stages.

`-client_endpoint`, or a benchtest's `client_endpoint`, sends the same load past X2, to that url, such
as a stock Langfuse's `/api/public/otel`, below which otlptraf posts to each signal's
path (`/v1/traces`), so a collector with no X2 behind it takes the same workers, flows
and rates.  X2 then only coordinates the workers: the orchestrator makes no bench
principal, and a worker gives otlptraf no token.  otlptraf's `-basicauth` names a file
on each worker host of one line `<user>:<password>` (for Langfuse the project's public
and secret key):

```bash
x2bench -netproto:otlp -flow:'2,/otlpbench/lfb:2,rate:1K' -nmsg:120000 -nbatch:1 \
  -client_endpoint:http://<langfuse web>:<port>/api/public/otel -client_opts:-basicauth:<file>
```

An endpoint of `kafka://<host>:<port>` makes each worker's otlptraf produce the
records of the OpenTelemetry Collector's kafka exporter to that broker, such as X2's
own Kafka port, so the run measures the port under the exporter's layout at the
workers' rate, with no Collector setting the pace.  The exporter's settings go in the
same `-client_opts`, such as `-compression:zstd -encoding:otlp_json`.

### Examples
<a href="#examples"></a>
Userproc path — 8 generator uprocs feeding 8 relay uprocs, each a native-X2
client of its node's gateway over the shm bridge:

```bash
x2bench -flow:'8,A=/public/a:8,attach:shm' -flow:'A,R=8,attach:shm' -flow:'R,/public/b:8' -msg_size:1K -nmsg:1M
```

Single ad-hoc run — 8 pubs and 8 subs over 16 streams, 3K messages:

```bash
x2bench -flow:'8,B=/public/bench:16,attach:sock' -flow:'B,8,attach:sock' -msg_size:3K -nmsg:1.2M
```

Run the CI suite against an already-running cluster, ten passes, gated against the
dc1-2 baselines (exits non-zero if any test's median lands below its floor):

```bash
x2bench -benchtest:ci-% -mode:cmp -name:dc1-2 -nrep:10
```

Re-baseline the reference numbers, on the reference cluster (`-name`
defaults to the cluster's own identity):

```bash
x2bench -benchtest:ci-% -mode:capture
```

Show the table with the dc1-2 baselines, without running anything:

```bash
x2bench -mode:list -name:dc1-2
```

Capture the publish tests on a cluster deployed as the Ethernet unicast
variant of dc1-2, with `topo_opts` `nettype:int,mc:N,nickname:dc1-2.ethuc`:

```bash
x2bench -name:dc1-2.ethuc -benchtest:ci-pub% -mode:capture
```

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -proc -- (worker) How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a comma-separated list of key:value tokens, in which a bare token
is the proc id.  The keys are `id`, `prefix`, `in`, `out`, `nick`, `gw` and
`shadow`.  x2sup sets the option on a worker that runs on the shm bridge.

#### -mode -- Operation mode
<a href="#-mode"></a>

#### -flow -- One flow: SOURCE,DEST then any number of key:value attrs; repeat for a pipeline
<a href="#-flow"></a>

#### -wname -- Proc id this process uses on cmd_stream and in reports
<a href="#-wname"></a>

The orchestrator names itself `x2bench-<run>-0` and its workers
`x2bench-<run>-1` through `x2bench-<run>-N`.  Each run mints a new run number,
which keeps a directive from reaching the workers of another run.

#### -nmsg -- Total messages; overrides each selected benchtest's own count
<a href="#-nmsg"></a>

Leave it empty to run each benchtest at the count that its row gives.  A single
run built from `-flow` then sends 1M messages.

Before a test creates its streams, x2bench reads the cluster's `storage`, `part`
and `topo` views and refuses the test with `x2bench.disk_short` when its records
(the test's message count times its message size plus a 64-byte header, once per
commit copy) exceed the room of the store filesystems.  A volume's room is its free
space less its reserve (`reserve_mb` of the `storage` view).  The volumes whose store
directories stand on the host x2bench runs on (an `x2sup -temp` cluster) share the
room of their device; every other store directory counts once as a filesystem of its
own, however many committers of its node list it.  A spread uneven enough to fill
one volume first meets the reserve hold, which refuses publishes.  Lower `-nmsg` or
free the disk.

#### -nbatch -- Number of batches
<a href="#-nbatch"></a>

#### -nrep -- Passes over the selected tests; capture (at least 3) and cmp take each median
<a href="#-nrep"></a>

#### -msg_size -- Message size
<a href="#-msg_size"></a>

#### -cmd_stream -- Command stream for worker coordination
<a href="#-cmd_stream"></a>

#### -acklevel -- Ack level this run measures against: the level each reader fetches at
<a href="#-acklevel"></a>

#### -benchtest -- Run benchtest records matching this regex; empty = one run from the cmdline
<a href="#-benchtest"></a>

#### -local -- Spawn the workers on this host, one process per worker
<a href="#-local"></a>

#### -cmplat -- cmp mode: p50 latency ceiling as a multiple of the captured lat_p50_us
<a href="#-cmplat"></a>

#### -cmplat99 -- cmp mode: p99 latency ceiling as a multiple of the captured lat_p99_us
<a href="#-cmplat99"></a>

#### -name -- Benchcap env key that capture writes and cmp compares against
<a href="#-name"></a>

#### -cmptime -- cmp mode: cap each test's runtime in seconds, using the captured rate
<a href="#-cmptime"></a>

x2bench caps a test by lowering its `nmsg` to what the captured rate sends in
that time.  The default of 3600 seconds leaves nearly every test at its full
length.

#### -cmpthresh -- cmp: floor on median MB/s, fraction of captured mbsec, where the row has none
<a href="#-cmpthresh"></a>

#### -runid -- capture: run id of the benchrun row; empty = the UTC time
<a href="#-runid"></a>

#### -nkeep -- capture, baseline: newest benchrun rows kept per benchcap; older are deleted
<a href="#-nkeep"></a>

#### -token -- Present this token outright, instead of finding one for -user
<a href="#-token"></a>

#### -user -- Authenticate as this principal, using a stored token; empty = bench
<a href="#-user"></a>

#### -r -- Authenticate as root; shorthand for -user:root
<a href="#-r"></a>

#### -hbtimeout -- Idle-drop deadline sec every connection of the run asks for; 0 = framing default
<a href="#-hbtimeout"></a>

Every socket connection of the run asks the gateway to drop it after this many silent seconds:
the orchestrator's, each socket worker's, and each x2cli or x2write the orchestrator runs.  A shm
worker's bridge takes its deadline from its userproc definition.  Each of them is a
single-threaded client whose main loop stops while a write to a stalled disk waits, so the
default, 60, outlasts the stalls of a busy dev box ([txt/rule/x2bench.md](/txt/rule/x2bench.md)).
`atf_x2 stream.scale` sets 2, shorter than its path create, to check that the orchestrator keeps
its connections alive while it waits on a child.

#### -cut -- Cut the partitions each test publishes to, so retention keeps its output
<a href="#-cut"></a>

#### -backpressure -- shm workers: lag band A-B, in records, of a reading worker's claim
<a href="#-backpressure"></a>

A reading worker starts to hold its publishers back once it lags A records
behind.  At B records behind, it forfeits the claim and reads on as an ordinary
reader.  With the option empty, the workers claim nothing.

#### -gw -- (worker) Gateways the worker attaches to, derived from the flow
<a href="#-gw"></a>

#### -netproto -- Protocol of a command-line run (x2|nats|otlp); a benchtest has its own
<a href="#-netproto"></a>

#### -datagw -- (worker) Gateway dealt to this worker (intf:port)
<a href="#-datagw"></a>

A worker that speaks a facade protocol sends its data to this endpoint and
keeps its bus on `-gw`.  A socket worker starts on this gateway, out of the set
that `-gw` names.

#### -attach -- (worker) What the worker's data plane rides on, from the flow's attach
<a href="#-attach"></a>

#### -pubcredit -- (worker) Follow the gateway's pubcredit (Y) or write blindly (N)
<a href="#-pubcredit"></a>

#### -ack -- (worker) Publish each record as a UGPubMsg and count its GUAckMsg
<a href="#-ack"></a>

#### -env -- Cluster an address -gw reaches; picks the stored token
<a href="#-env"></a>

#### -tlsconf -- (orchestrator) x2db.tlsconf row: dial -gw over TLS
<a href="#-tlsconf"></a>

#### -knownhosts -- (orchestrator) Host key file that worker ssh checks strictly; empty: ssh's own
<a href="#-knownhosts"></a>

A file of host keys in the form of `~/.ssh/known_hosts`.  Each worker's ssh
reads only this file and logs in only to a host whose key it holds:
`ssh -o BatchMode=yes -o UserKnownHostsFile=<file> -o StrictHostKeyChecking=yes <user>@<host> bash`.
ssh writes no key anywhere, so x2bench runs where `~/.ssh` is read-only.  The
SDK's `bench.yml` passes the cluster's file, which `deploy.yml` writes.  Empty
leaves ssh to its own files and settings.

#### -client_endpoint -- (facade) URL the clients send to; empty = the dealt gateway
<a href="#-client_endpoint"></a>
Each worker's client sends to this url in place of its dealt gateway, and X2 makes no
bench principal and gives the client no token; see the OTLP section above.  With
`-benchtest` it is refused (`x2bench.client_benchtest`): a row carries its own.  Only an
otlp test takes one (`x2bench.client_endpoint_netproto`).

#### -client_opts -- (facade) Options appended unchecked to each client's command line
<a href="#-client_opts"></a>
The text is split into words at spaces; a quote (`"..."`, `'...'`) groups a value only
at the start of a word or after `:`, and each of `[]{}()` is a word of its own.  Each
worker puts the words on the command line of each client it spawns, right after the
program or the subcommand: otlptraf for otlp, each nats client command for nats.  x2bench reads none of them, so a client option needs no x2bench
change, and the client refuses one it does not know when the worker spawns it.  The
options x2bench sets come after the words, so a client that takes the last value of an
option keeps x2bench's endpoint (`-client_endpoint`), count and rate.  The nats client is the one exception:
its endpoint (`-s`) comes before the subcommand, so an `-s` word replaces it.  A benchtest row carries the same text
in its `client_opts` field, and a native test with client options is refused
(`x2bench.client_opts_native`).  With `-benchtest` the flag is refused
(`x2bench.client_benchtest`): a row carries its own.  A baseline is keyed by the test's
name, so a row with other client options takes a name of its own, and
`atfdb.benchcapopt` records the options each baseline was captured with, so a row
edited after its capture stops capture and cmp (`x2bench.benchcapopt_changed`).

```bash
x2bench -netproto:otlp -flow:'8,/otlpbench/k:8' -client_endpoint:kafka://<host>:9092 \
  -client_opts:'-compression:zstd -encoding:otlp_json'
```

#### -hellosec -- Seconds the pool waits for every worker hello before the first batch
<a href="#-hellosec"></a>

The pool's first batch waits until every worker has said hello or died, and at most
this long after the spawn.  The bound fires only when a worker hangs, since a pool
whose every worker joins starts at once.  A worker missing at the bound prints an
`x2bench.worker_missing` line with its `node`, `running_sec` and `state`.  A worker
built with stock VMA 9.8.84 on a host's network dumps every link of the host about ten
times per interface at start, and the workers of one host queue on its network lock: on
bench hosts of about 60 links one worker started in about 6 s and three in 15 to 20 s.
The VMA that ainst builds carries conf/ainst/vma/scan-once.patch, which dumps the links
once per scan: one VMA startup there took 0.6 s instead of 5.7 s.  An image built before
the patch still starts slowly.
