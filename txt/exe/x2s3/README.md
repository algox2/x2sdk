## x2s3 - X2 - S3 export client


### Syntax
<a href="#syntax"></a>
```usage
x2s3: X2 - S3 export client
Usage: x2s3 -bucket:<string> [options]
    OPTION            TYPE    DFLT         COMMENT
    -in               string  "data"       Input directory or filename, - for stdin
    -proc             string  ""           How this process attaches: <proc_id>, or a key:value list
    -gw               string  ""           X2 gateways, comma-separated: host:port, node index or socket path; empty = all
    -token            string  ""           Present this token outright, instead of finding one for -user
    -user             string  ""           Authenticate as this principal, using a stored token
    -r                                     Authenticate as root; shorthand for -user:root
    -stream...        string               Streams to export: a stream name or a gateway-side regex such as /public/%
    -acklevel         int     1            Ack level for reading (durable proposal: 2+)
    -batch_n          int     1000000      Max messages in an object before it is closed
    -batch_mb         int     256          Max MB in an object, as stored, before it is closed
    -batch_sec        double  3600.0       Max seconds an object stays open since its first record
    -idle_sec         double  0.0          Seconds without records before an object is closed (0: off)
    -part_mb          int     8            Compressed MB per part sent to S3; under 6 S3 refuses the upload
    -queue_mb_total   int     4096         Max MB of objects held in memory before x2s3 stops reading; 0 = no cap
    -format           enum    jsonl        Record format inside the object (jsonl|txnmsg|parquet)
    -compress                 Y            Compress as the object is built: gzip, or -pqcodec pages under parquet
    -compress_level   int     1            Level: gzip 1-9, or the Parquet codec level; 1 is the cheapest in CPU
    -bucket           string               S3 bucket for exported objects and manifests (required)
    -region           string  "us-east-1"  AWS region: used for the SigV4 scope and the default S3 host
    -s3_endpoint      string  ""           Override S3 host:port (empty: s3.<region>.amazonaws.com); for a minio, etc
    -s3_prefix        string  ""           Optional key prefix under the bucket for all objects (e.g. env or cluster name)
    -s3_tls                   Y            Use https for S3 requests (set N for a plain-http test endpoint)
    -s3_connect       string  ""           Host:port to dial in place of the endpoint (a fault proxy); TLS keeps its name
    -credfile         string  ""           File under the home dir that sets the AWS_* keys; empty: the environment
    -retry_max        int     8            Max attempts of the startup manifest read and of an upload's abort
    -retry_cap_sec    double  30.0         Cap on the delay between attempts, in place and in the upload queue
    -cut              string  ""           Cut entry protecting unexported history; empty disables it
    -seal_sec         double  30.0         Minimum seconds between cut publishes, however many streams advanced
    -tlsconf          string  ""           TLS configuration to dial the gateway with
    -pqcodec          string  "ZSTD"       Parquet page codec when -compress: a row of serdedb.pqcodec
    -pqpage_kb        int     1024         KiB of values in a Parquet data page before the next page
    -pqbloom          string  ""           Parquet columns with a bloom filter: dotted paths, comma-separated
    -schema_wait_sec  int     30           Seconds a schema key query waits, then is asked again; 0: no deadline
    -group_mb         int     64           MB of Parquet rows, at column-buffer size, in one row group
    -verbose          flag                 Verbosity level (0..255); alias -v; cumulative
    -debug            flag                 Debug level (0..255); alias -d; cumulative
    -trace            string  ""           Trace expression: log categories to enable, as category[:filter],...
    -help                                  Print help and exit; alias -h
    -version                               Print version and exit
    -signature                             Show signatures and exit; alias -sig
```

### Overview
<a href="#overview"></a>

x2s3 reads a configured set of X2 streams and turns each one's messages
into S3 objects; `-format` picks what a record becomes. An object is built
and uploaded as it fills, and closes on a record-count, byte-size, age,
or idleness trigger. Nothing is written to disk on the way. x2s3
resumes from a per-stream manifest object in the same bucket across
restarts, so a crash or an ordinary stop-start does not skip or
duplicate records.

### S3 configuration
<a href="#s3-configuration"></a>

