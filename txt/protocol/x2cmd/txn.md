## txn - Report each node's message cache: protected band, delivery, refill


### Syntax
<a href="#syntax"></a>
```usage
txn: Report each node's message cache: protected band, delivery, refill
Usage: txn [[-name:]<regx>] [options]
    OPTION        TYPE    DFLT  COMMENT
    -n                          Show numeric output (default: human-readable)
    -ssim                       Print raw ssim tuples instead of a table
    -help                       Display help and exit; alias -h
    -u                          Use unreliable channel (debugging)
    -count                      Show line count
    -v                          Verbose output
    -cursor                     (select) Show delivery cursors over the cache
    -streamcache                (select) Show the per-stream cache: records held, bytes, claim, protected band
    [name]        regx    "%"   Stream name pattern (with -cursor, -streamcache, -dedup or -trim)
    -hole                       (with -cursor) Show only cursors waiting on a cache hole
    -update                     (action) Apply the attributes given here to this txn
    -budgetmb     int     -1    (with -update) Node cache budget MB, split among its txns; 0 = topo value
    -gapfill      string  ""    (with -update) Y or N gives this txn the gapfill role; name one with at
    -evict                      (action) Evict the live and heal classes now, to cold-start a benchmark
    -refill                     (select) Show open refill requests, one row per run of records asked for
    -board                      (select) Show the boards: segments, chunks, records held and refusals
    -ledger                     (select) Show each pair: its source, kind, band and the bytes it holds
    -trim         int     -1    (action) Evict records of the streams matching -name down to N bytes
    -serve                      (select) Show serve cursors: fetches this txn answers from its cache
    -dedup                      (select) Show each dedup window: the window declared, the window held now
    -handover     string  ""    (action) Hand the partitions matching -name to this txn of the node, x2txn-N-K
```

### Description
<a href="#description"></a>

`txn` reports a txn's cache: the records the node keeps of what it sequenced,
forwarded, backs up or received, and the cursors delivering out of it.  A reader
that is keeping up is served from this cache and never touches disk.  Part of the
cache is the protected band, the records this txn keeps until the commit point
passes them, since no committer holds them yet; the rest ages out.

`-streamcache` shows what the cache holds per stream: records, bytes, the positions this
txn claims to hold and the bytes it protects.  `-cursor` shows the cursors
delivering to local readers, and `-hole` narrows those to the ones waiting on a cache hole
rather than sitting caught up at the end.  `-serve` shows the fetches this txn
answers from its cache, `-refill` the refill conversations its own readers run, and
`-board` the boards its records lie in.

`-dedup` shows each Nats-Msg-Id dedup window this txn holds as its appender:
the window that the directory declares, and the window that it holds now.  The
two differ while the txn's dedup budget cuts the window short.  A retry older
than the window held now stores a second record.  `cut` counts the seconds
until the window is whole again, and the `dedup_cut` alarm stands meanwhile.
The rows come largest first, in the order that an insert over the budget evicts
from.

The rest change the cache, and none of them touches the protected band.
`-update -budgetmb` sets the node's budget, `-trim` evicts down to a size, and
`-evict` empties the cache inline, which is how a benchmark is given a cold start.
`-update -gapfill:Y|N` gives a txn the gapfill role or takes it away, so name one
txn with `at`.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `txn`.

### REST endpoint
<a href="#rest-endpoint"></a>
`txn` is answered by every process matching `x2txn-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field       | Type     | Default | Comment |
| ----------- | -------- | ------- | ------- |
| cursor      | `bool`   |         | (select) Show delivery cursors over the cache |
| streamcache | `bool`   |         | (select) Show the per-stream cache: records held, bytes, claim, protected band |
| name        | `string` | "%"     | (regx) Stream name pattern (with -cursor, -streamcache, -dedup or -trim) |
| hole        | `bool`   |         | (with -cursor) Show only cursors waiting on a cache hole |
| update      | `bool`   |         | (action) Apply the attributes given here to this txn |
| budgetmb    | `i32`    | -1      | (with -update) Node cache budget MB, split among its txns; 0 = topo value |
| gapfill     | `string` | ""      | (with -update) Y or N gives this txn the gapfill role; name one with at |
| evict       | `bool`   | false   | (action) Evict the live and heal classes now, to cold-start a benchmark |
| refill      | `bool`   | false   | (select) Show open refill requests, one row per run of records asked for |
| board       | `bool`   | false   | (select) Show the boards: segments, chunks, records held and refusals |
| ledger      | `bool`   | false   | (select) Show each pair: its source, kind, band and the bytes it holds |
| trim        | `i64`    | -1      | (action) Evict records of the streams matching -name down to N bytes |
| serve       | `bool`   |         | (select) Show serve cursors: fetches this txn answers from its cache |
| dedup       | `bool`   | false   | (select) Show each dedup window: the window declared, the window held now |
| handover    | `string` | ""      | (action) Hand the partitions matching -name to this txn of the node, x2txn-N-K |

#### GET /api/v1/txn
<a href="#get-api-v1-txn"></a>

Report each node's message cache: protected band, delivery, refill

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/txn
```

