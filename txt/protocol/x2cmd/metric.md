## metric - Show the counters and gauges every process publishes


### Syntax
<a href="#syntax"></a>
```usage
metric: Show the counters and gauges every process publishes
Usage: metric [[-name:]<regx>]
    OPTION     TYPE  DFLT  COMMENT
    -n                     Show numeric output (default: human-readable)
    -ssim                  Print raw ssim tuples instead of a table
    -help                  Display help and exit; alias -h
    -u                     Use unreliable channel (debugging)
    -count                 Show line count
    -v                     Verbose output
    [name]     regx  "%"   Filter by metric name
    -step                  Show just steps
    -dispatch              Show just dispatches
    -alloc                 Show table alloc/delete stats
    -sub                   Show subscription state
```

### Description
<a href="#description"></a>

`metric` shows the counters and gauges that the cluster's processes publish.  The
listing covers the whole cluster, and each row names the process it came from.

`-step`, `-dispatch` and `-alloc` narrow the listing to a process's own run
statistics.  A caller without `r` on `/sys/cap/metric` sees the totals alone: no
metric a process reports per stream, and none a client publishes.
[Monitoring a cluster](/txt/x2sdk/guides/monitoring.md) lists every catalog metric
and its Prometheus series.

`rate` is the counter's movement over the last completed second.  A total over a
longer window is computed by the reader from two listings, since a counter's
`vlast` and `n` are cumulative.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `metric`.

### REST endpoint
<a href="#rest-endpoint"></a>
`metric` is answered by every process matching `x2mon-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field    | Type     | Default | Comment |
| -------- | -------- | ------- | ------- |
| name     | `string` | "%"     | (regx) Filter by metric name |
| step     | `bool`   |         | Show just steps |
| dispatch | `bool`   |         | Show just dispatches |
| alloc    | `bool`   |         | Show table alloc/delete stats |
| sub      | `bool`   |         | Show subscription state |

#### GET /api/v1/metric
<a href="#get-api-v1-metric"></a>

Show the counters and gauges every process publishes

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/metric
```

**Response** (`x2rest.Metric`):

| Field  | Type     | Default | Comment |
| ------ | -------- | ------- | ------- |
| from   | `string` |         | source process |
| metric | `string` |         | metric name |
| unit   | `string` |         | unit of measurement |
| tlast  | `string` |         | last update time |
| vlast  | `string` |         | last value |
| n      | `string` |         | sample count |
| rate   | `string` |         | rate delta |
