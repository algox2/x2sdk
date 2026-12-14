## index - Declare and list lookups of a stream's records by a value


### Syntax
<a href="#syntax"></a>
```usage
index: Declare and list lookups of a stream's records by a value
Usage: index [[-addr:]<string>] [options]
    OPTION      TYPE    DFLT  COMMENT
    -n                        Show numeric output (default: human-readable)
    -ssim                     Print raw ssim tuples instead of a table
    -help                     Display help and exit; alias -h
    -u                        Use unreliable channel (debugging)
    -count                    Show line count
    -v                        Verbose output
    [addr]      string  ""    The index's address, <path>:<name>; <path> names a stream or a directory
    -indextype  string  ""    (with -create) How the index stores its keys: dense, sparse or multires
    -field...   string        Message field a key comes from, as <ctype>/<field>
    -layout...  string        Text of an openacr layout a -field names; the gateway adds it
    -create                   (action) Declare a new index, publishing the declaration to /sys/cmd
    -update                   (action) Add fields to a declared index, or change its -defrag and -bufsize
    -defrag                   Gather this index's records into contiguous blocks
    -bufsize    int     0     Bytes of per-id staging buffer; zero means the engine default
    -keylen     int     0     Index each key by at most its first N bytes; 0 indexes the whole key
    -history                  Keep every value of each key, readable at <path>[<key>]@<range>
    -period     int     0     (resolution) Seconds a bar covers
    -nbar       int     0     (resolution) Bars to a block, which spans one bar of the next coarser resolution
    -max_age    int     0     (resolution) Seconds its store keeps a block; 0 keeps every block
```

### Description
<a href="#description"></a>

An index lets a reader reach a stream's records by a value they carry, without
walking the stream.  `index` declares one, changes the defrag settings of a
declared one, and lists what the cluster has declared.

Name an index `<path>:<name>`, the way a read names it.  The name is unique
among the indexes of the stream at `<path>`, so two streams may each have an
index called `user`.

#### Declaring an index on a payload field
<a href="#declaring-an-index-on-a-payload-field"></a>

Name the index and the message field that holds the id as `<ctype>/<field>`:

```
path /public/users -create
index /public/users:user -field:ams.SampMengNewUserReqMsg/user -create
```
```
index               indextype  keyspace  nfield  history  defrag  bufsize  from
/public/users:user  dense      253       1       N        N       0        x2txn-0-0
```

An index's type says how it keeps its keys: `dense` for unsigned integer ids,
`sparse` for strings of bytes.  `-indextype` left out takes the type the
fields hold.  An index may read several fields, one per message type its keys
come from, and `-update -field:<ctype>/<field>` adds one to a declared index.

Every such record written to `/public/users` from then on is indexed by its
`user` value, and the index keeps each id's newest record.  Read it as a key range
of the stream, with the index named after a colon and each id written in
decimal:

```
x2read '/public/users:user[]..'        # every id
x2read '/public/users:user[5]..[300]'  # ids 5 through 299
x2read '/public/users:user[7]'         # id 7
```

The ids come in ascending order.  Add `-history` to keep every record of each
id.  Such an index can sit beside the index above:

```
index /public/users:all -field:ams.SampMengNewUserReqMsg/user -history -create
```
```
index              indextype  keyspace  nfield  history  defrag  bufsize  from
/public/users:all  dense      1         1       Y        N       0        x2txn-0-0
```

An `@` after an id reads its records by position:

```
x2read '/public/users:all[7]@'         # every record of id 7
x2read '/public/users:all[7]@-10..'    # its last ten
```

#### Declaring a keyed index
<a href="#declaring-a-keyed-index"></a>

A keyed index is a sparse index.  Leave out `-field`, and it reads the key of
every `x2.KeyedMsg` and the row key of every `x2.SsimMsg`:

```
path /public/kv -create
index /public/kv:kv -create
```
```
index          indextype  keyspace  nfield  history  defrag  bufsize  from
/public/kv:kv  sparse     253       2       N        N       0        x2txn-0-0
```

Name fields to read other keys: `-field:x2.KeyedMsg/key` alone takes keys from
keyed messages only.  The cluster then indexes every record of the stream that
a field reads by its key, and keeps each key's newest record.  Read the current
record of every key, of a range of keys, or of one key:

```
x2read '/public/kv[]'
x2read '/public/kv[a]..[m]'
x2read '/public/kv[orders:17]'
```