**Response** (`x2rest.Txn`):

| Field          | Type     | Default | Comment |
| -------------- | -------- | ------- | ------- |
| from           | `string` |         | source process |
| stream         | `string` |         | streams in cache |
| cursor         | `u32`    |         | delivery cursors |
| cache          | `u64`    |         | bytes of the chunks every class holds |
| cache_max      | `u64`    |         | cache limit bytes |
| n_recv         | `u64`    |         |  |
| gapped         | `u32`    |         |  |
| ringfull       | `u32`    |         |  |
| n_refill       | `u64`    |         |  |
| refill_out     | `string` |         | refill requests in flight (awaiting a fill) |
| n_refill_to    | `u64`    |         |  |
| n_starve       | `u64`    |         |  |
| n_readreq      | `u32`    |         |  |
| hit_rate       | `string` |         | cache hit rate (delivery found the record resident) |
| serve          | `u32`    |         | serve cursors: fetches answered from this cache |
| pub            | `u32`    |         | pending publishes |
| pub_wait       | `u32`    |         | blocked publishes |
| n_pub          | `u64`    |         |  |
| n_sent         | `u64`    |         |  |
| n_bcast        | `u64`    |         |  |
| nelect         | `u64`    |         |  |
| n_ack_no_inbox | `u64`    |         |  |
| n_unread       | `u64`    |         |  |
| protect        | `u64`    |         | bytes of the protected band, in whole chunks |
| protect_max    | `u64`    |         | bytes of chunks this txn reserves for its protect classes |

#### GET /api/v1/txn/board
<a href="#get-api-v1-txn-board"></a>

Report each node's message cache: protected band, delivery, refill

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/txn/board
```

**Response** (`x2rest.Txnboard`):

| Field           | Type     | Default | Comment |
| --------------- | -------- | ------- | ------- |
| kind            | `string` | ""      | shm (a board readers map, plus a private board); private (private board only); none |
| size            | `u64`    | 0       | bytes of the board segment readers map |
| chunk_size      | `u32`    | 0       | bytes per chunk; the largest record the board carries |
| n_chunk         | `u32`    | 0       | chunks in the board segment |
| n_free          | `u32`    | 0       | chunks of the board segment nothing holds |
| n_live          | `u32`    | 0       | chunks the live class fills, in either board |
| n_heal          | `u32`    | 0       | chunks the heal class fills, in either board |
| n_held          | `u32`    | 0       | evicted chunks of either board a lane or a dispatch still references |
| n_lane          | `u32`    | 0       | lanes referencing a chunk |
| n_record        | `u64`    | 0       | records held in the chunks of both boards |
| used            | `u64`    | 0       | bytes reserved in the chunks of both boards |
| index_bytes     | `u64`    | 0       | bytes of the record index outside the chunks |
| private_size    | `u64`    | 0       | bytes of the private board: chunks no reader can open |
| n_private_chunk | `u32`    | 0       | chunks in the private board |
| n_private_free  | `u32`    | 0       | chunks of the private board nothing holds |
| n_demote        | `u64`    | 0       | records moved from the board to the private board |
| n_nochunk       | `u64`    | 0       | records refused because no chunk was free |
| n_nochunkref    | `u64`    | 0       | reference sends refused: the lane holds board_max_chunkref chunks |
| n_noboard       | `u64`    | 0       | reference sends that found no board for the lane: the record went as a copy |
| n_badref        | `u64`    | 0       | references refused by the bounds or length check |
| n_evict         | `u64`    | 0       | chunks evicted whole |
| n_evict_live    | `u64`    | 0       | records evicted from the live class's chunks |
| n_evict_heal    | `u64`    | 0       | records evicted from the heal class's chunks |
| from            | `string` | ""      | source process |
| n_protect       | `u32`    |         | chunks the protect classes hold |

#### GET /api/v1/txn/cursor
<a href="#get-api-v1-txn-cursor"></a>

Report each node's message cache: protected band, delivery, refill

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/txn/cursor
```

**Response** (`x2rest.Txncursor`):

