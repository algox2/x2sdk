## samp_pcaplat: one-way latency from two packet captures
<a href="#samp_pcaplat-one-way-latency-from-two-packet-captures"></a>
NOTE: samp_pcaplat does not exist yet.  This page is its design, written as the
walk-through it will become.

A trading firm sends orders from a strategy host A to an exchange gateway on
host B.  It wants the time each packet takes from A's network card to B's, in
one direction.  Both hosts capture their traffic with `tcpdump`, using hardware
timestamps on clocks that PTP keeps in step.  Each capture alone says nothing
about latency.  The latency of a packet is the difference between its two
timestamps, which sit in two files on two machines.

samp_pcaplat brings the two captures together while they grow.  `x2sync` on each
host sends its capture file into a stream.  One reader merges the two streams
into one sequence in capture-time order, finds each packet in both captures, and
writes latency statistics per flow and per window.  The pairing works the way
`x2snf` pairs a request with its response.

### Running it
<a href="#running-it"></a>
Create the two capture streams on one partition, the output and the snapshot
stream, and start the reader:

```bash
x2cli -r <<EOF
path /public/lat/a/cap.pcap /public/lat/b/cap.pcap -create -p -parent:/sys/txn/part-1
path /public/latstat /public/latstate -create
userproc pcaplat -t:native-api -create -cmd:'samp_pcaplat -in:/public/lat/a/cap.pcap -in:/public/lat/b/cap.pcap -out:/public/latstat -cut:/cut/pcaplat -snap:/public/latstate'
EOF
```

On each host, send a tick to the other host every 100 milliseconds, capture
with nanosecond timestamps, and send the file as it grows.  `-U` makes `tcpdump`
write each packet as it arrives:

```bash
while sleep 0.1; do echo > /dev/udp/hostb/9001; done &      # on host B: hosta
tcpdump -i eth1 -j adapter_unsynced --time-stamp-precision=nano -U -w /var/cap/cap.pcap 'tcp port 9000 or udp port 9001' &
x2sync /var/cap/cap.pcap x2:/public/lat/a      # on host B: x2:/public/lat/b
```

### x2sync carries each capture into a stream
<a href="#x2sync-carries-each-capture-into-a-stream"></a>
x2sync watches the file and sends every block that the file grows by.  Each
record of the stream is an `x2.FileBlock`, which holds a file offset and the
bytes from there.  The stream's records, joined in order, are the file.  x2sync
keeps no local state, so a restarted x2sync reads the stream's last block and
continues after it ([x2sync](/txt/exe/x2sync/README.md)).

A block ends wherever the file happened to end, so it cuts pcap records at any
byte.  The two hosts send independently.  The cluster knows nothing about pcap.

