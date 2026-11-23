## samp_tsdb - Sample time-series database: text points into one-second bars and multires rollups
<a href="#samp_tsdb"></a>
samp_tsdb is a time-series database built from X2 streams and indexes.  A
reader (`-in`) turns named points into one-second bars.  The multires indexes
on the bar stream keep 10-second to daily bars, each for a retention of its
own.  With `-event`, the reader runs an alert rule over the points.
`-gbgrid` prints Great Britain's electricity grid as points.

### Syntax
<a href="#syntax"></a>
```usage
samp_tsdb: Sample time-series database: text points into one-second bars and multires rollups
Usage: samp_tsdb [options]
    OPTION       TYPE    DFLT   COMMENT
    -days        int     365    (with -gbgrid) Days of history to print first
    -gbgrid                     Print GB's electricity grid from public APIs: -days of history, then live points
    -in          string  ""     Point stream to read; naming one runs the reader
    -event                      (with -in) Alert on the series -match names, by -line and -hold
    -match       string  "%"    (with -event) SQL-style pattern of the series to watch
    -out         string  ""     Stream the reader writes its one-second bars or its alerts to
    -cut         string  ""     Cut entry the reader stands on; its cut is what a restart resumes from
    -snap        string  ""     Stream the reader writes its snapshot to
    -proc        string  ""     How this process attaches: <proc_id>, or a key:value list
    -stale       int     3600   Seconds a series holds its last value, then it falls silent
    -ckpt_every  int     10000  Input messages between two checkpoints; 0 = never
    -pager       string  ""     (with -event) File to append each live alert start to, outside the log
    -line        double  49.8   (with -event) The rule's line: an alert starts below it
    -hold        int     0      (with -event) Seconds below -line before the alert starts
    -verbose     flag           Verbosity level (0..255); alias -v; cumulative
    -debug       flag           Debug level (0..255); alias -d; cumulative
    -trace       string  ""     Trace expression: log categories to enable, as category[:filter],...
    -help                       Print help and exit; alias -h
    -version                    Print version and exit
    -signature                  Show signatures and exit; alias -sig
```