The snapshot holds each live key once, in byte order of the keys, so `user/10`
comes before `user/9`.  The reader gets it in pages of at most 256 keys, and
x2read asks for each next page until the range ends.  To follow the stream after
the snapshot, take the stream's eof first, call it E0, read the snapshot, then
read the stream from E0; [index.md](/txt/x2/index.md) says why.

Declare the index `-history` to keep every value of each key, and add `@` after
a key to read its history, oldest first, or a window of it:

```
index /public/kv:kv -history -create
x2read '/public/kv[a]@'
x2read '/public/kv[a]@-10..'
```

Add `-keylen:N` to index each key by at most its first N bytes:

```
path /public/pairs -create
index /public/pairs:pairs -keylen:8 -create
```

A key longer than N bytes is indexed under its first N, so keys that begin
alike share one key of the index, and a shorter key is held whole.  A read cuts
its key the same way.  Zero, the default, indexes each key whole.

#### Declaring a keyed index on a directory
<a href="#declaring-a-keyed-index-on-a-directory"></a>

Name a directory, and the keyed index `kv` covers every stream below it, at any
depth: the streams there now, and every stream created there later, which the
office creates keyed, as `path -create -keyed` does:

```
path -create -p /public/orders/a /public/orders/b
index /public/orders:kv -create
path -create /public/orders/c
```

Each stream below holds its own `kv`, read as `x2read '/public/orders/c[k]'`.
A Kafka topic's partitions and the sender streams of an OTLP route are such
directories.  Add `-history` to keep every value of each key on every stream
below, as an OTLP route's trace streams need, since one trace reaches a stream
as several records: `x2read '/public/orders/c[k]@'` reads them all.  A
`-history` keyed index takes no keyspace of its own, so a directory of any size
costs none.

A directory takes the name `kv` and no option but `-history`.  The command
takes effect whole: it refuses when any stream below holds records, holds
another keyed index or a `kv` whose `-history` differs, or refuses the caller
`w`, and prints each such stream.  A stream that holds the same `kv` already
keeps it.

#### Listing the indexes
<a href="#listing-the-indexes"></a>

```
index
```
```
from       index                indextype  keyspace  stream_id  field                            defrag  bufsize  history  keylen
x2txn-0-0  /public/anon:kv      sparse     253       1.3        x2.KeyedMsg/key,x2.SsimMsg/pkey  N       0        N        0
x2txn-0-0  /public/imdb:kv      sparse     253       1.5        x2.KeyedMsg/key,x2.SsimMsg/pkey  N       0        N        0
x2txn-0-0  /sys/schema:kv       sparse     253       0.11       x2.KeyedMsg/key,x2.SsimMsg/pkey  N       0        N        0
x2txn-0-0  /sys/cmd:kv          sparse     253       0.0        x2.KeyedMsg/key,x2.SsimMsg/pkey  N       0        N        0
x2txn-0-0  /public/users:user   dense      253       1.6        ams.SampMengNewUserReqMsg/user   N       0        N        0
x2txn-0-0  /public/users:all    dense      1         1.6        ams.SampMengNewUserReqMsg/user   Y       16,384   Y        0
x2txn-0-0  /public/kv:kv        sparse     253       1.7        x2.KeyedMsg/key,x2.SsimMsg/pkey  N       0        N        0
x2txn-0-0  /public/pairs:pairs  sparse     253       1.8        x2.KeyedMsg/key,x2.SsimMsg/pkey  N       0        N        8
```

`index /public/users` lists the indexes of one stream, and
`index /public/users:user` lists one index.  A directory declared keyed lists
as `<dir>:kv` with an empty `stream_id`, and each stream below it lists its own
`kv`.

An index named `kv` with no `-field` is a keyed index the cluster declared
itself: genesis declares one on `/public/anon`, `/public/imdb`, `/sys/schema` and
`/sys/cmd`, and a stream created keyed gets one.  So `x2read '/sys/cmd[]'` is the
cluster's current ssim rows.  `keylen` is the width a keyed index cuts its keys
to, and 0 keeps them whole.

#### Defragmenting an index
<a href="#defragmenting-an-index"></a>

`-defrag` speeds up reads of each id's history on a dense index declared
`-history`.  `-bufsize` sets how many bytes of staging buffer each id gets:

```
index /public/users:all -defrag -bufsize:16384 -update
```
```
index              nfield  defrag  bufsize  from
/public/users:all  0       Y       16,384   x2txn-0-0
```