`-bucket` is required. `-region` defaults to `us-east-1` and feeds both
the SigV4 signing scope and the default AWS host
(`s3.<region>.amazonaws.com`); `-s3_endpoint` overrides the host
entirely (a `host:port`, for a minio instance or any other S3-compatible
endpoint), and `-s3_tls:N` switches to plain http for an endpoint that
does not speak TLS. Requests are path-style
(`<host>/<bucket>/<key>`), not virtual-hosted, so the same code reaches
minio (no bucket-subdomain DNS) and AWS alike.

`-s3_prefix` (empty by default) prepends a fixed path under the bucket
to every manifest and batch key -- `-s3_prefix:env/dev1` writes to
`env/dev1/public/orders-manifest.json` instead of
`public/orders-manifest.json` -- so several deployments (environments,
clusters) can share one bucket without colliding at its root.

Log lines carry no timestamp by default, the same as `x2cli`/`x2write`.
Pass `-trace:timestamps` to prefix every line with one, or `-trace:<logcat
regex>` to enable a specific logcat's tracing at runtime instead of
restarting under `-v`.

Credentials are never a command-line flag -- `AWS_ACCESS_KEY_ID` and
`AWS_SECRET_ACCESS_KEY` are read from the environment (the same
convention the AWS tools use), and `AWS_SESSION_TOKEN`, if set, rides along
as the ordinary `X-Amz-Security-Token` header for a temporary STS
credential.

Every `PutObject` (a batch or a manifest) carries an `x-amz-checksum-crc32`
header computed from the exact bytes being sent; S3 validates it against
what it actually received and fails the request on a mismatch, so a
corrupted upload is retried like any other failure instead of a bare 200
masking it.

A failed request (a transport error, a 429, or a 5xx) retries with
exponential backoff (jittered, capped at `-retry_cap_sec`) up to
`-retry_max` attempts; a 404 or other 4xx is not transient and returns
immediately -- retrying "no manifest yet" would only slow down every
ordinary first run.

A batch that closes while an earlier one for the same stream is still
stuck (queued, not yet confirmed in S3) does not retry on every
subsequent rotation -- it waits for `-flush_sec` (default 60s), the
recurring tick that retries whatever is still queued. A batch never
gets abandoned: nothing later in the queue is ever attempted before an
earlier one succeeds, so the manifest can never advance past a gap.

```bash
AWS_ACCESS_KEY_ID=... AWS_SECRET_ACCESS_KEY=... \
    bin/x2s3 -stream:/public/orders -gw:0 -bucket:my-bucket -region:us-east-1
```

Against a local minio for testing:

```bash
AWS_ACCESS_KEY_ID=minioadmin AWS_SECRET_ACCESS_KEY=minioadmin \
    bin/x2s3 -stream:/public/orders -gw:0 -bucket:my-bucket -s3_endpoint:127.0.0.1:9000 -s3_tls:N
```

### Ack level
<a href="#ack-level"></a>

`-acklevel` defaults to 1 (the live edge) -- the same default
`x2read`/`x2write` use. Durable production use should pass
`-acklevel:2`, so x2s3 exports a record only once two nodes hold it.  At level 1
a failover can cancel a record that x2s3 already exported, and its position then
belongs to a different record.  2 is not the default here because a lightly
loaded test cluster can hold a sparse, bursty publish back at level 2 for a long
time (observed directly: a single test message sat undelivered at `-acklevel:2`
while the same message read instantly at `-acklevel:1`).  A real production
stream under steady traffic delivers promptly, but a default that occasionally
waits indefinitely on an idle/test cluster is worse than an explicit flag.

### Stream selection
<a href="#stream-selection"></a>

Each `-stream` argument is either an exact stream name or a gateway-side
regex; the gateway itself expands a regex into one open (and one
delivery stream) per matching stream, so a directory is just a regex
that matches everything under it -- x2s3 needs no separate
directory-walking logic of its own. `%` matches within one path
component, and a trailing `%%` descends recursively (see
[txt/x2/path.md](/txt/x2/path.md)). Multiple `-stream` arguments
combine; a stream matched by more than one of them is still opened
once, not duplicated.