| Field     | Type     | Default | Comment |
| --------- | -------- | ------- | ------- |
| stream    | `string` |         | stream path |
| start_seq | `string` |         |  |
| next_seq  | `string` |         |  |
| maxbyte   | `u64`    |         |  |
| nbyte     | `u64`    |         |  |
| end_seq   | `string` |         |  |
| reader    | `string` |         | consuming process |
| acklevel  | `string` |         | delivery gate: 1=sequenced, 2=committed |
| n_msg     | `u64`    |         |  |
| n_drop    | `u64`    |         |  |
| state     | `string` |         | cursor lifecycle state (x2.FetchState) |
| from      | `string` |         | source process |
| hang      | `string` |         | parked row: indexed, orphan (the index at next_seq reaches another row), or - |
| arm       | `string` |         | what fills the parked row: request, grace, or none |

#### GET /api/v1/txn/dedup
<a href="#get-api-v1-txn-dedup"></a>

Report each node's message cache: protected band, delivery, refill

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/txn/dedup
```

**Response** (`x2rest.Txndedup`):

| Field     | Type     | Default | Comment |
| --------- | -------- | ------- | ------- |
| from      | `string` | ""      | source process |
| stream    | `string` | ""      | directory the window covers, by its path |
| part      | `string` | ""      | partition whose records fill the window |
| window    | `u64`    |         | seconds the directory's x2db.dedup row declares, rounded up |
| effective | `u64`    |         | seconds back a retry is still a duplicate: window, or less while cut |
| cut       | `u64`    |         | seconds left of the cut; 0 while the window is whole |
| n_key     | `u64`    |         | keys the window holds |
| nbyte     | `u64`    |         | bytes its keys are charged against the txn's dedup budget |
| budget    | `u64`    |         | the txn's dedup budget in bytes, shared by all its windows |

#### GET /api/v1/txn/ledger
<a href="#get-api-v1-txn-ledger"></a>

Report each node's message cache: protected band, delivery, refill

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/txn/ledger
```

**Response** (`x2rest.Txnledger`):

| Field    | Type     | Default | Comment |
| -------- | -------- | ------- | ------- |
| from     | `string` | ""      | source process |
| part     | `string` | ""      | partition stream |
| held     | `u64`    |         | bytes charged to the pair that this txn still holds |
| source   | `string` |         | source process of the pair |
| kind     | `string` |         | writer, ctlwriter, rootwriter, gf or control; a lane pair takes a writer kind |
| band     | `u32`    |         | bytes of the band the pair draws from: its partition's, or a gf read's own |
| unspent  | `u32`    |         | bytes granted to a writer and not yet charged |
| withhold | `bool`   |         | the pair's grant is withheld: a policy, or an ask its band has no chunk of room for |

#### GET /api/v1/txn/serve
<a href="#get-api-v1-txn-serve"></a>

Report each node's message cache: protected band, delivery, refill

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/txn/serve
```

**Response** (`x2rest.Txnserve`):

| Field     | Type     | Default | Comment |
| --------- | -------- | ------- | ------- |
| from      | `string` |         | source process |
| stream    | `string` |         | stream path |
| range     | `string` |         | sequence range (current position .. end) |
| requester | `string` |         | request id of the fetch this cursor answers |
| pref      | `string` |         | holder the fetch named; empty for a discovery |

#### GET /api/v1/txn/streamcache
<a href="#get-api-v1-txn-streamcache"></a>

Report each node's message cache: protected band, delivery, refill

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/txn/streamcache
```

**Response** (`x2rest.Txnstream`):

| Field         | Type     | Default | Comment |
| ------------- | -------- | ------- | ------- |
| from          | `string` |         | source process |
| stream        | `string` |         | stream path |
| id            | `string` |         | stream id |
| eof           | `string` |         | one past the last message of the stream, as currently known |
| oldest_msg    | `string` |         | seq of the oldest cached record on this stream |
| n_record      | `u64`    |         | cached records |
| cache_bytes   | `u64`    |         | bytes of cached records on this stream |
| index_bytes   | `u64`    |         | bytes of this stream's record index |
| n_msg_lookup  | `u64`    |         | delivery lookups against this stream |
| hit_rate      | `string` |         | share of lookups that found the record resident |
| max_bytes     | `u64`    |         | The txn's cache budget in bytes; eviction trims every stream to it |
| freept        | `string` |         | free point: the seq below which messages may be freed |
| claim         | `string` |         | positions this txn's gf member claims: beg..next |
| protect_bytes | `u64`    |         | bytes of the stream's protected band, in whole chunks |
| maxcache      | `u64`    |         | allowance of protected bytes the appender backpressures against |