Defrag writes every indexed record twice.  A stream's history then reads about
2.5 times faster from disk when many streams share its partition, and a stream
alone on its partition reads no faster.  Defrag stages its copies in memory, so
start the cluster with a `cmtdefragmb` budget, for example
`-topo_opts:cmtdefragmb:64`.

#### Caveats
<a href="#caveats"></a>

- An index covers the records committed after its declaration, so declare it
  before the records it should find are written.  A keyed index is declared only
  over a stream that holds no record: `-create` refuses one over a stream that
  holds records (`holds records; declare a keyed index on an empty stream, or
  create one with path -create -keyed`).  A record written while the declaration
  is on its way lands ahead of it, outside the index.
- `-create` refuses a name already declared, a stream that does not exist
  (`no stream at /public/kv -- create the path first`), and a second index of
  one value per key on one stream (`already has a keyed index`).
- The id field is an unsigned integer of one to eight bytes, read off the payload
  as it lies in memory.
- `-keylen` applies to a sparse index.  A dense index takes its id width from its
  field, so `-create` refuses `-keylen` beside an integer `-field`.
- `-defrag` and `-bufsize` apply to a dense index declared `-history`.
- `-indextype`, `-keylen` and `-history` are fixed at `-create`, since the entries
  already written were keyed by them.  `-update` adds `-field` and changes
  `-defrag` and `-bufsize`.  Once on, defrag stays on; set `cmtdefragmb:0` to stop
  it.
- A stream with no keyed index stores its keyed records unindexed, and the
  gateway refuses a key read of it.
- The listing holds the indexes that were declared.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `index`.

### REST endpoint
<a href="#rest-endpoint"></a>
`index` is answered by every process matching `x2txn-%-0`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field     | Type     | Default | Comment |
| --------- | -------- | ------- | ------- |
| addr      | `string` | ""      | The index's address, <path>:<name>; <path> names a stream or a directory |
| indextype | `string` | ""      | (with -create) How the index stores its keys: dense, sparse or multires |
| field     | `string` |         | Message field a key comes from, as <ctype>/<field> |
| layout    | `string` |         | Text of an openacr layout a -field names; the gateway adds it |
| create    | `bool`   | false   | (action) Declare a new index, publishing the declaration to /sys/cmd |
| update    | `bool`   | false   | (action) Add fields to a declared index, or change its -defrag and -bufsize |
| defrag    | `bool`   | false   | Gather this index's records into contiguous blocks |
| bufsize   | `u32`    | 0       | Bytes of per-id staging buffer; zero means the engine default |
| keylen    | `u32`    | 0       | Index each key by at most its first N bytes; 0 indexes the whole key |
| history   | `bool`   | false   | Keep every value of each key, readable at <path>[<key>]@<range> |
| period    | `u32`    | 0       | (resolution) Seconds a bar covers |
| nbar      | `u32`    | 0       | (resolution) Bars to a block, which spans one bar of the next coarser resolution |
| max_age   | `u64`    | 0       | (resolution) Seconds its store keeps a block; 0 keeps every block |

#### GET /api/v1/index
<a href="#get-api-v1-index"></a>

Declare and list lookups of a stream's records by a value

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/index
```

**Response** (`x2rest.Index`):

| Field     | Type        | Default | Comment |
| --------- | ----------- | ------- | ------- |
| from      | `string`    |         | source process |
| index     | `string`    |         | The index, as <path>:<name> |
| indextype | `Indextype` |         | How the index stores its keys: dense or sparse |
| keyspace  | `u32`       |         | Marker byte this index keys carry |
| stream_id | `string`    |         | Stream whose records the index covers |
| field     | `string`    |         | The message fields its keys come from, comma-separated |
| defrag    | `bool`      | false   | Gather this index's records into contiguous blocks |
| bufsize   | `u32`       | 0       | Bytes of per-id staging buffer; zero means the engine default |
| history   | `bool`      | false   | Keeps every value of each key |
| keylen    | `u32`       | 0       | Index each key by at most its first N bytes; 0 indexes the whole key |
| period    | `u32`       | 0       | Seconds a bar of a resolution covers; 0 for any other index |
| nbar      | `u32`       | 0       | Bars to a block of a resolution |
| max_age   | `u64`       | 0       | Seconds a resolution's store keeps a block; 0 keeps every block |

#### POST /api/v1/index
<a href="#post-api-v1-index"></a>

Declare and list lookups of a stream's records by a value

```bash
curl -s -X POST http://<gateway>:<httpport>/api/v1/index
```