```bash
x2s3 -stream:/public/orders                             # one stream
x2s3 -stream:/public/%                                  # every stream directly under /public
x2s3 -stream:/public/orders -stream:/public/payments    # two explicit streams
```

### Output format
<a href="#output-format"></a>

Three formats: `jsonl` (the `-format` default), `txnmsg` and `parquet`.

With `-format:jsonl` each line is a JSON object:

```json
{"schema_version": 1, "seq": 48214523, "event_time": 1784642591482000000, "seq_time": 1784642591487000000, "type": "x2.Txnmsg", "value": "eyJmb28iOiJiYXIifQ=="}
```

`seq` is the message's position in its own stream. `event_time`/`seq_time`
are epoch nanoseconds: `event_time` is the message's event time, its
`x2.EventTimeMsg`'s, else the record's publish time, and `seq_time` the
record's sequencing time. `type` is the exported message's ctype name, always
`x2.Txnmsg`. `value` is the payload, base64-encoded, with its own
`ams.MsgHeader` framing intact.

`-format:txnmsg` stores each record as the `x2.Txnmsg` it is, byte for
byte, so an object is a run of x2 messages rather than lines. A record's
length spans the whole record, so it delimits itself and every field
survives: what was exported reads back as records and can be replayed. A
stream whose manifest records a different format is skipped, so changing
format means a fresh `-s3_prefix` or bucket.

`-format:parquet` makes each object a Parquet file whose rows are the
Avro bodies (`x2.AvroMsg`) of the stream, for a query engine (Spark, Trino,
Athena) to read in place. An object holds the bodies of one payload schema:
x2s3 reads the schema from `/sys/schema` (see [msgschema](/txt/x2/msgschema.md)),
and a record naming another schema closes the object, so the next one opens
with it. A record waits in x2s3 until its schema has arrived. The columns
come from the schema as parquet-avro makes them: a record is a group, a
union of `null` and one type is an optional column, an array is a `LIST`,
a map a `MAP` with string keys, an enum an `ENUM` string, and the logical types
`date`, `time-*`, `timestamp-*` and `decimal` keep their meaning. A row
holds the body's fields alone; the file's key-value metadata holds the Avro
schema (`parquet.avro.schema`, as parquet-avro writes it; x2s3read reads
the rows back through it) and names the
stream (`x2.stream`), the first and last position (`x2.first_seq`,
`x2.last_seq`), the schema id (`x2.schema`) and the count of payloads in
that span left out (`x2.n_skip`).

A payload that gives no row is left out, and x2s3 prints
`x2s3.parquet_skip` with its stream and position and counts it in the
trace (`n_row_skip`) and in the object's `x2.n_skip`: a payload with no Avro body, a schema that is no Avro
schema or has no Parquet form (a union of two types besides `null`, a
recursive record), or a body that does not decode or has no Parquet form (a
decimal of more digits than its precision, a row of more than 64 MB). The manifest still
moves past its position, and an object whose payloads all gave no row is not
written at all, so x2s3read reports a discontinuity at its positions.

A schema that settled unknown because a key query failed or got no answer
within `-schema_wait_sec` may exist, so the record that names it holds its
stream back: x2s3 prints `x2s3.schema_unsettled`, counts it in the trace
(`n_stream_stall`), and reads the stream again from that record after a
delay that grows with each stall, while the loader asks for the schema
again.  The other streams go on.  When the gateway refused x2s3
`/sys/schema`, no schema settles again, so x2s3 ends with
`x2s3.schema_refused` and exit code 1.

NOTE: an Avro `long` holds 64 signed bits, so a producer that writes an
unsigned 64-bit value as a `long` reads back negative above 2^63.

`-compress` (default `Y`) gzips the object as it is built, so what
travels and what is stored is a `.gz`. It is independent of `-format`,
which names the record schema, not the wire encoding. A Parquet object
compresses each page with the codec of `-pqcodec` (default ZSTD) instead,
so a reader decompresses a column without the rest, and its key carries no `.gz`.

`-compress_level` (default `1`) picks the zlib level, or the level of the
Parquet codec. One core is this
program's scarce resource, and the cheap levels give up little ratio
for a large saving in CPU, so the default is 1 rather than zlib's 6.
Raise it when bytes cost more than CPU; set `-compress:N` when the
payload does not compress, where gzip spends the core for nothing.