### The reader has two inputs and one checkpoint
<a href="#the-reader-has-two-inputs-and-one-checkpoint"></a>
samp_pcaplat is a native-api userproc built like
[samp_agg](/txt/x2sdk/samples/samp_agg.md).  It calls `CkptAddInput` once per capture.
The library then delivers the records of both inputs to one hook, in the order
of the partition both ride, and names the input of each.  A checkpointing reader
whose inputs span partitions is refused, since records of two partitions arrive
in an order nothing records ([checkpoint.md](/txt/x2/checkpoint.md#a-member-s-state-stream)).

### Blocks become frames
<a href="#blocks-become-frames"></a>
Each input keeps the bytes that follow its last whole pcap record.  A new block
appends to those bytes.  The reader then takes every whole record off the front.
The first record of a capture is its file header, `ietf.Pcaphdr`.  Its magic
number says whether timestamps count micro- or nanoseconds.  Its link type says
how each frame begins.  Every later record is an `ietf.Pcaprec` followed by one
frame.

### The merge orders frames by capture time
<a href="#the-merge-orders-frames-by-capture-time"></a>
Two inputs arrive in the order the hosts happened to send them.  The partition
records that order, so a replay sees it again.  A reader that acted on each
frame as it arrived would still write output that depends on the hosts' timing
rather than on the captures.

Each capture is in time order already.  So the reader queues the frames of each
input, and releases the earliest queued frame once every input has a frame at or
past its time.  The released sequence is the two captures merged by capture
time.  It depends on the files alone, never on the order in which blocks
arrived.  Everything after the merge is a function of that sequence, so the
output is too.

A capture that goes quiet holds the merge, because the reader cannot know that
no earlier frame is coming.  So each host sends a tick, one small UDP datagram to
the other host every 100 milliseconds, on the captured interface.  The capture
filter admits the ticks, so each capture records its own outgoing ticks even
when the other host is silent.  A capture therefore never goes quiet for longer
than a tick, and its latest frame says that it holds no earlier one.  The ticks
that cross the link pair like any other frame, and they show up in the
statistics as one more flow.

The clock comes from the captures because x2sync writes each capture stream at
positions it counts.  The time markers that release a quiet stream in
[samp_agg](/txt/x2sdk/samples/samp_agg.md#the-clock-comes-from-the-records) would take
positions in the same stream, and a stream that carries them refuses a
positional publish.

### A frame's key finds it in the other capture
<a href="#a-frame-s-key-finds-it-in-the-other-capture"></a>
The reader computes a key for each frame: a hash of the IP addresses, the
protocol, the ports and the transport payload.  The key leaves out the TTL and
the checksums, since every router changes them.

The first sighting of a key is parked in a table, as
`lib_xcorr` parks a sample.  The sighting from the
other input completes the pair.  The parked sighting is the earlier one in
merged time, so the latency is the later timestamp less the earlier.  The input
that saw the frame first gives its direction, A to B or B to A.  A second
sighting from the same input is a retransmit, which replaces the parked one.  A
parked frame that waits longer than `-maxlat_ms` of merged time is retired and
counted as lost.

### Windows of capture time carry the statistics
<a href="#windows-of-capture-time-carry-the-statistics"></a>
Each flow, named by its direction, addresses and ports, keeps one latency
histogram per window of capture time.  The histogram is the one x2snf uses, from
`lib_ams`.  A window closes once the merged time passes its end by `-maxlat_ms`,
since no pair for a frame inside it can still arrive.  Then the reader writes
one window message per flow, with the count, the losses, the minimum, the
average, the median, the 99th percentile and the maximum.

### What the snapshot holds
<a href="#what-the-snapshot-holds"></a>
A checkpoint writes everything that the reader holds between records:

- per input, the pcap header and the bytes after its last whole record;
- the merge queues;
- the parked frames;
- the histograms of every open window.

A restart restores these and reads on from the cut.  It writes each window at
the position it took the first time.  A shadow of a new build replays the same
captures and diffs its windows against the stored ones
([checkpoint.md](/txt/x2/checkpoint.md#shadowing-a-reader)).

### The X2 features it uses
<a href="#the-x2-features-it-uses"></a>
| feature                       | in samp_pcaplat               | read about it in |
| ----------------------------- | ----------------------------- | ---------------- |
| files synced into streams     | x2sync on each host           | [x2sync](/txt/exe/x2sync/README.md) |
| checkpoint with two inputs    | `CkptAddInput` twice          | [checkpoint.md](/txt/x2/checkpoint.md#which-processes-can-be-checkpointed) |
| a deterministic merge         | the capture-time merge        | this page |
| a tick releases a quiet input | UDP port 9001 in each capture | this page |
| output at positions it counts | `CkptEmit`                    | [idempotency.md](/txt/x2/idempotency.md) |
| shadow run                    | `-proc:...,shadow:Y`          | [checkpoint.md](/txt/x2/checkpoint.md#shadowing-a-reader) |

### Choices
<a href="#choices"></a>
The cluster can merge streams too.  Put both capture streams on one reserved
partition and read the partition, as [samp_exch](/txt/x2sdk/samples/samp_exch.md) reads
its order entry.  The partition's order is fixed once the cluster has placed the
records, so that output is deterministic as well.  A partition read is root's alone, though, and
the input hook cannot yet tell which stream a partition record came from.  The
capture-time merge needs neither.  Its order is also the order of capture.

### Building it
<a href="#building-it"></a>
- Reuse `ietf.Pcaphdr` and `ietf.Pcaprec`, which the `openacr` package ships.
- Add a mode to `atf_pcap` that writes two captures of the same frames, with
  the second shifted by known latencies.  A comptest sends both through
  `x2sync -follow:N` and checks the windows.

### Caveats
<a href="#caveats"></a>
- One-way latency subtracts the clocks of two hosts, so the result includes
  their offset.  A microsecond answer needs hardware timestamps on clocks that
  PTP keeps in step.  A flow that shows up in both directions has clocks further
  apart than its latency.  With traffic in both directions, the medians of the
  two directions also give the offset, as NTP computes it, when the path is
  symmetric.
- A NAT between the hosts rewrites addresses and ports, so the key misses.  Key
  on the payload alone for such a path.
- `tcpdump -G` rotates the capture into new files.  Sync the directory, and
  x2sync sends each file to a stream of its own.  The reader then has to move
  from one stream to the next, which this design leaves open.
