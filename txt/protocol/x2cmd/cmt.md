## cmt - Report what the committers store, serve and answer


### Syntax
<a href="#syntax"></a>
```usage
cmt: Report what the committers store, serve and answer
Usage: cmt [[-name:]<regx>] [options]
    OPTION       TYPE  DFLT  COMMENT
    -n                       Show numeric output (default: human-readable)
    -ssim                    Print raw ssim tuples instead of a table
    -help                    Display help and exit; alias -h
    -u                       Use unreliable channel (debugging)
    -count                   Show line count
    -v                       Verbose output
    -cursor                  (select) Show disk-serving cursors
    -all                     (with -cursor) Include completed cursors
    [name]       regx  "%"   Stream name pattern (with -cursor)
    -part                    (select) Show commits (per-partition on-disk state)
    -flush                   (with -part) Flush a stream snapshot before reporting
    -kvstat                  (select) Show KV query stats
    -lststat                 (select) Show the commit stores' resident index nodes and their memory
    -hold                    (select) Show the holds this committer enforces, with resolved positions
    -maxreadfly  int   0     (action) Reads in flight each store may hold on the ring; 0 keeps the cap
    -maxcursor   int   -1    (action) Live cursors and query holds allowed; -1 keeps the bound
```

### Description
<a href="#description"></a>

`cmt` reports what the commit side is doing.  A committer holds the on-disk copy
of a partition, serves reads from it, and answers key-value queries against the
indexes declared over it, and the command has one selector per subject.

The bare form is the per-process rollup.  `-part` shows the on-disk state of each
partition -- what has been committed, how much is retained, where the stored
data ends -- and `-flush` writes a snapshot first so the numbers include what was still
in memory.  `-cursor` lists the cursors currently serving reads from disk, which is
where a slow reader shows up, and `-all` adds the ones that have finished.
`-hold` lists the holds this committer enforces; a row's eof is the stream's end this
committer has committed, and a committer that is no commit member of the partition
prints `statted:N`.
`-kvstat` reports the key-value query counters.  To list the ids of a declared
index, read it as a key range, `x2read '<path>:<index>[]..'`
([index.md](/txt/protocol/x2cmd/index.md)).

`-maxcursor:N` sets how many live serving cursors, and how many held queries, each
committer allows (`max_cursor`, 1024 at start).  A fetch past the bound is dropped
and asked again; a query past it is refused at once with `Query_table_full`.
`-maxcursor:0` refuses every query, which a test uses to see refusals.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `cmt`.

### REST endpoint
<a href="#rest-endpoint"></a>
`cmt` is answered by every process matching `x2cmt-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field      | Type     | Default | Comment |
| ---------- | -------- | ------- | ------- |
| cursor     | `bool`   |         | (select) Show disk-serving cursors |
| all        | `bool`   |         | (with -cursor) Include completed cursors |
| name       | `string` | "%"     | (regx) Stream name pattern (with -cursor) |
| part       | `bool`   |         | (select) Show commits (per-partition on-disk state) |
| flush      | `bool`   |         | (with -part) Flush a stream snapshot before reporting |
| kvstat     | `bool`   |         | (select) Show KV query stats |
| lststat    | `bool`   |         | (select) Show the commit stores' resident index nodes and their memory |
| hold       | `bool`   |         | (select) Show the holds this committer enforces, with resolved positions |
| maxreadfly | `u32`    | 0       | (action) Reads in flight each store may hold on the ring; 0 keeps the cap |
| maxcursor  | `i32`    | -1      | (action) Live cursors and query holds allowed; -1 keeps the bound |

#### GET /api/v1/cmt
<a href="#get-api-v1-cmt"></a>

Report what the committers store, serve and answer

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/cmt
```

**Response** (`x2rest.Cmt`):

| Field       | Type     | Default | Comment |
| ----------- | -------- | ------- | ------- |
| from        | `string` |         | source process |
| commit      | `string` |         | active stream commits |
| cursor      | `string` |         | active disk-serving cursors |
| pct         | `u64`    |         | Storage used percent across this node's commit volumes |
| avail_gb    | `u64`    |         | Storage GB available across this node's commit volumes |
| n_write     | `u64`    |         |  |
| write_bytes | `u64`    |         | bytes written to disk |
| n_segment   | `u64`    |         |  |
| n_read      | `u64`    |         |  |
| read_bytes  | `u64`    |         | bytes read from disk |

#### GET /api/v1/cmt/cursor
<a href="#get-api-v1-cmt-cursor"></a>

Report what the committers store, serve and answer

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/cmt/cursor
```

**Response** (`x2rest.Cmtcursor`):

| Field         | Type     | Default | Comment |
| ------------- | -------- | ------- | ------- |
| stream        | `string` |         | stream path |
| range         | `string` |         | sequence range (current position .. end) |
| requester     | `string` |         | request id of the fetch this cursor answers |
| n_response    | `u64`    |         |  |
| state         | `string` |         | serve, done, or err |
| send_bytes    | `u64`    |         | bytes sent to the client |
| n_msgnotfound | `u64`    |         |  |
| from          | `string` |         | source process |

#### GET /api/v1/cmt/hold
<a href="#get-api-v1-cmt-hold"></a>

Report what the committers store, serve and answer

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/cmt/hold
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

#### GET /api/v1/cmt/kvstat
<a href="#get-api-v1-cmt-kvstat"></a>

Report what the committers store, serve and answer

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/cmt/kvstat
```

**Response** (`x2rest.Kvstat`):

| Field    | Type     | Default | Comment |
| -------- | -------- | ------- | ------- |
| from     | `string` |         | source process |
| found    | `u64`    |         |  |
| notfound | `u64`    |         |  |

#### GET /api/v1/cmt/lststat
<a href="#get-api-v1-cmt-lststat"></a>

Report what the committers store, serve and answer

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/cmt/lststat
```

**Response** (`x2rest.Lststat`):

| Field     | Type     | Default | Comment |
| --------- | -------- | ------- | ------- |
| from      | `string` |         | source process |
| n_lstnode | `u64`    |         | Index nodes resident across this process's open stores |
| n_bytes   | `u64`    |         | Memory the resident index nodes take |
| max_bytes | `u64`    |         | Index node budget across open stores (topo.cmtcachemb) |

#### GET /api/v1/cmt/part
<a href="#get-api-v1-cmt-part"></a>

Report what the committers store, serve and answer

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/cmt/part
```

**Response** (`x2rest.Commit`):

| Field      | Type     | Default | Comment |
| ---------- | -------- | ------- | ------- |
| from       | `string` |         | source process |
| stream     | `string` |         | stream path |
| eof        | `string` |         | end of file sequence |
| state      | `string` |         | store lifecycle state: opening, open, error |
| online     | `bool`   |         | the commit's volume accepts commits: observed online, target unrestricted |
| datasize   | `u64`    |         | on-disk file footprint |
| streamsize | `u64`    |         | committed message bytes |
| path       | `string` |         | data file path |
| n_snap     | `u64`    |         |  |
| n_reindex  | `u64`    |         |  |
| id         | `string` |         | stream id |
| n_segment  | `u64`    |         | Store files open: the store's working set |
| n_segfile  | `u64`    |         | Store files on disk |
| comment    | `string` |         |  |
| n_kvkey    | `u64`    |         | KV keys the store holds |
