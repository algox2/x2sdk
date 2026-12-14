## X2 indexes
<a href="#x2-indexes"></a>

Every record in X2 can be read by its position on the stream it belongs to.  An
index is a structure that the cluster derives from a stream's records, and it
is named `<path>:<name>`.  Most indexes reach a record
by a key that the record itself carries.  Two choices describe such an index.  The key is either an unsigned integer field of
the payload, such as a customer id, which makes a `dense` index, or a string of
bytes, such as the key of a key-value write, which makes a `sparse` one.  And the
index either keeps the newest record of each key, or, declared `-history`, every
record of each key, so that a key's values form a stream of their own.  A
multires index derives something else from a metric stream: each metric's bars
at a coarser period.

[index.md](/txt/protocol/x2cmd/index.md) is the reference for the `index`
command, and [kvstream.md](/txt/x2/kvstream.md) is how a client follows a keyed
stream.

### Starting an instance
<a href="#starting-an-instance"></a>

Every example below runs against a one-node instance on this host, in the order
shown.  Start one, and point the tools at it with `X2INITDIR`:

```bash
export X2INITDIR=temp/idx
x2sup -temp -daemon -proc:dev1.x2sup-0-0 </dev/null
```

Stop it when you are done:

```bash
kill -TERM $(cat $X2INITDIR/dev1.x2sup-0-0.pid)
```

### Declaring an index
<a href="#declaring-an-index"></a>

Name the index as `<path>:<name>`.  A sparse index declared with no `-field`
reads the key of every `x2.KeyedMsg` and the row key of every `x2.SsimMsg`,
which is what a key-value stream wants.  Declare a device registry that keeps
each device's current state, and a device log that keeps every state a device
has reported:

```
$ x2cli <<EOF
path /public/device -create
index /public/device:device -create
path /public/devlog -create
index /public/devlog:devlog -history -create
EOF
index                  indextype  keyspace  nfield  history  defrag  bufsize  from
/public/device:device  sparse     253       2       N        N       0        x2txn-0-0
index                  indextype  keyspace  nfield  history  defrag  bufsize  from
/public/devlog:devlog  sparse     253       2       Y        N       0        x2txn-0-0
```

