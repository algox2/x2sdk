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
One scrape covers the whole cluster.

Every metric becomes one or more series, named after the metric with the process
id as the `id` label.  A counter is exposed as `<name>_total`, a gauge as `<name>`,
and a metric measured in bytes-and-messages adds `<name>_msgs_total` carrying the
message count beside the byte count.  Each of them is followed by `<name>_ts`, a
gauge holding the time in seconds when the sample was last updated.

A latency metric is exposed as an OpenMetrics summary: the base name carries one
series per quantile, and `<name>_sum` and `<name>_count` carry the totals.
A process's own run statistics -- step, dispatch and allocation counters -- are
not exposed.

A scraper is pointed at `GET /metrics`, which is a direct route of the gateway and
keeps its conventional path so a scrape configuration written for any other
exporter works unchanged.  The command exists for the same output at a terminal.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `prometheus`.

### REST endpoint
<a href="#rest-endpoint"></a>
`prometheus` is answered by every process matching `x2mon-%`.

It is reached from x2cli and answers no REST endpoint.
