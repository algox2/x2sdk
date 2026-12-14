## cut - Show saved stream positions


### Syntax
<a href="#syntax"></a>
```usage
cut: Show saved stream positions
Usage: cut [-path:]<string> [options]
    OPTION     TYPE    DFLT  COMMENT
    -n                       Show numeric output (default: human-readable)
    -ssim                    Print raw ssim tuples instead of a table
    -help                    Display help and exit; alias -h
    -u                       Use unreliable channel (debugging)
    -count                   Show line count
    -v                       Verbose output
    [path]     string        Show only holds on the streams this pattern selects
    -acklevel  int     1     Who answers each held stream's end: 1 the partition's appender, 2 its committers
```

### Description
<a href="#description"></a>

A cut is a position across a set of streams, recorded so that retention will not
free anything at or above it.  `cut` shows what the cuts a cluster holds are
keeping alive: one row per stream component, giving the position held, where the
stream now ends, and how many messages lie between the two.

That last number is the answer to "why is this partition not shrinking".  A cut
whose lag keeps growing is a reader that has stopped consuming while its cut is
still referenced.  The end comes from the stream's holders at `-acklevel`, as
`ls -l` takes a count: at 1, the default, the partition's appender states it, also
for a stream nobody reads; at 2 the committers do, so the lag counts messages every
live node has committed.  A row whose stream no holder stated says `statted:N`,
with eof and lag 0.

The command only displays.  A cut is recorded by creating the entry that references
it -- `path <entry> -create -linkto:<pattern>` -- because a cut nothing references
holds nothing and would never be cleaned up.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `cut`.

### REST endpoint
<a href="#rest-endpoint"></a>
`cut` is answered by every process matching `x2mon-%`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field    | Type     | Default | Comment |
| -------- | -------- | ------- | ------- |
| path     | `string` |         | Show only holds on the streams this pattern selects |
| acklevel | `u8`     | 1       | Who answers each held stream's end: 1 the partition's appender, 2 its committers |

#### GET /api/v1/cut
<a href="#get-api-v1-cut"></a>

Show saved stream positions

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/cut
```

**Response** (`x2rest.Hold`):

| Field    | Type     | Default | Comment |
| -------- | -------- | ------- | ------- |
| from     | `string` |         | source process |
| stream   | `string` |         | held stream path |
| id       | `string` |         | stream id |
| seq      | `u64`    |         | lowest referenced address; retention frees nothing at or above it |
| part     | `string` |         | partition held |
| part_seq | `u64`    |         | position held, on the partition axis |
| eof      | `u64`    |         | where the stream now ends |
| lag      | `u64`    |         | messages between the position held and the stream's end |
| entry    | `string` |         | the entry that references the cut, such as /group/g1/cut; empty when nothing does |
| cut      | `string` |         | the cut this component belongs to |
| member   | `string` | ""      | member reading this component, empty when none is connected |
| statted  | `bool`   | false   | Y when a holder at the listing's ack level stated the stream's end |