`-field:<ctype>/<field>` names a message field to take keys from, the way
`gendb.msgfield` publishes it.  A field of an app's own openacr message is
`-field:<schemaid>/<field>`, where the schema id names the message's layout on
`/sys/schema`.  The index reads the messages of the type number the cluster gave
that layout ([msgschema.md](/txt/x2/msgschema.md#writing-an-app-s-openacr-messages)).
The field's type picks the index type, and
`-indextype:dense` or `-indextype:sparse` states it outright.  One index may read
several fields, one per message type it takes keys from, and `-update` adds one
later.  `-indextype`, `-keylen` and `-history` are fixed at `-create`.

With no verb, `index` lists every index the cluster has declared.  Give it a
stream's path for that stream's indexes, or `<path>:<name>` for one index:

```
$ x2cli <<< "index /public/device"
from       index                  indextype  keyspace  stream_id  field                            defrag  bufsize  history  keylen
x2txn-0-0  /public/device:device  sparse     253       1.6        x2.KeyedMsg/key,x2.SsimMsg/pkey  N       0        N        0
```

The cluster declares the indexes of `/sys/cmd`, `/public/anon` (where `x2write`
writes by default) and `/public/imdb` (the store the RESP front end uses), and
one on each Kafka group's state stream.  All of them keep one value per key.

A declaration is a row of the cluster's tables: one `x2db.index` row per index,
keyed by its address, and one `x2db.indexfld` row per field it reads, keyed
`<index>@<ctype>/<field>`.  A reader of the tables, x2ui among them, lists a
stream's indexes from those rows:

```
$ x2read -r '/sys/cmd[x2db.index:]..[x2db.indexg]'
x2db.index  index:/public/anon:kv  stream_id:1.3  keyspace:253  builtin:N  indextype:sparse ...
```

### Writing keyed records
<a href="#writing-keyed-records"></a>

`x2write -payload:keyval` writes each `key: value` line as a keyed message.
Write three devices and two later reports from sensor-17 to both streams, then
retire sensor-04 with a keyed message that carries the delete flag:

```bash
cat > devices.txt <<'EOF'
sensor-17: online fw=2.1
sensor-04: online fw=2.0
gateway-2: online fw=5.3
sensor-17: online fw=2.2
sensor-17: offline fw=2.2
EOF
for s in /public/device /public/devlog; do
    x2write -payload:keyval -printacks:N $s < devices.txt
    x2write -payload:x2msg -printacks:N $s <<< 'x2.KeyedMsg  flags:"x2.KeyedFlags  del:Y"  key:sensor-04'
done
```

Every record gets the position index, and it needs no declaration:
`x2read '/public/device@..eof'` reads the six records, `@5` the delete, and
`@-2..` the last two and then each new one as it lands.

### Reading keys
<a href="#reading-keys"></a>

A key in brackets after the path reads the key's newest record:

```
$ x2read '/public/device[sensor-17]'
sensor-17:offline fw=2.2
$ x2read '/public/device[sensor-04]'
x2read.error key:sensor-04  comment:"Record not found"
$ x2read '/public/device[]'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/device  data:"gateway-2:online fw=5.3"
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/device  data:"sensor-17:offline fw=2.2"
$ x2read '/public/device[s]..[t]'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/device  data:"sensor-17:offline fw=2.2"
```

A read of one key prints its record as written.  Any other key read is a row
read, and prints each record as one `report.x2read_record` line, its text
quoted, so the bytes a writer chose never start a line of their own
([x2read](/txt/exe/x2read/README.md#reading-keyed-rows)).

`[]` reads every live key, `[sensor-%]` every live key that starts with
`sensor-`, and `[a]..[b]` the keys from `a` up to but not including `b`.  Keys
sort by their bytes, so `user/10` comes before `user/9`.  A bracket writes a
`]`, a `%` or any other byte of a key as `%` and two hex digits.  A deleted key
reads as not found, while its delete is still a record on the stream.  Several
keys on one command line ride one query:

```bash
x2read '/public/device[sensor-17]' '/public/device[gateway-2]'
```

Follow keys with `@..`: `x2read '/public/device[sensor-%]@..'` prints every
live key under `sensor-` and then each change as it lands
([kvstream.md](/txt/x2/kvstream.md#subscribing)).

A key read sees every write the reader was told had landed.  The `x2cli`
console's `read` takes the same addresses.

### Reading a key's history
<a href="#reading-a-key-s-history"></a>

On an index declared `-history`, `@` after the key reads the key's values by
position, 0 being its oldest.  A delete is a value too:

```
$ x2read '/public/devlog[sensor-17]@'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/devlog  data:"sensor-17:online fw=2.1"
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/devlog  data:"sensor-17:online fw=2.2"
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/devlog  data:"sensor-17:offline fw=2.2"
$ x2read '/public/devlog[sensor-17]@-2..'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/devlog  data:"sensor-17:online fw=2.2"
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/devlog  data:"sensor-17:offline fw=2.2"
$ x2read '/public/devlog[sensor-17]@0'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/devlog  data:"sensor-17:online fw=2.1"
$ x2read '/public/devlog[sensor-17]@eof-1'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/devlog  data:"sensor-17:offline fw=2.2"
$ x2read '/public/devlog[sensor-04]@'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/devlog  data:"sensor-04:online fw=2.0"
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/devlog  data:'x2.KeyedMsg  expires:1969-12-31T19:00:00  flags:"x2.KeyedFlags  del:Y  ..."  msglen:33  key:sensor-04'
```

`@N..M` reads values N up to but not including M, and `@eof-1` is the same
record as the bare key.  An index without `-history` keeps no old values, and
refuses the read:

```
$ x2read '/public/device[sensor-17]@'
x2read.gw_error  reason:"Unsupported operation"  text:"this index keeps one value per key; declare it with -history to read a key's history"
```

### Cutting keys to a width
<a href="#cutting-keys-to-a-width"></a>

`-keylen:N` indexes each key by at most its first N bytes, so every key that
begins with the same N bytes shares one key of the index.  Group hosts by the
site their name begins with:

```
$ x2cli <<EOF
path /public/host -create
index /public/host:host -keylen:3 -history -create
EOF
$ x2write -payload:keyval -printacks:N /public/host <<'EOF'
nyc-web01: up
sfo-db01: up
nyc-db02: degraded
EOF
$ x2read '/public/host[]'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/host  data:nyc-db02:degraded
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/host  data:sfo-db01:up
$ x2read '/public/host[nyc-web01]'
nyc-db02:degraded
$ x2read '/public/host[nyc]@'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/host  data:nyc-web01:up
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/host  data:nyc-db02:degraded
```

A reader's key is cut the same way, so `[nyc-web01]` reads key `nyc`, whose
newest record is nyc-db02's.  The history of `nyc` holds every host of the site,
and a reader scans it for its own.  A key shorter than N bytes is held whole.

### A dense index
<a href="#a-dense-index"></a>

A dense index takes its key from an unsigned integer field, and a reader writes
the id in decimal.  Index a stream of user records by user id:

```
$ x2cli <<EOF
path /public/users -create
index /public/users:byuser -field:ams.SampMengNewUserReqMsg/user -create
EOF
$ x2write -payload:x2msg -printacks:N /public/users <<'EOF'
ams.SampMengNewUserReqMsg  user:300
ams.SampMengNewUserReqMsg  user:5
ams.SampMengNewUserReqMsg  user:7
ams.SampMengNewUserReqMsg  user:5
EOF
$ x2read '/public/users:byuser[]'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/users  data:"ams.SampMengNewUserReqMsg  user:5"
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/users  data:"ams.SampMengNewUserReqMsg  user:7"
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/users  data:"ams.SampMengNewUserReqMsg  user:300"
$ x2read '/public/users:byuser[6]..[400]'
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/users  data:"ams.SampMengNewUserReqMsg  user:7"
report.x2read_record  seq:<n>  stream_id:<id>  path:/public/users  data:"ams.SampMengNewUserReqMsg  user:300"
$ x2read '/public/users:byuser[5]' -hdr | grep -o 'stream_seq:[0-9]*'
stream_seq:3
```

Ids sort by number, and `[5]` answers the second record of user 5, at stream
position 3.  A dense index declared `-history` keeps every record of each id, as
the context ledger's index over its event stream does.  It can sit beside the
index above, over the same field:

```
$ x2cli <<< "index /public/users:byuser_all -field:ams.SampMengNewUserReqMsg/user -history -create"
index                     indextype  keyspace  nfield  history  defrag  bufsize  from
/public/users:byuser_all  dense      1         1       Y        N       0        x2txn-0-0
```

The new index covers the records written after its declaration, so write a few
more, and an `@` after an id reads the id's records by position, as it reads a
key's history:

```
$ x2write -payload:x2msg -printacks:N /public/users <<'EOF'
ams.SampMengNewUserReqMsg  user:5
ams.SampMengNewUserReqMsg  user:7
ams.SampMengNewUserReqMsg  user:5
EOF
$ x2read '/public/users:byuser_all[5]@' -hdr | grep -o 'stream_seq:[0-9]*'
stream_seq:4
stream_seq:6
$ x2read '/public/users:byuser_all[5]@-1..' -hdr | grep -o 'stream_seq:[0-9]*'
stream_seq:6
$ x2read '/public/users:byuser_all[5]@0' -hdr | grep -o 'stream_seq:[0-9]*'
stream_seq:4
```

The positions count the id's own records from 0, and
`x2read '/public/users:byuser_all[5]'` reads the newest one.  A read of the
newest N records, such as `@-1..`, returns at least N: while the id is being
written the answer may also carry older records, and a client that wants
exactly N keeps the newest N.

### Defragmenting a dense index
<a href="#defragmenting-a-dense-index"></a>

Reading one id's history of a `-history` index costs a disk read per record.
Turn on defragmentation to have the cluster keep each id's records next to each
other, which makes a history read cost fewer reads:

```
$ x2cli <<< "index /public/users:byuser_all -defrag -bufsize:16384 -update"
index                     nfield  defrag  bufsize  from
/public/users:byuser_all  0       Y       16,384   x2txn-0-0
```

Defragmentation writes every indexed record twice, and `-bufsize` sets how
many bytes of one id's records are gathered before they are written together.
`bufsize` changes freely, and `defrag` once set stays set.

### A multires index
<a href="#a-multires-index"></a>

A bar is the bounding box of a metric's value over a period: the least and the
greatest value, the value at the end, a sum, and a count of changes
(`x2.MetricBar`).  A metric stream carries one record per metric per block, an
`x2.MetricBlockMsg` holding the metric's one-second bars over 30 seconds.  The
stream declares a keyed index on the block's metric, with history, so each
metric's blocks read back in order.

A multires index keeps the stream's bars at a coarser period.  Declare 30s,
15m and 8h, and the cluster derives 30-second bars from the stream's bars,
15-minute bars from the 30-second ones, and 8-hour bars from the 15-minute
ones.  A coarse bar keeps the peaks of every bar under it, since it is their
bounding box.  Each resolution keeps a retention of its own: a day of 30-second
bars, a year of 8-hour bars.  A resolution groups its bars in blocks of
`-nbar` bars, which the example below sets so that a block covers one period
of the next coarser resolution, as thirty 30-second bars cover 15 minutes.  A
resolution is read as `<path>:<resolution>[<metric>]@<range>`.

Declare a resolution over a stream whose keyed index keeps each metric's blocks
with history, finest first, and read one metric's blocks at it by window:

```
index /public/met:metric -history -field:x2.MetricBlockMsg/metric -create
index /public/met:30s -indextype:multires -period:30 -nbar:30 -max_age:86400 -create
index /public/met:15m -indextype:multires -period:900 -nbar:32 -max_age:2592000 -create
index /public/met:8h -indextype:multires -period:28800 -nbar:3 -max_age:31536000 -create
x2read '/public/met:30s[m0001]@'
x2read '/public/met:30s[m0001]@-4..'
```

A read answers one `x2.MetricBlockMsg` per block the resolution holds,
oldest first, and a window that runs to the end closes with the bars not yet in
a block: the closed bars, then the open bar.  The window counts blocks, as a
key's history counts records.  A key read of a resolution,
`/public/met:30s[m0001]`, answers the metric's newest block, and a key range,
`/public/met:30s[]`, each metric's newest block in key order; neither includes
the bars not yet in a block.  A resolution read with a window and no metric is
refused.  A resolution's settings are fixed when it is declared, and `-update`
refuses it.  After the declaration or a committer restart the cluster builds
each metric's bars from the history below, a few metrics at a time; until the
build reaches a metric, its read ends `Query answer short`.

`-period` is the bar's length in seconds, `-nbar` the bars to a block, and
`-max_age` the seconds the resolution keeps a block.  A bar's `nsec`
counts the seconds it covers and `vsum` adds up how far the value stood above
`vmin` at each of them, so its mean is `vmin + vsum / nsec`.  The last bar of a
read is the metric's open bar, which takes in only the bars the resolution
below has closed.  A metric's bar closes when the metric's next block lands in a
later period, or, for a metric that has fallen silent, once the log time (the
sequencing time of the stream's newest record) passes the bar's end by a period.

### A cluster's own metric history
<a href="#a-cluster-s-own-metric-history"></a>

A cluster whose topology sets `metrichist:Y` keeps its own metrics in
`/sys/metric`.  The production clusters, dev3 and the larger dev topologies set it.
The cluster creates the stream, and declares its keyed index and the multires
resolutions 30s, 15m and 8h.  Each node's monitor writes its own node's metrics
there.  A metric's key is
`<x2node>/<metric>`, as in `node-0/x2txn-0-0.stream`:

```
x2read '/sys/metric[node-0/x2txn-0-0.stream]@-2..'
x2read '/sys/metric:30s[node-0/x2txn-0-0.stream]@'
```

The monitor publishes each metric's one-second bars a block of 30 at a time, so
the bars of the current block have not reached the stream yet.  Ask for a metric
flush to read them: `x2read -flush` asks the metric's monitor to publish them
first, and reads once they are in the stream.  The flush is optional, so a read
never makes the monitor write on its own.

```
x2read -flush '/sys/metric[node-0/x2txn-0-0.stream]@-2..'
```

A flush cuts the metric's current block short, and the next block starts where
it ended.  A multires resolution is fed the flushed bars at once, so a flushed read
of `:30s` closes with an open bar that covers the flush.

### Costs
<a href="#costs"></a>

| index             | entries                                   | under retention                                                              | read |
| ----------------- | ----------------------------------------- | ---------------------------------------------------------------------------- | ---- |
| position          | one per record per axis                   | free: a position goes with its record                                        | `path@seq`, `path@a..b` |
| one value per key | one per live key, and one per deleted key | a live key's current record outlives its retention, unless its expiry passed | `path[key]`, `path[a]..[b]`, `path:name[id]` |
| `-history`        | one per indexed record                    | entries go with their records                                                | the above, plus `path[key]@range` and `path:name[id]@range` |
| resolution        | one block per metric per block span       | the resolution keeps blocks for its own age                                  | `path:name[key]@range` |

An index of one value per key costs what its live keys cost, whatever the write
rate.  A `-history` index costs more for every key, which pays where a key's
values are worth keeping, as a ledger's are.

A resolution's bars cost about 9 bytes each, record and index included.

### Ingest rate
<a href="#ingest-rate"></a>

Eight `x2write -payload:keyval` processes wrote 2M keyed records of 43 bytes,
each a 16-byte key such as `device/1/0000000` and a short value, into one stream
of a one-node `dev1` instance on an AMD EPYC 7702P.  One stream is one partition,
and the clock stopped when the last key of every writer read back:

| index             | keys a second, one partition | keys a second, ten partitions |
| ----------------- | ---------------------------- | ----------------------------- |
| one value per key | 1.1M                         | about 11M |
| `-history`        | 320K                         | about 3.2M |

One partition sets the rate of an index.  `x2write` packs about 500 keyed
messages into each record it sends, and a key written as a record of its own
costs the cluster more than a key in a packed record.

The ten-partition column multiplies by ten, since partitions share nothing on the
write path.  It holds while the cores, the writers and the network deliver ten
times the records.  Here the eight writers handed over 2M records in 0.7 seconds.

### Caveats
<a href="#caveats"></a>

- An index covers the records committed after its declaration, and a field added
  with `-update` covers the records after it.  Declare the index before the first
  record it should cover is written.
- A stream holds one index of one value per key, sparse or dense.  A second is
  refused with `index: /public/device already has a keyed index`.  A dense index
  declared `-history` can sit beside it.
- A key's history covers the stream's retention window.  The newest value
  outlives it, since the cluster keeps each live key's current record readable
  after retention drops it.
- A key whose `x2.KeyedMsg` sets `expires` reads as absent once that time passes,
  as a deleted key does: a key read says `Record not found`, and a read of a key
  range leaves it out; a history read still lists its values.  The cleaner drops
  such a key, with its history, in place of keeping it: when retention retires its
  current record, or, for a key that expires later than that, such as
  `SET k v EX 86400` on a stream kept an hour, within a cleaner walk of its
  expiry.  Redis `SET` with `EX`, `PX`, `EXAT` or `PXAT` sets it, and
  x2gw's OTLP route sets each trace's to the time its partition's `retsec` frees
  it.
  A deleted key keeps its history until retention drops its delete, and a key
  written again after that starts a new history.
- x2read refuses a history window whose end depends on how many values the key
  has, such as `@eof-2` or `@..-1`, with `x2read.bad_range`.
- A history of a key the stream never held prints nothing, where a read of the
  key itself says `Record not found`.
- On a `-keylen:N` index, retention keeps one record for each shared key, and a
  delete of a longer key leaves the shared key bound.
- x2read prints a message of a namespace it does not link as raw bytes.
- An x2read with no principal is refused `/sys/cmd` with `Unauthorized`.
  `-user` names a principal, and `-r` reads as root.
- A multires index needs each metric's blocks committed in time order.  A bar
  that lands before its metric's open bar is dropped.
- A resolution rebuilds its open bars from the data below it, so the
  resolution below must retain at least one block span of this one: fifteen
  minutes of one-second bars under a 30s resolution of 30 bars to a block.
- After a crash a resolution's bars catch up minutes after the cluster starts;
  a clean stop writes them first.  A resolution keeps blocks somewhat longer
  than its `-max_age`.
- Declare a stream's resolutions finest first.  A resolution declared between
  two existing ones takes the coarser one's input from then on.