### Setting it up
<a href="#setting-it-up"></a>
Start a local X2 as [the SDK README](/txt/x2sdk/guides/local.md#starting-a-local-x2)
does, then run `cpp/samp_tsdb/demo.sh load`.  It creates the point and bar
streams with their indexes, the bar reader `tsdb_read` and the grid source
`tsdb_gbgrid`, and waits until the bars reach now.

### Writing points
<a href="#writing-points"></a>
A point is a Graphite line: the series, the value and, optionally, the Unix
second.  A point with no time takes its record's sequencing time.  Write points
to `/public/tsdb/points_in` as plain text records, `x2.RawMsg`: an `x2write
-payload:text`, an MQTT publish without user properties, a Kafka produce without a key, or a NATS
publish without headers.  The readers count any other record, such as a keyed
Kafka record, in `n_badline`:

```bash
printf 'disk.free 812.5 1767225600\ndisk.free 811.25\n' | x2write -payload:text /public/tsdb/points_in
mosquitto_pub -h 127.0.0.1 -p <mqttport> -t public/tsdb/points_in -m 'disk.free 810'
```

A program that prints points is a source: run it as a text userproc with
`-out:/public/tsdb/points_in`, as `tsdb_gbgrid` runs.  A series name is
one word of at most 128 characters; x2ui charts it in a URL, so keep it to
letters, digits and `_.:/-`.
`x2read '/public/tsdb/bar-1s[]..'` lists the series.

### Bars
<a href="#bars"></a>
The reader keeps a bar per series per second.  A second with no point holds
the last value for up to `-stale` seconds, so the mean is weighted by time.
A series' newest bar goes out when its next point arrives.  A point whose value
is `nan` ends its series, so a chart draws no flat line past it.

A point for a second its series has closed is late.  The reader drops late
points and bad lines, and counts them in its metrics `n_late` and `n_badline`.
A point stamped more than a day past its record's time is a bad line.

The bar reader keeps each value to 3 decimal digits and rounds past them.
Every block it writes says its digits, so an x2ui chart and `x2read -bars`
decode it without being told.  The event reader writes its alert counts as
whole numbers.  A value must stay below 2^53 thousandths, about 9 trillion,
and a point past that is a bad line.

`x2read -bars` prints the bars with times in UTC:

```bash
x2read -bars '/public/tsdb/bar-1s[gb.freq]@-2..'
```

### Resolutions
<a href="#resolutions"></a>
| resolution              | bars to a block | block spans | kept for |
| ----------------------- | --------------- | ----------- | -------- |
| `1s`, the stream itself | up to 600       | 10 minutes  | the partition's retention |
| `10s`                   | 360             | 1 hour      | 3 years |
| `1m`                    | 1440            | 1 day       | 3 years |
| `10m`                   | 1008            | 7 days      | 3 years |
| `1h`                    | 720             | 30 days     | 5 years |
| `1d`                    | 366             | 1 year      | 50 years |

Read a resolution as `<path>:<resolution>[<series>]@<window>`, where the window
counts blocks back from the newest or names two times:

```bash
x2read -bars '/public/tsdb/bar-1s:1h[gb.gen.wind]@-1..'
x2read -bars '/public/tsdb/bar-1s:1m[gb.freq]@2026-01-01T00:00:00Z..2026-01-02T00:00:00Z'
```

### The grid source
<a href="#the-grid-source"></a>
`-gbgrid` prints Great Britain's electricity grid from Elexon's public API:
`-days` of grid frequency and generation by fuel.  Then it prints the new
points as they are published.  Frequency comes every 15 seconds, and
generation every 5 minutes.  It needs internet access but no key.  The datasets are the rows at
the top of `cpp/samp_tsdb/gbgrid.cpp`, under the data's attribution.

### The event reader
<a href="#the-event-reader"></a>
With `-event`, the reader runs an alert rule over each series that `-match`
names.  A rule is a line, `-line:49.8`, and optionally a time the series must
stay below it, `-hold:5` seconds.  Once a series has stood below the line for
that long, the reader writes a `samp_tsdb.Event` record with `state:start`.  At
the first point back it writes one with `state:end` and the peak, the lowest
value.  Each alert record is an `x2.KeyedMsg` keyed by the series,
which MQTT and NATS subscribers receive as text.

The event stream also holds each series' alerts per UTC day as bars, so its
daily resolution charts alerts per day.  Each start writes the day's count as
an `x2.MetricBlockMsg` record just before it, so a subscriber receives that
binary record too.  The gauge `alerts.<series>` counts
each series' alerts.  `-pager` names a file that gets a line for each live
alert, one whose firing point is less than a minute old.  The file is outside the checkpoint, so after a restart it holds some
alerts twice, while the stream holds each once.

An alert stream takes the indexes that `mkalerts` in `cpp/samp_tsdb/demo.sh`
prints, and `rule` in the script starts an event reader on it as a userproc.
`demo.sh load` creates the alert streams of rules a and b:

```bash
x2read '/public/tsdb/alerts/b[gb.freq]@..eof'
```

Give the indexes a second or two to open before the reader starts: a
multires index that is still opening misses the bars committed meanwhile.

### Caveats
<a href="#caveats"></a>
- A series that stops for good never shows its last second.
- The one-second bars keep the partition's retention, unlimited by default.
- Starting the reader again with another `-stale` needs a fresh cut entry.

### Options
<a href="#options"></a>
#### -days -- (with -gbgrid) Days of history to print first
<a href="#-days"></a>

#### -gbgrid -- Print GB's electricity grid from public APIs: -days of history, then live points
<a href="#-gbgrid"></a>

#### -in -- Point stream to read; naming one runs the reader
<a href="#-in"></a>

#### -event -- (with -in) Alert on the series -match names, by -line and -hold
<a href="#-event"></a>

#### -match -- (with -event) SQL-style pattern of the series to watch
<a href="#-match"></a>

#### -out -- Stream the reader writes its one-second bars or its alerts to
<a href="#-out"></a>

#### -cut -- Cut entry the reader stands on; its cut is what a restart resumes from
<a href="#-cut"></a>

#### -snap -- Stream the reader writes its snapshot to
<a href="#-snap"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

#### -stale -- Seconds a series holds its last value, then it falls silent
<a href="#-stale"></a>

#### -ckpt_every -- Input messages between two checkpoints; 0 = never
<a href="#-ckpt_every"></a>

#### -pager -- (with -event) File to append each live alert start to, outside the log
<a href="#-pager"></a>

#### -line -- (with -event) The rule's line: an alert starts below it
<a href="#-line"></a>

#### -hold -- (with -event) Seconds below -line before the alert starts
<a href="#-hold"></a>