### Objects and rotation
<a href="#objects-and-rotation"></a>

Each stream builds one object at a time. The object closes whenever one
of four thresholds fires: `-batch_n` messages, `-batch_mb` megabytes,
`-batch_sec` seconds since its first record, or `-idle_sec` seconds
since its last. A record of several messages that crosses `-batch_n` is
cut there, so an object ends at its `-batch_n`th message and the next one
opens at the message after. `-batch_n`, `-batch_mb` and `-batch_sec` are always
in effect; `-idle_sec` is off by default (`0`), and its clock restarts
on every append, so a stream that keeps producing never rotates on
idleness.  Under `-format:parquet` an object also closes where a record
names another payload schema with a Parquet form, so one object holds
one schema; a run of a schema with no Parquet form goes into the open
object as skipped rows.

Its S3 key is
`<stream-path-without-leading-slash>-<start_seq, 20-digit zero-padded>.<ext>`,
where the extension is the `-format` value, `.gz`-suffixed when
`-compress` is on -- by default
`public/orders-00000000000048214523.jsonl.gz`. Toggling `-compress`
across a restart only affects objects opened afterward, so a stream's
history in the bucket can hold a mix of `.jsonl` and `.jsonl.gz`; a
reader picks the codec from each object's own key, not from the stream
as a whole.

The key holds the stream name as it is, and a request percent-encodes
each segment of it, so a name with `?`, `#`, `%` or a space reaches an
object of its own name.  S3 limits a key to 1024 bytes: a stream whose
manifest or object key would pass that is not exported, and x2s3 logs
`x2s3.key_too_long` for it before any request.

