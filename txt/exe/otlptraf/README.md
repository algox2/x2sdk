## otlptraf - OTLP load sender: send synthetic or replayed OTLP batches, or Prometheus remote_write requests, over HTTP or Kafka at a set rate
<a href="#otlptraf"></a>
otlptraf sends an OTLP load to one endpoint, such as x2gw's OTLP route or a Kafka
broker, and reports how the endpoint took it.  An export is one batch:

- a synthetic trace batch (an `ExportTraceServiceRequest`), logs batch (an
  `ExportLogsServiceRequest`) or metrics batch (an `ExportMetricsServiceRequest`),
  whose resource, scope and items are the otlppb tuples of `ssimfile:x2db.otlpsynth`,
  with ids, times and values otlptraf sets for each export;
- or the next line of a `-replay` file of recorded OTLP JSON batches;
- or, under a `prom://` or `proms://` URL, a Prometheus remote_write 1.0 request
  ([Remote write](#remote-write)).

The scheme of `-url` picks the framing that carries each export.  Under `http://` or
`https://` an export is one POST to `/v1/traces`, `/v1/logs` or `/v1/metrics`.  Under
`grpc://` (HTTP/2 in clear text) or `grpcs://` (over TLS) an export is one gRPC call of
its signal's Export rpc, one length-prefixed protobuf message.  Under
`kafka://` an export becomes Kafka records in the layout that the OpenTelemetry
Collector's kafka exporter writes (otelcol-contrib 0.166.0), produced to the broker's
partitions: the same topics, keys, headers and values, at otlptraf's own rate.  Under
`prom://` (clear text) or `proms://` (over TLS) an export is one remote_write POST, as a
Prometheus server sends it.

One process holds one rate in exports a second, with up to `-inflight` exports in
flight.  An HTTP export or a remote_write request passes when the endpoint answers a 2xx
and its `partialSuccess` rejects no item, which an empty body never does; a gRPC export
passes when the endpoint answers 200, `grpc-status` 0 and a response that rejects no item;
a Kafka export passes when every Produce request of its records is answered with no error.  Every other answer, and a transport error, is a failure: the
first ten print as `otlptraf.fail`, all count, and any failure makes the exit code
nonzero.  The header of each request, such as the bearer token, comes from
`OTEL_EXPORTER_OTLP_HEADERS` as the OpenTelemetry SDKs read it (`k=v` pairs split on
`,`, the value percent-decoded), so a token stays off the command line, and
`-basicauth` adds a Basic `Authorization` header from a file; under Kafka
those pairs are the client metadata that `-include_metadata_keys` and the
`*_from_metadata_key` flags read, as the Collector reads an HTTP request's headers.
Over TLS (`https://`, `grpcs://`), `OTEL_EXPORTER_OTLP_CERTIFICATE` names the CA file
that verifies the server, and `OTEL_EXPORTER_OTLP_CLIENT_CERTIFICATE` and
`OTEL_EXPORTER_OTLP_CLIENT_KEY` name the client certificate and its key, which an mTLS
port of x2gw reads as the principal.

Under `-v`, otlptraf prints an `otlptraf.progress` line each second.  At the end it
prints one `report.otlptraf` line: exports started, passed and failed, items rejected, exports
deferred, spans, log records, metrics, units of `-batch` (`n_unit`: traces, log records
or metrics; each item of a `-replay` export), Kafka records, value bytes, rates, and the
latency of an answered export at p50, p99 and max.  For the exports an HTTP or gRPC
endpoint answers, `answer_code` counts the answers by status as `code=count` pairs, such
as `200=8,400=1`, failures included, and `n_answer_byte` adds up the answer body bytes of
the passed exports; a Kafka run leaves `answer_code` empty and `n_answer_byte` 0.  x2bench runs otlptraf for
`-netproto:otlp`, counts one message per unit, and reads that line.

```bash
# send 128-trace exports to a gateway at 200 exports/s for 10 s
OTEL_EXPORTER_OTLP_HEADERS='Authorization=Bearer%20x2-<id>.<secret>' \
    otlptraf -url:http://127.0.0.1:8080 -batch:128 -rate:200 -dur:10

# replay recorded Claude Code batches, unpaced, 16 in flight, gzip, 10,000 exports
otlptraf -url:http://127.0.0.1:8080 -replay:test/otlptraf.batches.jsonl -rate:0 -gzip -max:10K

# print two synthetic log exports as OTLP JSON and send nothing
otlptraf -print -signal:logs -batch:2 -max:2 -seed:1

# print one synthetic metrics export as OTLP JSON
otlptraf -print -signal:metrics -batch:3

# produce 1,000 trace exports to a Kafka broker, one record per trace, keyed by trace id
otlptraf -url:kafka://127.0.0.1:9092 -partition:traceid -rate:500 -max:1K

# print the Kafka records of one log export as the exporter writes them, as OTLP JSON
otlptraf -print -url:kafka://127.0.0.1:9092 -signal:logs -encoding:otlp_json -batch:2 -seed:1

# remote-write requests of 100 series of 2 samples to a gateway's /api/v1/write, 50 a second for 10 s
OTEL_EXPORTER_OTLP_HEADERS='Authorization=Bearer%20x2-<id>.<secret>' \
    otlptraf -url:prom://127.0.0.1:8080 -batch:100 -samples:2 -rate:50 -dur:10

# print one remote_write request of 2 series and decode it
otlptraf -print -url:prom://127.0.0.1:8080 -batch:2 -samples:2 | pbapi -decode -msg:prompb.WriteRequest
```

### Syntax
<a href="#syntax"></a>
```usage
otlptraf: OTLP load sender: send synthetic or replayed OTLP batches over HTTP, gRPC or Kafka at a set rate
Usage: otlptraf [options]
    OPTION                          TYPE    DFLT              COMMENT
    -in                             string  "data"            Input directory or filename, - for stdin
    -url                            string  ""                Endpoint: http(s)://, grpc(s)://, kafka:// or prom(s)://host:port
    -signal                         string  "traces"          Signal of a synthetic export, a row of x2db.otlpsignal
    -batch                          int     100               Traces, log records, metrics or prom series of one synthetic export
    -spans                          int     2                 Spans of one synthetic trace: a root and its children
    -samples                        int     1                 (prom) Samples of each synthetic series
    -metadata                                                 (prom) Send -batch metadata entries and no series, as Prometheus sends metadata
    -attr_size                      string  "0"               Bytes of a string attribute on each synthetic item, suffixes K/M
    -replay                         string  ""                File of OTLP JSON batches, one per line, to send in turn with new ids
    -gzip                                                     Compress each body with gzip; prom: in place of Snappy
    -inflight                       int     16                Most exports in flight at a time
    -rate                           string  "100"             Exports/sec, a decimal or a count with suffix K/M; 0 sends unpaced
    -max                            string  "0"               Exports to send, decimal suffixes K/M; 0 sends until -dur ends
    -dur                            double  0                 Seconds to send; 0 sends until -max is reached
    -seed                           int     0                 Seed of the trace and span ids; 0 takes one from the clock
    -timeout                        int     30                Seconds one export may take before it fails
    -basicauth                      string  ""                File of one line <user>:<password>, sent as Basic auth
    -print                                                    (action) Print each export on stdout and send nothing
    -time                           string                    Time of each synthetic span, log record and data point; empty takes the clock
    -encoding                       string  "otlp_proto"      (kafka) Encoding of a record value, a row of x2db.otlpkafkaenc
    -topic                          string  ""                (kafka) Topic of the records; empty takes the signal's kafkatopic
    -topic_from_attribute           string  ""                (kafka) Resource attribute whose string value names a resource's topic
    -topic_from_metadata_key        string  ""                (kafka) Header of OTEL_EXPORTER_OTLP_HEADERS whose value names the topic
    -message_key_from_metadata_key  string  ""                (kafka) Header of OTEL_EXPORTER_OTLP_HEADERS whose value keys each record
    -partition                      string  "none"            (kafka) Split and key: none, traceid or resource, a row of x2db.otlpkafkapart
    -partitioner                    string  "sticky_key"      (kafka) Partition pick, a row of x2db.kafkapartitioner
    -hasher                         string  "sarama_compat"   (kafka) Key hash of sticky_key, a row of x2db.kafkahasher
    -include_metadata_keys          string  ""                (kafka) Headers of OTEL_EXPORTER_OTLP_HEADERS each record copies, split on ,
    -record_headers                 string  ""                (kafka) Headers of each record, k=v pairs split on ','
    -signal_header                                            (kafka) Add header otelcol.signal, naming the signal, to each record
    -required_acks                  int     1                 (kafka) Acks of a Produce request: 0, 1 or -1 (all)
    -compression                    string  "none"            (kafka) Codec of each record batch: none, gzip, snappy, lz4, zstd
    -max_message_bytes              int     1000000           (kafka) Most bytes of one record; a larger one fails its export
    -client_id                      string  "otel-collector"  (kafka) Client id of each request
    -verbose                        flag                      Verbosity level (0..255); alias -v; cumulative
    -debug                          flag                      Debug level (0..255); alias -d; cumulative
    -trace                          string  ""                Trace expression: log categories to enable, as category[:filter],...
    -help                                                     Print help and exit; alias -h
    -version                                                  Print version and exit
    -signature                                                Show signatures and exit; alias -sig
```

### Signals and encoding
<a href="#signals-and-encoding"></a>

The rows of `x2db.otlpsignal`, compiled into lib_otlp, which otlptraf, x2gw's readers and
x2bench share, name each signal (`traces`,
`logs`, `metrics`): the path an export goes to, the keys of its OTLP JSON batch that
`-replay` reads and counts, and the `partialSuccess` key of its rejected items.
`-signal` names one row.

```
inline-command: acr x2db.otlpsignal
x2db.otlpsignal  otlpsignal:logs     rpc:otlppb.LogsService.Export     top:resourceLogs     scope:scopeLogs     item:logRecords  rejected:rejectedLogRecords  kafkatopic:otlp_logs     comment:ExportLogsServiceRequest
x2db.otlpsignal  otlpsignal:metrics  rpc:otlppb.MetricsService.Export  top:resourceMetrics  scope:scopeMetrics  item:metrics     rejected:rejectedDataPoints  kafkatopic:otlp_metrics  comment:ExportMetricsServiceRequest
x2db.otlpsignal  otlpsignal:traces   rpc:otlppb.TraceService.Export    top:resourceSpans    scope:scopeSpans    item:spans       rejected:rejectedSpans       kafkatopic:otlp_spans    comment:ExportTraceServiceRequest
report.acr  n_select:3  n_insert:0  n_delete:0  n_ignore:0  n_update:0  n_file_mod:0  n_badline:0
```

A synthetic export is an `otlppb` message, which amc generates from
`proto/otlppb/otlp.proto`, the OTLP proto files of opentelemetry-proto joined for pbapi.
otlptraf builds the message of its signal once, and for each export sets only its ids,
times and metric values and encodes it with its generated `PbufEncode` into a buffer
that keeps its size; the answer's `partialSuccess` decodes with the generated
`PbufDecode`.  An export so allocates nothing to encode: 10K exports of 128 traces of 4
spans take about 0.85 s of CPU, sending included, 20% less than the hand-written
encoder they replaced.

x2gw stores an export of each signal, and its readers decode each as protobuf.

### Framings
<a href="#framings"></a>

A framing carries an export to its endpoint: a row of `ssimfile:x2db.otlpframing`, which
the scheme of `-url` picks through `ssimfile:x2db.otlpscheme`.  Each connection of a
framing first sends the requests of `ssimfile:x2db.otlphandshake`, in key order, each a
`kapicli` tuple that the generated Apache client codec (lib_kapicli) encodes; the sender adds the run's topics to
the Metadata request.

```
inline-command: acr x2db.otlpscheme
x2db.otlpscheme  otlpscheme:grpc   otlpframing:grpc       comment:"OTLP/gRPC in clear text: grpc://host:port"
x2db.otlpscheme  otlpscheme:grpcs  otlpframing:grpc       comment:"OTLP/gRPC over TLS: grpcs://host:port"
x2db.otlpscheme  otlpscheme:http   otlpframing:http       comment:"OTLP/HTTP in clear text"
x2db.otlpscheme  otlpscheme:https  otlpframing:http       comment:"OTLP/HTTP over TLS"
x2db.otlpscheme  otlpscheme:kafka  otlpframing:kafka      comment:"A Kafka broker: kafka://host:port, the bootstrap broker of the cluster"
x2db.otlpscheme  otlpscheme:prom   otlpframing:promwrite  comment:"Prometheus remote_write 1.0 in clear text: prom://host:port[/path]"
x2db.otlpscheme  otlpscheme:proms  otlpframing:promwrite  comment:"Prometheus remote_write 1.0 over TLS: proms://host:port[/path]"
report.acr  n_select:7  n_insert:0  n_delete:0  n_ignore:0  n_update:0  n_file_mod:0  n_badline:0
```

```
inline-command: acr x2db.otlphandshake
x2db.otlphandshake  otlphandshake:kafka.1  msg:"kapicli.ApiVersionsRequest  request_api_version:3  client_id:otlptraf  client_software_name:otlptraf  client_software_version:1"  comment:"Learns the Produce and Metadata versions the broker takes"
x2db.otlphandshake  otlphandshake:kafka.2  msg:"kapicli.MetadataRequest  request_api_version:9  client_id:otlptraf  allow_auto_topic_creation:Y"                                  comment:"Learns the partitions and leaders of the run's topics; the sender adds them"
report.acr  n_select:2  n_insert:0  n_delete:0  n_ignore:0  n_update:0  n_file_mod:0  n_badline:0
```

Under `kafka`, otlptraf connects to the broker of `-url`, reads the Produce version from
the ApiVersions answer and each partition's leader from the Metadata answer, and opens a
connection to each leader.  While the broker creates a topic, the Metadata request
repeats every 0.1 s, up to 50 times.  The sending starts once every leader's connection
is through its handshake.  The records of one export go to their partitions' batches,
and one Produce request per leader carries them.  Under `-required_acks:0` the broker
answers none, so an export ends once its requests are written.

### Remote write
<a href="#remote-write"></a>

The `promwrite` framing sends what a Prometheus server sends to a remote_write 1.0
receiver, such as x2gw's remote_write route ([remote_write](/txt/x2/remote_write.md)).
`-url:prom://host:port/path` posts to `http://host:port/path`, and `proms://` to
`https://`; with no path the request goes to `/api/v1/write`.  A request is a
`prompb.WriteRequest` (`proto/prompb/remote_write.proto`), encoded with the generated
`PbufEncode` and compressed into one Snappy block, or gzip under `-gzip`, a body a 1.0
receiver refuses with 415.  It carries the headers of a 1.0 client beside those of
`OTEL_EXPORTER_OTLP_HEADERS` and `-basicauth`:

| Header                              | Value |
| ----------------------------------- | ----- |
| `Content-Encoding`                  | `snappy`, or `gzip` under `-gzip` |
| `Content-Type`                      | `application/x-protobuf` |
| `X-Prometheus-Remote-Write-Version` | `0.1.0` |
| `User-Agent`                        | `otlptraf` |

A synthetic request holds `-batch` series, each the `prom.series` row of
`ssimfile:x2db.otlpsynth` with its `__name__` ending in `_<s>` for series `s`, the label
`otlptraf_attr` under `-attr_size`, labels sorted by name as Prometheus sends them, and
`-samples` samples.  Request `i` of a run takes sample `k` of series `s` at `T + (i *
-samples + k)` seconds, with value `s * 1000 + i * -samples + k`, where `T` is `-time`, or
the run's start; so each request continues the series of the one before, and a run with
the same `-time` sends the same bytes again, as a retrying Prometheus does.  Under
`-metadata` a request holds `-batch` entries of row `prom.metadata` and no series, the
family of entry `s` ending in `_<s>`, as Prometheus sends metric metadata in requests of
their own.  A request counts as a metrics export: `n_metric` and `n_unit` count its series
or metadata entries.  A request passes on any 2xx answer; the report's `answer_code` shows
which status came, so a receiver that answers 200, where the receiver of Prometheus answers 204, shows
there, and `n_answer_byte` shows an answer body the spec says should be empty.  A
`-replay` file holds OTLP JSON, which a `prom` URL refuses.

```
inline-command: acr x2db.otlpsynth:prom.%
x2db.otlpsynth  otlpsynth:prom.metadata  msg:'prompb.MetricMetadata  type:GAUGE  metric_family_name:otlptraf  help:"Synthetic gauge of otlptraf"'                                                                                    comment:""
x2db.otlpsynth  otlpsynth:prom.series    msg:'prompb.TimeSeries  labels.0:"prompb.Label  name:__name__  value:otlptraf"  labels.1:"prompb.Label  name:instance  value:otlptraf"  labels.2:"prompb.Label  name:job  value:otlptraf"'  comment:""
report.acr  n_select:2  n_insert:0  n_delete:0  n_ignore:0  n_update:0  n_file_mod:0  n_badline:0
```

Comptest `otlptraf.PromPrint` prints requests and decodes them with `pbapi -decode`;
`x2.PromWrite` and x2test `otlp.func` send them through x2gw.

### Kafka records
<a href="#kafka-records"></a>

The exporter's layout is rows, so a reader such as an ingest app that maps a topic to
its signal reads the same rows.  `-partition` names a row of
`ssimfile:x2db.otlpkafkapart` for each export's signal: the part of an export each record
holds (`ssimfile:x2db.otlpkafkaunit`), which also sets its key: none for a whole export,
the trace id for a trace, a hash of the resource attributes for a resource.  A part with
no key takes the value of the `-message_key_from_metadata_key` header, when it names one.  `-encoding`
names a row of `ssimfile:x2db.otlpkafkaenc`, the exporter's OTLP encodings, which every
signal takes.

```
inline-command: acr x2db.otlpkafkapart
x2db.otlpkafkapart  otlpkafkapart:logs/none         otlpkafkaunit:export    field:""                         scoperun:N  comment:""
x2db.otlpkafkapart  otlpkafkapart:logs/traceid      otlpkafkaunit:trace     field:otlppb.LogRecord.trace_id  scoperun:N  comment:partition_logs_by_trace_id
x2db.otlpkafkapart  otlpkafkapart:logs/resource     otlpkafkaunit:resource  field:""                         scoperun:N  comment:partition_logs_by_resource_attributes
x2db.otlpkafkapart  otlpkafkapart:metrics/none      otlpkafkaunit:export    field:""                         scoperun:N  comment:""
x2db.otlpkafkapart  otlpkafkapart:metrics/resource  otlpkafkaunit:resource  field:""                         scoperun:N  comment:partition_metrics_by_resource_attributes
x2db.otlpkafkapart  otlpkafkapart:traces/none       otlpkafkaunit:export    field:""                         scoperun:N  comment:""
x2db.otlpkafkapart  otlpkafkapart:traces/traceid    otlpkafkaunit:trace     field:otlppb.Span.trace_id       scoperun:Y  comment:partition_traces_by_id
report.acr  n_select:7  n_insert:0  n_delete:0  n_ignore:0  n_update:0  n_file_mod:0  n_badline:0
```

- Topic: the value of the `-topic_from_metadata_key` header, else the
  `-topic_from_attribute` string of the part's first resource that holds one, else
  `-topic`, else the signal's `kafkatopic` (`otlp_spans`, `otlp_logs`, `otlp_metrics`).
  `-topic_from_attribute` splits an export into one part per resource.
- Key: the trace id as 32 lowercase hex digits (`traceid`), the
  16 bytes of the Collector's `xhash.MapHash` of the resource attributes (`resource`), or
  none.  `-message_key_from_metadata_key` keys a record that no setting keys.
- Headers: `-record_headers`, then `otelcol.signal` under `-signal_header`, then the
  `-include_metadata_keys` headers that `OTEL_EXPORTER_OTLP_HEADERS` holds.
- Partition: a keyed record goes where `-hasher` maps its key (`sarama_compat`, the
  exporter's default, or Kafka's `murmur2`); an unkeyed one where `-partitioner` puts
  it: `sticky_key` keeps an export's records on one random partition, `round_robin`
  turns, `least_backup` takes the partition with the fewest records in flight.
- Value: a JSON value is byte for byte the exporter's.  An `otlp_proto` value decodes to
  the same data, but its bytes differ: the Collector's pdata writes a message's fields in
  descending number order and writes an empty `parent_span_id`, where the generated
  encoder writes ascending order and leaves empty fields out.

A part copies the bytes of the export, so a value holds what the export holds.  A
synthetic export holds each resource, scope and span status, which pdata always writes.
NOTE: a `-replay` batch that lacks a span's status, a resource or a scope gives a value
without it, where the exporter writes it empty.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -url -- Endpoint: http(s)://, grpc(s)://, kafka:// or prom(s)://host:port
<a href="#-url"></a>

The endpoint, whose scheme names a row of `ssimfile:x2db.otlpscheme`.  Under `http` or
`https` it is the endpoint's base, such as `http://127.0.0.1:8080`; a trailing slash is
dropped, and each export goes to `/v1/traces`, `/v1/logs` or `/v1/metrics` below it.
Under `kafka` it names the bootstrap broker, such as `kafka://127.0.0.1:9092`.  Under
`prom` or `proms` it is the remote_write URL with `prom` in place of `http`, such as
`prom://127.0.0.1:8080/api/v1/write` ([Remote write](#remote-write)).  Every run
that sends needs it; `-print` with no `-url` prints the HTTP framing's exports.

#### -signal -- Signal of a synthetic export, a row of x2db.otlpsignal
<a href="#-signal"></a>

`traces` (the default), `logs` or `metrics`.  A synthetic trace has a root server span
`otlptraf.root` and `-spans` less one internal child `otlptraf.child`.  A synthetic log
record is an INFO record with the body `otlptraf.log`, under a trace and span of its
own.  A synthetic metric has one data point; metric i of an export is a gauge
`otlptraf.gauge.<i/3>`, a monotonic cumulative sum `otlptraf.sum.<i/3>` or a histogram
`otlptraf.histogram.<i/3>` of four buckets, as i mod 3 picks, and its values come
from a counter, so `-time` fixes every byte.  Every resource is `service.name`
`otlptraf`, and every scope `otlptraf`.

#### -batch -- Traces, log records, metrics or prom series of one synthetic export
<a href="#-batch"></a>

#### -spans -- Spans of one synthetic trace: a root and its children
<a href="#-spans"></a>

#### -samples -- (prom) Samples of each synthetic series
<a href="#-samples"></a>

#### -metadata -- (prom) Send -batch metadata entries and no series, as Prometheus sends metadata
<a href="#-metadata"></a>

#### -attr_size -- Bytes of a string attribute on each synthetic item, suffixes K/M
<a href="#-attr_size"></a>

The attribute `otlptraf.attr` models the content a real span carries; a remote_write
series carries it as the label `otlptraf_attr`.  0, the default, leaves it out.

#### -replay -- File of OTLP JSON batches, one per line, to send in turn with new ids
<a href="#-replay"></a>

Each line is a trace batch (`resourceSpans`), a logs batch (`resourceLogs`) or a
metrics batch (`resourceMetrics`); blank lines are skipped, and a line of no one of
these kinds stops the run, naming its number.  A batch counts its items (spans, log
records or metrics).  The
batches go out in file order and start over at the end.  Each pass rewrites every
`traceId`, `spanId` and `parentSpanId`, those of metric exemplars included: it XORs digit d of each id with digit d of a key
that the pass and `-seed` give.  So a pass sends new traces, a span keeps its parent,
and a log record still names its span.  Timestamps go out as recorded.
`test/otlptraf.batches.jsonl` holds recorded Claude Code spans and logs.
`test/otlptraf.metrics.jsonl` holds two metrics batches: a synthetic export of otlptraf
as the OpenTelemetry Go types write it, and a hand-written batch of the metrics Claude
Code names, `claude_code.token.usage` and `claude_code.cost.usage`, with delta
temporality.

#### -gzip -- Compress each body with gzip; prom: in place of Snappy
<a href="#-gzip"></a>

The request then carries `Content-Encoding: gzip`; `n_byte` counts the compressed bytes.
A remote_write request is Snappy, and gzip in its place makes a body a 1.0 receiver
refuses.

#### -inflight -- Most exports in flight at a time
<a href="#-inflight"></a>

#### -rate -- Exports/sec, a decimal or a count with suffix K/M; 0 sends unpaced
<a href="#-rate"></a>

Each tick starts the exports the rate owes since the first tick.  An export that comes
due while `-inflight` exports are in flight is counted in `n_defer` and never sent, so
the rate is an upper bound and a slow endpoint shows as deferred exports, which
`otlptraf.defer` reports at the end.  `-rate:0` starts the next export as soon as one
ends, keeping `-inflight` in flight.

#### -max -- Exports to send, decimal suffixes K/M; 0 sends until -dur ends
<a href="#-max"></a>

A deferred export does not count.  With `-print`, the exports to print (one when 0).

#### -dur -- Seconds to send; 0 sends until -max is reached
<a href="#-dur"></a>

A run that sends needs `-max` or `-dur`; with both, the first one reached ends it.
otlptraf then waits for the exports in flight, up to `-timeout` each.

#### -seed -- Seed of the trace and span ids; 0 takes one from the clock
<a href="#-seed"></a>

#### -timeout -- Seconds one export may take before it fails
<a href="#-timeout"></a>

Under `http` and `grpc`, the call of an export fails after `-timeout`.  Under `kafka`,
`-timeout` bounds the connect to a broker, and it is the `timeout_ms` of each Produce
request, the broker's own deadline.  A broker whose oldest request waits twice `-timeout`
for its answer loses its connection, which fails the exports in flight on it and ends the
run.  The wait starts when the broker could read the request: at its send, or at the
connection's previous answer when that came later, since a broker reads a connection's
requests one at a time.

#### -basicauth -- File of one line <user>:<password>, sent as Basic auth
<a href="#-basicauth"></a>

Each http(s) or grpc(s) request carries `Authorization: Basic` and the base64 of the
file's line, and under Kafka the header is client metadata as any other.  The password
stays off the command line.  A file that is not one line with a `:` stops the run
(`otlptraf.basicauth`), naming the file and never its text, and so does an
`Authorization` already in `OTEL_EXPORTER_OTLP_HEADERS` (`otlptraf.basicauth_twice`).

#### -print -- (action) Print each export on stdout and send nothing
<a href="#-print"></a>

The framing of `-url` prints what it would send, and nothing connects.  Under `http`, a
synthetic export prints as `lib_otlp` decodes its protobuf, so the print checks the
encoder against the decoder, and a replayed one prints as sent, with its new ids.  Under
`kafka`, each record prints as one `otlptraf.record` line: its topic, its key (`keyhex`
for a binary key), its headers, and its value, a text encoding as it is and a binary
one as hex.  Under `prom`, each request prints as hex of its protobuf before the codec,
the input of `pbapi -decode -msg:prompb.WriteRequest`.

#### -time -- Time of each synthetic span, log record and data point; empty takes the clock
<a href="#-time"></a>

#### -encoding -- (kafka) Encoding of a record value, a row of x2db.otlpkafkaenc
<a href="#-encoding"></a>

#### -topic -- (kafka) Topic of the records; empty takes the signal's kafkatopic
<a href="#-topic"></a>

#### -topic_from_attribute -- (kafka) Resource attribute whose string value names a resource's topic
<a href="#-topic_from_attribute"></a>

#### -topic_from_metadata_key -- (kafka) Header of OTEL_EXPORTER_OTLP_HEADERS whose value names the topic
<a href="#-topic_from_metadata_key"></a>

#### -message_key_from_metadata_key -- (kafka) Header of OTEL_EXPORTER_OTLP_HEADERS whose value keys each record
<a href="#-message_key_from_metadata_key"></a>

#### -partition -- (kafka) Split and key: none, traceid or resource, a row of x2db.otlpkafkapart
<a href="#-partition"></a>

#### -partitioner -- (kafka) Partition pick, a row of x2db.kafkapartitioner
<a href="#-partitioner"></a>

#### -hasher -- (kafka) Key hash of sticky_key, a row of x2db.kafkahasher
<a href="#-hasher"></a>

#### -include_metadata_keys -- (kafka) Headers of OTEL_EXPORTER_OTLP_HEADERS each record copies, split on ,
<a href="#-include_metadata_keys"></a>

#### -record_headers -- (kafka) Headers of each record, k=v pairs split on ','
<a href="#-record_headers"></a>

#### -signal_header -- (kafka) Add header otelcol.signal, naming the signal, to each record
<a href="#-signal_header"></a>

#### -required_acks -- (kafka) Acks of a Produce request: 0, 1 or -1 (all)
<a href="#-required_acks"></a>

#### -compression -- (kafka) Codec of each record batch: none, gzip, snappy, lz4, zstd
<a href="#-compression"></a>

#### -max_message_bytes -- (kafka) Most bytes of one record; a larger one fails its export
<a href="#-max_message_bytes"></a>

#### -client_id -- (kafka) Client id of each request
<a href="#-client_id"></a>
