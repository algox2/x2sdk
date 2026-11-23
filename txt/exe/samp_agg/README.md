## samp_agg - Sample windowing userproc: counts clicks per page per window, resumes from a checkpoint
<a href="#samp_agg"></a>
samp_agg reads click messages from `-in` and counts the clicks each page
receives in each window of event time, `-size_ms` long.  Windows tumble by
default, and with `-slide_ms` below `-size_ms` a new window starts every
`-slide_ms` and a click counts in each window that contains it.  With `-gap_ms`,
each page's windows are sessions: a run of clicks with no silence longer than
the gap, closed one gap after the last click.  When a window closes it writes
one `ams.SampAggWindowMsg` per page to `-out`, carrying the window's start, its
end and the count.  A click that arrives after its window closed is written to
the same stream as an `ams.SampAggLateMsg`.

The event time is the click's own `time` field.  A window closes when a click
arrives stamped at least `-bound_ms` past the window's end, so clicks may arrive
that far out of order and still count.  With `-lateness_ms`, a closed window
keeps counting late clicks for that long and is written again with each one.

Clicks alone move the clock, so a page that goes quiet leaves its last window
open until some later click arrives.  Give the input stream time markers and a
delay bound to close it anyway:

```bash
path /public/clicks -update -markerms:1000
userproc clicks -t:native-api -create \
    -cmd:'samp_agg -in:/public/clicks -out:/public/clickstat -cut:/cut/clicks -snap:/public/clickstate -delay_ms:500'
```

With `-delay_ms:D`, a record sequenced at T tells samp_agg that no later click
is stamped before T less D, and the clock moves to that point.  The stream's
appender sequences a time marker after each second without a click, so the
clock keeps moving while the page is quiet.  A click stamped more than D before
it was sequenced is still counted while a window containing it is held, and it
is late once every such window has passed its allowed lateness.

Run it as a native-api userproc with a cut entry.  The output depends only on the
clicks and their order in the stream, so a restart resumes from the last
checkpoint and writes the same records at the same positions:

```bash
userproc clicks -t:native-api -create \
    -cmd:'samp_agg -in:/public/clicks -out:/public/clickstat -cut:/cut/clicks -snap:/public/clickstate -ckpt_every:1000'
echo 'ams.SampAggClickMsg  time:2026-01-05T03:00:01  page:/help' | x2write -payload:x2msg /public/clicks
```

The windowing is [lib_agg](/txt/lib/lib_agg/README.md).  [The SDK
walk-through](/txt/x2sdk/samples/samp_agg.md) follows the source and names the X2
feature each part uses.

### Syntax
<a href="#syntax"></a>
```usage
samp_agg: Sample windowing userproc: counts clicks per page per window, resumes from a checkpoint
Usage: samp_agg [options]
    OPTION           TYPE    DFLT   COMMENT
    -in              string  ""     Input stream of click messages
    -proc            string  ""     How this process attaches: <proc_id>, or a key:value list
    -out             string  ""     Output stream: one window message per window that fires, and late clicks
    -cut             string  ""     Cut entry this reader stands on; its cut is what a restart resumes from
    -snap            string  ""     Stream this reader writes its snapshot to
    -size_ms         int     15000  Window length in milliseconds of event time
    -slide_ms        int     0      Distance between window starts in milliseconds; 0 = size_ms, tumbling
    -gap_ms          int     0      Session gap in milliseconds; nonzero makes windows sessions
    -bound_ms        int     200    How far out of order clicks may arrive, in milliseconds
    -lateness_ms     int     0      How long a fired window still counts late clicks, in milliseconds
    -delay_ms        int     0      How long after its event time a click may be sequenced, ms; 0 = no bound
    -ckpt_every      int     0      Take a checkpoint every N records read, time markers included; 0 = never
    -conn_max_retry  int     0      Passes over the gateway set per outage; 0 leaves at the first lost connection
    -conn_backoff    double  10.0   Least time between two dials of one gateway, sec (0-immediate)
    -token           string  ""     Present this token outright, instead of finding one for -user
    -user            string  ""     Authenticate as this principal, using a stored token
    -r                              Authenticate as root; shorthand for -user:root
    -verbose         flag           Verbosity level (0..255); alias -v; cumulative
    -debug           flag           Debug level (0..255); alias -d; cumulative
    -trace           string  ""     Trace expression: log categories to enable, as category[:filter],...
    -help                           Print help and exit; alias -h
    -version                        Print version and exit
    -signature                      Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -in -- Input stream of click messages
<a href="#-in"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a comma-separated list of key:value tokens, in which a bare token
is the proc id.  The keys are `id`, `prefix`, `in`, `out`, `nick`, `gw` and
`shadow`.  x2sup sets the option when it runs samp_agg as a native-api
userproc.

#### -out -- Output stream: one window message per window that fires, and late clicks
<a href="#-out"></a>

#### -cut -- Cut entry this reader stands on; its cut is what a restart resumes from
<a href="#-cut"></a>

#### -snap -- Stream this reader writes its snapshot to
<a href="#-snap"></a>

#### -size_ms -- Window length in milliseconds of event time
<a href="#-size_ms"></a>

#### -slide_ms -- Distance between window starts in milliseconds; 0 = size_ms, tumbling
<a href="#-slide_ms"></a>

#### -gap_ms -- Session gap in milliseconds; nonzero makes windows sessions
<a href="#-gap_ms"></a>

#### -bound_ms -- How far out of order clicks may arrive, in milliseconds
<a href="#-bound_ms"></a>

#### -lateness_ms -- How long a fired window still counts late clicks, in milliseconds
<a href="#-lateness_ms"></a>

#### -delay_ms -- How long after its event time a click may be sequenced, ms; 0 = no bound
<a href="#-delay_ms"></a>

#### -ckpt_every -- Take a checkpoint every N records read, time markers included; 0 = never
<a href="#-ckpt_every"></a>

#### -conn_max_retry -- Passes over the gateway set per outage; 0 leaves at the first lost connection
<a href="#-conn_max_retry"></a>

#### -conn_backoff -- Least time between two dials of one gateway, sec (0-immediate)
<a href="#-conn_backoff"></a>

#### -token -- Present this token outright, instead of finding one for -user
<a href="#-token"></a>

#### -user -- Authenticate as this principal, using a stored token
<a href="#-user"></a>

#### -r -- Authenticate as root; shorthand for -user:root
<a href="#-r"></a>