An object is uploaded as a multipart upload while it is still being
built, by an upload of [lib_x2s3](/txt/lib/lib_x2s3/README.md#upload). Records are formatted, and compressed, straight into the part
being filled (a Parquet object holds its rows in columns until they fill
`-group_mb` uncompressed, then writes them into the part as one row group,
and writes the footer as it closes); a part that reaches `-part_mb` is sent to S3 while
records keep arriving into the next one, and closing the object
completes the upload and advances the manifest past it.  An object that
closes before its first part fills goes up as one PUT.  Object size
therefore never bounds memory: a stream holds one part in flight and one
filling, whatever the object grows to.

A part is sealed only when no earlier part of the same object is still
waiting to go up. That one rule is what bounds memory without a
ceiling to tune -- a bucket slower than its stream makes the filling
part bigger rather than making more of them, so a slow bucket costs
memory in proportion to how slow it is, not all at once. A stream whose
rotation fires while its previous object is still finishing starts
filling the next one immediately; that object waits its turn, since only
one object per stream talks to S3 at a time, which is what lets the
manifest stay a single number that only moves forward.

`-part_mb` (default 8) counts bytes as they will be sent. S3 refuses to
complete an upload whose non-final part is under 5 MiB, which is more
than 5 MB, so 6 is the smallest part size that lands; x2s3 refuses to
start below it rather than build objects that never complete.
Under `-format:parquet` a row group flushes at `-group_mb` raw.  Each column
chunk of the group is a dictionary page when its distinct values fit 1 MiB,
then v2 data pages of about `-pqpage_kb` of values each, with statistics and a
CRC; the file ends with the page index of every chunk.

A request that S3 refuses for good (a 403 for wrong keys, a 404
`NoSuchBucket`) ends the object's upload as refused: x2s3 counts it in
`n_upload_refused`, which raises the alarm `s3_refused`, and reads the
object's chunk again after a backoff that grows to `-retry_cap_sec`.  Once
the bucket, the keys or the policy is fixed, the next attempt lands with no
restart.  An object that S3 lost (`NoSuchUpload`) is read again the same way.

An upload that does not land aborts its multipart upload, so its parts leave
the bucket.  An interrupted run leaves an incomplete multipart upload rather
than a half-written object: nothing is ever visible at the object's key until
it is complete. Incomplete uploads are invisible to a listing but are
billed.  The next start aborts the uploads a process that died left
([Unfinished uploads at start](#unfinished-uploads-at-start)), and `x2s3read -abort` aborts them without a
start; an `AbortIncompleteMultipartUpload` lifecycle rule of the bucket is a
backstop.

SIGTERM, SIGINT (Ctrl+C), or SIGUSR1 exits at once, without forcing an
under-threshold object out early -- nothing is lost either way, since
the manifest only ever advances past a completed upload: a restart
resumes from the same position and regenerates whatever was open.
Forcing an early upload on every ordinary stop would fragment the
archive with small objects for no benefit.

### Unfinished uploads at start
<a href="#unfinished-uploads-at-start"></a>

An x2s3 killed in the middle of a multipart object leaves the upload at S3, and S3
bills its parts until an abort.  When the first stream's manifest has been read, x2s3
lists the bucket's unfinished uploads under `-s3_prefix`, once for the process; each
stream waits for that listing before it reads, then aborts the uploads of its own
objects.  Each prints `x2s3.sweep_abort` and counts in `n_sweep_abort`.  The process
begins no upload of a stream before the listing ends, so each upload listed has no
writer.  The scope of a stream is its own keys, never those of a stream whose name
extends it.

A listing that fails prints `x2s3.sweep_failed`, and the streams are read all the same;
`x2s3read -abort` removes the uploads left.  The keys need `s3:ListBucketMultipartUploads` and
`s3:AbortMultipartUpload`.

### Running as a plain binary
<a href="#running-as-a-plain-binary"></a>

The default: an ordinary network client, the same shape as
`x2read`/`x2write`.

```bash
bin/x2s3 -stream:/public/orders -gw:0
```

`-gw` takes a comma-separated list of gateway addresses (a bare node
index resolves through the cluster's own port registry); empty, the
default, targets every gateway node.

### Running as a userproc
<a href="#running-as-a-userproc"></a>

x2s3 can also run attached to a node's gateway over shm, spawned by the
cluster's own `userproc` command instead of connecting over the
network -- see [txt/x2/userproc.md](/txt/x2/userproc.md) for the
mechanism. Pass `-t:native-api`; x2sup appends the `-proc:` argument
automatically, so the exec string itself names no connection flags:

```bash
userproc s3exp -create -cmd:"bin/x2s3 -stream:/public/orders" -t:native-api
```

Two things to know:
- The userproc name cannot start with `x2` (that prefix is reserved for
  cluster processes) -- `s3exp`, not `x2s3exp`.
- Creating a userproc needs the `c` capability on `/sys/cap/userproc`;
  from `x2cli` that means logging in as root (`-r`), not the default
  anonymous session.

`userproc <name> -del` stops it; `userproc` with no arguments lists
what is running.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a proc id or a comma-separated list of `key:value` tokens.
[The -proc: argument](/txt/x2/userproc.md#the-proc-argument) lists the keys.

#### -gw -- X2 gateways, comma-separated: host:port, node index or socket path; empty = all
<a href="#-gw"></a>

#### -token -- Present this token outright, instead of finding one for -user
<a href="#-token"></a>

#### -user -- Authenticate as this principal, using a stored token
<a href="#-user"></a>

#### -r -- Authenticate as root; shorthand for -user:root
<a href="#-r"></a>

#### -stream -- Streams to export: a stream name or a gateway-side regex such as /public/%
<a href="#-stream"></a>

#### -acklevel -- Ack level for reading (durable proposal: 2+)
<a href="#-acklevel"></a>

#### -batch_n -- Max messages in an object before it is closed
<a href="#-batch_n"></a>

#### -batch_mb -- Max MB in an object, as stored, before it is closed
<a href="#-batch_mb"></a>

#### -batch_sec -- Max seconds an object stays open since its first record
<a href="#-batch_sec"></a>

#### -idle_sec -- Seconds without records before an object is closed (0: off)
<a href="#-idle_sec"></a>

#### -part_mb -- Compressed MB per part sent to S3; under 6 S3 refuses the upload
<a href="#-part_mb"></a>

#### -queue_mb_total -- Max MB of objects held in memory before x2s3 stops reading; 0 = no cap
<a href="#-queue_mb_total"></a>

#### -format -- Record format inside the object
<a href="#-format"></a>

#### -compress -- Compress as the object is built: gzip, or -pqcodec pages under parquet
<a href="#-compress"></a>

#### -compress_level -- Level: gzip 1-9, or the Parquet codec level; 1 is the cheapest in CPU
<a href="#-compress_level"></a>

#### -bucket -- S3 bucket for exported objects and manifests (required)
<a href="#-bucket"></a>

#### -region -- AWS region: used for the SigV4 scope and the default S3 host
<a href="#-region"></a>

#### -s3_endpoint -- Override S3 host:port (empty: s3.<region>.amazonaws.com); for a minio, etc
<a href="#-s3_endpoint"></a>

#### -s3_prefix -- Optional key prefix under the bucket for all objects (e.g. env or cluster name)
<a href="#-s3_prefix"></a>

#### -s3_tls -- Use https for S3 requests (set N for a plain-http test endpoint)
<a href="#-s3_tls"></a>

#### -s3_connect -- Host:port to dial in place of the endpoint (a fault proxy); TLS keeps its name
<a href="#-s3_connect"></a>
Opens the TCP connection to this host:port, and keeps the endpoint's name in the
Host header, the signature and the TLS check.  A fault proxy such as toxiproxy
sits there between x2s3 and S3.

#### -credfile -- File under the home dir that sets the AWS_* keys; empty: the environment
<a href="#-credfile"></a>
Names a file under the home directory that sets `AWS_ACCESS_KEY_ID` and
`AWS_SECRET_ACCESS_KEY` in shell syntax.  A file that sets `AWS_SESSION_TOKEN` is
refused (`lib_x2s3.credfile_token`): a file holds a long-lived key, never the
session of another login.  The keys
stay off the command line and out of the environment a child inherits, which lets a
userproc carry its own keys.  A file that is missing or lacks a key ends the start
with `lib_x2s3.credfile`.

#### -retry_max -- Max attempts of the startup manifest read and of an upload's abort
<a href="#-retry_max"></a>

#### -retry_cap_sec -- Cap on the delay between attempts, in place and in the upload queue
<a href="#-retry_cap_sec"></a>

#### -cut -- Cut entry protecting unexported history; empty disables it
<a href="#-cut"></a>

#### -seal_sec -- Minimum seconds between cut publishes, however many streams advanced
<a href="#-seal_sec"></a>

#### -tlsconf -- TLS configuration to dial the gateway with
<a href="#-tlsconf"></a>

#### -pqcodec -- Parquet page codec when -compress: a row of serdedb.pqcodec
<a href="#-pqcodec"></a>

The codec of each page of a Parquet object, a row of `serdedb.pqcodec`, at
`-compress_level`.  `-compress:N` writes UNCOMPRESSED pages whatever it names.
x2s3 refuses to start with a name that has no row (`x2s3.bad_pqcodec`).

#### -pqpage_kb -- KiB of values in a Parquet data page before the next page
<a href="#-pqpage_kb"></a>

The KiB of values a data page holds before the next page starts.  A page ends
where a row ends, so a long row makes a longer page.  A smaller page lets a
reader skip more by the page index, at the cost of more page headers.  x2s3
refuses to start outside 1 to 1048576 (`x2s3.bad_pqpage_kb`).

#### -pqbloom -- Parquet columns with a bloom filter: dotted paths, comma-separated
<a href="#-pqbloom"></a>

The columns that get a split-block bloom filter in each column chunk, as dotted
paths from below the root (`venue.code`), comma-separated.  A reader then skips a
row group that cannot hold a value it looks for.  A path that a schema lacks, or a
boolean column, gives that schema no Parquet form, so x2s3 skips its records
(`x2s3.parquet_skip`).

#### -schema_wait_sec -- Seconds a schema key query waits, then is asked again; 0: no deadline
<a href="#-schema_wait_sec"></a>

A key query that gets no answer in this many seconds expires: its schema settles
unknown, the record that names it holds its stream back, and the query is asked
again.  `-schema_wait_sec:0` turns the deadline off.  Then a gateway that never
answers a key query holds the stream that waits for it for good, and once
`max_schema_miss` queries are out, every stream that names a new schema waits
for room.

#### -group_mb -- MB of Parquet rows, at column-buffer size, in one row group
<a href="#-group_mb"></a>
