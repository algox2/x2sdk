## samp_pcapjoin - Sample reader: joins two hosts' pcap captures into one record per request
<a href="#samp_pcapjoin"></a>
samp_pcapjoin answers a question two packet captures can answer together and
neither can alone: how long did each request take on the wire, and how long
inside the gateway?  The client's capture shows a publish leave (t1) and its ack
arrive (t4).  The gateway's capture shows the same publish arrive (t2) and the
ack leave (t3).  Joined, each request yields its round trip, its service time,
and how far apart the two hosts' clocks are.

| field       | value |
| ----------- | ----- |
| `rtt_ns`    | t4 - t1, the round trip the client saw |
| `svc_ns`    | t3 - t2, the time the gateway spent |
| `offset_ns` | ((t2 - t1) + (t3 - t4)) / 2, the gateway's clock less the client's |

The offset is exact when the network takes as long each way.  Its error is half
the difference between the two directions.

### Syntax
<a href="#syntax"></a>
```usage
samp_pcapjoin: Sample reader: joins two hosts' pcap captures into one record per request
Usage: samp_pcapjoin -a:<string> -b:<string> [options]
    OPTION       TYPE    DFLT     COMMENT
    -in          string  "data"   Input directory or filename, - for stdin
    -a           string           Client's capture: a stream of x2.FileBlock, or a pcap file without -proc
    -b           string           Gateway's capture, as -a
    -proc        string  ""       How this process attaches: <proc_id>, or a key:value list
    -out         string  ""       (with -proc) Stream one record per request is appended to
    -cut         string  ""       (with -proc) Cut entry this reader stands on
    -snap        string  ""       (with -proc) Stream this reader writes its snapshot to
    -port        int     8850     Port the x2 gateway in the captures serves
    -maxframe    int     1048576  Largest x2 message the captures may carry
    -window_ms   int     10       Capture time a request waits for its other sightings, ms
    -block       int     61440    (without -proc) Bytes each capture is cut into, as x2sync cuts it
    -fetch       int     4        (with -proc) Blocks one fetch of a capture asks for
    -ckpt_every  int     0        (with -proc) Checkpoint every N positions of both captures; 0 = only on request
    -resume_at   int     0        (without -proc) After this many frames, snapshot, restart from it, go on
    -verbose     flag             Verbosity level (0..255); alias -v; cumulative
    -debug       flag             Debug level (0..255); alias -d; cumulative
    -trace       string  ""       Trace expression: log categories to enable, as category[:filter],...
    -help                         Print help and exit; alias -h
    -version                      Print version and exit
    -signature                    Show signatures and exit; alias -sig
```

### Running it on a cluster
<a href="#running-it-on-a-cluster"></a>
Each host captures its traffic into a growing file, with tcpdump or
[samp_pcapgen](/txt/exe/samp_pcapgen/README.md), and x2sync carries each file
into its own stream.  The joiner runs as a checkpointing userproc that reads
both streams and appends one record per request to a third, which `x2read`
prints.  The two streams ride one partition, created with `path -create
-parent:<partition>`, since a checkpointing reader whose inputs span partitions
is refused.

### Running it on two files
<a href="#running-it-on-two-files"></a>
Without `-proc` the captures are pcap files, and the records are printed.  Each
file is cut into `-block` bytes first, as x2sync cuts it, so the same code reads
both:

```bash
samp_pcapjoin -a:test/samp_pcapjoin/client.pcap -b:test/samp_pcapjoin/gateway.pcap
```

A request both captures saw whole is an `ams.SampPcapjoinMatchMsg`.  One whose
other sightings did not arrive in time is an `ams.SampPcapjoinMissMsg`, whose
unseen times are 0.  Every time is in nanoseconds since the epoch, on the clock
of the host that captured it.

### What a record depends on
<a href="#what-a-record-depends-on"></a>
Every record is a function of the two captures alone, so a joiner killed and
resumed from its checkpoint writes the same records as one that never stopped.
Three rules make that true:

- The merge takes the earliest whole record of the two captures, and only while
  both hold one.  A capture that has gone quiet holds the merge until it speaks
  again, and the other capture's backlog waits in its stream.
- A request times out against the capture time of the last record merged,
  never the wall clock.  That time is capped by the oldest message either
  capture still holds: one behind a tcp gap reaches the joiner only at its
  capture's next frame, and one on a connection that has not confirmed its
  place, after a gap or when the capture joined it midway, only once three
  messages run back to back there.  A request is written as a miss once the
  capped time passes its first sighting plus `-window_ms`.  A connection that
  never confirms is forgotten after a minute of capture time, so a miss is
  written at most that late.
- Each capture is fetched `-fetch` blocks at a time, and a capture holding a
  whole record the merge cannot take yet asks for no more.  Memory holds a few
  blocks per capture plus the requests still open.

On a cluster the joiner publishes its counters as metrics under its userproc
name: `n_match` and `n_miss` count the records it wrote.  The counters of
lib_snf (gaps, retransmissions, decode errors) and of lib_x2cli (`n_ckpt_fetch`,
`n_ckpt_defer`, the ranges a paused capture kept back) publish beside them.
Without `-proc` it prints them as `samp_pcapjoin.trace` after the records.

A clock offset larger than the window makes every request miss twice, once for
each capture's sightings.  A request between two publishes the gateway's
capture missed can also miss: after each gap the flow needs three whole messages
in a row to trust its place again.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -a -- Client's capture: a stream of x2.FileBlock, or a pcap file without -proc
<a href="#-a"></a>

#### -b -- Gateway's capture, as -a
<a href="#-b"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a comma-separated list of key:value tokens, in which a bare token
is the proc id.  The keys are `id`, `prefix`, `in`, `out`, `nick`, `gw` and
`shadow`.  x2sup sets the option when it runs samp_pcapjoin as a native-api
userproc.

#### -out -- (with -proc) Stream one record per request is appended to
<a href="#-out"></a>

#### -cut -- (with -proc) Cut entry this reader stands on
<a href="#-cut"></a>

#### -snap -- (with -proc) Stream this reader writes its snapshot to
<a href="#-snap"></a>

#### -port -- Port the x2 gateway in the captures serves
<a href="#-port"></a>

#### -maxframe -- Largest x2 message the captures may carry
<a href="#-maxframe"></a>

#### -window_ms -- Capture time a request waits for its other sightings, ms
<a href="#-window_ms"></a>

#### -block -- (without -proc) Bytes each capture is cut into, as x2sync cuts it
<a href="#-block"></a>

#### -fetch -- (with -proc) Blocks one fetch of a capture asks for
<a href="#-fetch"></a>

#### -ckpt_every -- (with -proc) Checkpoint every N positions of both captures; 0 = only on request
<a href="#-ckpt_every"></a>

#### -resume_at -- (without -proc) After this many frames, snapshot, restart from it, go on
<a href="#-resume_at"></a>
