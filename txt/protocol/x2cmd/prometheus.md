## prometheus - Metrics in prometheus exposition format


### Syntax
<a href="#syntax"></a>
```usage
prometheus: Metrics in prometheus exposition format
Usage: prometheus
    OPTION  TYPE  DFLT  COMMENT
    -n                  Show numeric output (default: human-readable)
    -ssim               Print raw ssim tuples instead of a table
    -help               Display help and exit; alias -h
    -u                  Use unreliable channel (debugging)
    -count              Show line count
    -v                  Verbose output
```

### Description
<a href="#description"></a>

`prometheus` renders the cluster's metrics in the Prometheus exposition format.
One run covers the whole cluster: every node's monitor answers for its node.

A metric is exported when it carries a label tuple whose head is a Prometheus name:
each catalog metric with a family, each latency histogram, and each counter of a
process's own code, as `x2_<namespace>_<counter>_total`.  The family names the series,
and the tuple gives the labels, after `x2node`, which the monitor adds to every series.
A counter is exposed as `<family>_total` and a gauge as `<family>`; a byte counter adds
`<family>_msgs_total` beside `<family>_bytes_total`, a step or dispatch counter is
`<family>_calls_total` and `<family>_seconds_total`, and a record pool is
`<family>_objects` and `<family>_allocs_total`.  A latency histogram is the summary
`x2_latency_seconds`: one series per quantile, and `_sum` and `_count` carrying the
total since start.  A value in nanoseconds exports in seconds.  A caller without `r`
on `/sys/cap/metric` sees the totals alone: no metric a process reports per stream,
and none a client publishes.  [Monitoring a cluster](/txt/x2sdk/guides/monitoring.md)
lists every catalog metric with its family and labels.

Each gateway counts the produces it refused, by reason:
`x2_gw_produce_refused_total{proc,reason}`, with reason `toobig`, `badshape`, `held` (the
partition's storage was held) or `seq_skip` (a sequenced publish skipped a position).
It counts the refusals the partition's produce queue makes, for every protocol, and
the ones a native sequenced publish meets behind its write handle.  A refusal a
protocol front end makes before the queue (a Kafka `MESSAGE_TOO_LARGE` or
`OUT_OF_ORDER_SEQUENCE_NUMBER`, a frame over the connection's limit) and a write open
refused for want of the w verb, which refuses an open and no message, count only in
the gateway's own trace counters.

A scraper is pointed at `GET /metrics`, which is a direct route of the gateway and
keeps its conventional path so a scrape configuration written for any other
exporter works unchanged.  A gateway answers it with its own node's metrics, so a
scraper names one gateway of every node.  The command gives the whole cluster's
exposition at a terminal.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `prometheus`.

### REST endpoint
<a href="#rest-endpoint"></a>
`prometheus` is answered by every process matching `x2mon-%`.

It is reached from x2cli and answers no REST endpoint.
