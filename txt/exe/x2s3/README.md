## x2s3 - X2 - S3 export client


### Syntax
<a href="#syntax"></a>
```usage
x2s3: X2 - S3 export client
Usage: x2s3 -bucket:<string> [options]
    OPTION           TYPE    DFLT         COMMENT
    -in              string  "data"       Input directory or filename, - for stdin
    -proc            string  ""           How this process attaches: <proc_id>, or a key:value list
    -gw              string  ""           X2 gateways, comma-separated: host:port, node index or socket path; empty = all
    -token           string  ""           Present this token outright, instead of finding one for -user
    -user            string  ""           Authenticate as this principal, using a stored token
    -r                                    Authenticate as root; shorthand for -user:root
    -stream...       string               Streams to export: a stream name or a gateway-side regex such as /public/%
    -acklevel        int     1            Ack level for reading (durable proposal: 2+)
    -batch_n         int     1000000      Max messages in an object before it is closed
    -batch_mb        int     256          Max MB in an object, as stored, before it is closed
    -batch_sec       double  3600.0       Max seconds an object stays open since its first record
    -idle_sec        double  0.0          Seconds without records before an object is closed (0: off)
    -part_mb         int     8            Compressed MB per part sent to S3; under 6 S3 refuses the upload
    -queue_mb_total  int     4096         Max MB of objects held in memory before x2s3 stops reading; 0 = no cap
    -format          enum    jsonl        Record format inside the object (jsonl|txnmsg)
    -compress                Y            Gzip-compress the object as it is built
    -compress_level  int     1            Gzip level 1-9; 1 is several times cheaper than 6 in CPU
    -bucket          string               S3 bucket for exported objects and manifests (required)
    -region          string  "us-east-1"  AWS region: used for the SigV4 scope and the default S3 host
    -s3_endpoint     string  ""           Override S3 host:port (empty: s3.<region>.amazonaws.com); for a minio, etc
    -s3_prefix       string  ""           Optional key prefix under the bucket for all objects (e.g. env or cluster name)
    -s3_tls                  Y            Use https for S3 requests (set N for a plain-http test endpoint)
    -retry_max       int     8            Max attempts for the startup manifest read; uploads retry via the queue
    -retry_cap_sec   double  30.0         Cap on the delay between attempts, in place and in the upload queue
    -cut             string  ""           Cut entry protecting unexported history; empty disables it
    -seal_sec        double  30.0         Minimum seconds between cut publishes, however many streams advanced
    -tlsconf         string  ""           TLS configuration to dial the gateway with
    -verbose         flag                 Verbosity level (0..255); alias -v; cumulative
    -debug           flag                 Debug level (0..255); alias -d; cumulative
    -trace           string  ""           Trace expression: log categories to enable, as category[:filter],...
    -help                                 Print help and exit; alias -h
    -version                              Print version and exit
    -signature                            Show signatures and exit; alias -sig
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

Two formats: `jsonl` (the `-format` default) and `txnmsg`; more --
Parquet/Delta -- are expected later per the design doc's phasing.

With `-format:jsonl` each line is a JSON object:

```json
{"schema_version": 1, "seq": 48214523, "event_time": 1784642591482000000, "seq_time": 1784642591487000000, "type": "x2.Txnmsg", "value": "eyJmb28iOiJiYXIifQ=="}
```

`seq` is the record's position in its own stream. `event_time`/`seq_time`
are epoch nanoseconds. `type` is the exported message's ctype name, always
`x2.Txnmsg`. `value` is the payload, base64-encoded, with its own
`ams.MsgHeader` framing intact.

`-format:txnmsg` stores each record as the `x2.Txnmsg` it is, byte for
byte, so an object is a run of x2 messages rather than lines. A record's
length spans the whole record, so it delimits itself and every field
survives: what was exported reads back as records and can be replayed. A
stream whose manifest records a different format is skipped, so changing
format means a fresh `-s3_prefix` or bucket.

`-compress` (default `Y`) gzips the object as it is built, so what
travels and what is stored is a `.gz`. It is independent of `-format`,
which names the record schema, not the wire encoding.

`-compress_level` (default `1`) picks the zlib level. One core is this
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
idleness.

Its S3 key is
`<stream-path-without-leading-slash>-<start_seq, 20-digit zero-padded>.<ext>`,
where the extension is the `-format` value, `.gz`-suffixed when
`-compress` is on -- by default
`public/orders-00000000000048214523.jsonl.gz`. Toggling `-compress`
across a restart only affects objects opened afterward, so a stream's
history in the bucket can hold a mix of `.jsonl` and `.jsonl.gz`; a
reader picks the codec from each object's own key, not from the stream
as a whole.

An object is uploaded as a multipart upload while it is still being
built. Records are formatted, and compressed, straight into the part
being filled; a part that reaches `-part_mb` is sent to S3 while
records keep arriving into the next one, and closing the object
completes the upload and advances the manifest past it. Object size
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

An interrupted run leaves an incomplete multipart upload rather than a
half-written object: nothing is ever visible at the object's key until
it is complete. Incomplete uploads are invisible to a listing but are
billed, so a bucket x2s3 writes to wants an
`AbortIncompleteMultipartUpload` lifecycle rule to sweep them.

SIGTERM, SIGINT (Ctrl+C), or SIGUSR1 exits at once, without forcing an
under-threshold object out early -- nothing is lost either way, since
the manifest only ever advances past a completed upload: a restart
resumes from the same position and regenerates whatever was open.
Forcing an early upload on every ordinary stop would fragment the
archive with small objects for no benefit.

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

#### -compress -- Gzip-compress the object as it is built
<a href="#-compress"></a>

#### -compress_level -- Gzip level 1-9; 1 is several times cheaper than 6 in CPU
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

#### -retry_max -- Max attempts for the startup manifest read; uploads retry via the queue
<a href="#-retry_max"></a>

#### -retry_cap_sec -- Cap on the delay between attempts, in place and in the upload queue
<a href="#-retry_cap_sec"></a>

#### -cut -- Cut entry protecting unexported history; empty disables it
<a href="#-cut"></a>

#### -seal_sec -- Minimum seconds between cut publishes, however many streams advanced
<a href="#-seal_sec"></a>

#### -tlsconf -- TLS configuration to dial the gateway with
<a href="#-tlsconf"></a>
