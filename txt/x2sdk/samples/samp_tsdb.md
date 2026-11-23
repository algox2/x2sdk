## samp_tsdb: a time-series database from a stream and its indexes
<a href="#samp_tsdb-a-time-series-database-from-a-stream-and-its-indexes"></a>
Great Britain's electricity grid publishes its frequency every 15 seconds and its
generation by fuel every 5 minutes.  A chart of the last hour wants a point every few seconds.
A chart of the last year wants a point a day, with the dips of every second
under it still visible.  The usual stack is a metrics database, a rollup
job per resolution, and a retention policy per rollup, each with its own
storage and its own way to fail.

In samp_tsdb the committers of one X2 stream are the database.  A reader turns
named points into one-second bars.  The multires indexes declared on its output
keep the coarser bars, each in a store with its own retention.  The
only program in the middle is the reader, whose state is a few numbers per
series.  The setup and the options are in the tool reference,
[samp_tsdb](/txt/exe/samp_tsdb/README.md).

### Running it
<a href="#running-it"></a>
Start a local X2 and run `cpp/samp_tsdb/demo.sh load`, which sets up the
streams, the bar reader and the grid source.  The grid source fetches a year of
history from public APIs, which takes a few minutes, and then the new points as
they are published.  Chart the series in the x2ui app "TimeSeries: Energy Grid".

### Points arrive from any source
<a href="#points-arrive-from-any-source"></a>
A point is a line of text in the Graphite form, `<series> <value> [<time>]`.
An MQTT publish without user properties to topic `public/tsdb/points_in`, a Kafka produce without a key
to topic `public.tsdb.points_in`, an `x2write -payload:text` and a text userproc
each store an `x2.RawMsg` on `/public/tsdb/points_in`, the one record the readers
take ([protocols.md](/txt/x2/protocols.md),
[userproc.md](/txt/x2/userproc.md#adapter-modes)).  The grid source is a text
userproc that polls public APIs and prints points.  A new kind of data needs a new source, and
the same reader.

### The reader keeps a run of bars per series
<a href="#the-reader-keeps-a-run-of-bars-per-series"></a>
The reader is a native-api userproc built the way
[samp_agg](/txt/x2sdk/samples/samp_agg.md) is: a cut entry, a snapshot stream,
one input and one output.  Its state is one row per series: the last value,
the open bar of the latest second, and the closed bars not written yet.  A
point joins the open bar of its second, or closes the bars before its own:

```c++
inline-command: src_ed -where:name:samp_tsdb.AddPoint -text
// Take the point VALUE, encoded, at second SEC into SERIES, from a record
// sequenced at second SEQ_SEC.  A point in a later second closes the bars
// before it.  The run then goes out when a silence broke it, since a block
// covers consecutive seconds, and when the point is less than 600 seconds old,
// so a live chart sees the closed bars within a second.  A backfill point waits
// for a multiple of 600 seconds, a silence or a checkpoint, so a year of backfill
// writes a block per 600 seconds of bars.  A point for a second the series has
// closed is dropped and counted, because a multires index drops a bar that lands
// before its metric's open bar.
static void AddPoint(samp_tsdb::FSeries &series, i64 sec, i64 value, i64 seq_sec) {
    bool late = sec < series.end_sec;
    bool join = series.open && sec == series.end_sec;
    if (late) {
        samp_tsdb::_db.trace.n_late++;
    } else if (join) {
        i64_UpdateMin(series.vmin, value);
        i64_UpdateMax(series.vmax, value);
        series.vend = value;
        series.n++;
    } else {
        CloseTo(series, sec);
        if (series.end_sec < sec || sec + 600 > seq_sec) {
            EmitRun(series);
        }
        series.end_sec = sec;
        series.open = true;
        series.vmin = value;
        series.vmax = value;
        series.vend = value;
        series.n = 1;
    }
    if (!late) {
        series.last = value;
        series.last_sec = sec;
        samp_tsdb::_db.trace.n_point++;
    }
}
```

### The committers keep the coarser bars
<a href="#the-committers-keep-the-coarser-bars"></a>
Every committer rolls the blocks it commits up the resolutions of the setup
([index.md](/txt/x2/index.md#a-multires-index)).  A
coarse bar is the bounding box of the bars under it, so a daily bar still holds
the peak second of its day.  The x2ui chart that draws
`/sys/metric` draws this stream too, given its path and its series.

### A second reader runs an alert rule
<a href="#a-second-reader-runs-an-alert-rule"></a>
The same binary with `-event` is a second checkpointed reader of the point
stream.  It writes a record keyed by the series when its rule, such as
`-line:49.8 -hold:5`, below 49.8 for 5 seconds, fires, and another when the series is back
([the event reader](/txt/exe/samp_tsdb/README.md#the-event-reader)).

A checkpointed reader can also run as a shadow
([checkpoint.md](/txt/x2/checkpoint.md#shadowing-a-reader)).  The shadow
resumes from a pinned checkpoint, replays the input, and compares what it would
write with what is stored.  The demo shadows rule b, an event reader, from a
pin taken before a crash and a restart, and the shadow finds every alert record
the same.

### The X2 features it uses
<a href="#the-x2-features-it-uses"></a>
| feature                               | in samp_tsdb                              | read about it in |
| ------------------------------------- | ----------------------------------------- | ---------------- |
| native-api userproc with a checkpoint | the bar reader and the event reader       | [checkpoint.md](/txt/x2/checkpoint.md) |
| a shadow of a checkpointed reader     | the event reader from a pinned cut        | [checkpoint.md](/txt/x2/checkpoint.md#shadowing-a-reader) |
| text userproc                         | the grid source                           | [userproc.md](/txt/x2/userproc.md#adapter-modes) |
| a multires index                      | `bar-1s:10s` to `bar-1s:1d`               | [index.md](/txt/x2/index.md#a-multires-index) |
| a key's history read by window        | `bar-1s[gb.freq]@-2..`                    | [index.md](/txt/x2/index.md#reading-a-key-s-history) |
| MQTT, Kafka and NATS on one stream    | the point and the event streams           | [protocols.md](/txt/x2/protocols.md) |
| ACL on a stream                       | `acl /public/tsdb/bar-1s -addperm:all:-w` | [acl.md](/txt/x2/acl.md) |

### Making it yours
<a href="#making-it-yours"></a>
- Read another format: both readers take a line through `ReadPointMaybe`.
- Change the ladder: the resolutions are the `index` lines of `demo.sh load`,
  finest first, each kept longer than one block span of the next.
