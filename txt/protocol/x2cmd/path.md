## path - Create, remove and annotate entries in the cluster's tree


### Syntax
<a href="#syntax"></a>
```usage
path: Create, remove and annotate entries in the cluster's tree
Usage: path [[-path:]<string>] -t:<string> -linkto:<string> -parent:<regx> -comment:<string> -topiccfg:<string> [options]
    OPTION     TYPE    DFLT  COMMENT
    -n                       Show numeric output (default: human-readable)
    -ssim                    Print raw ssim tuples instead of a table
    -help                    Display help and exit; alias -h
    -u                       Use unreliable channel (debugging)
    -count                   Show line count
    -v                       Verbose output
    [path]...  string        Entries to create, remove or update; literal paths, no pattern
    -create                  Create the named entries
    -del                     Remove the named entries
    -update                  Update the named entries
    -t         string        (with -create) Kind of entry: dir, stream, link or cap; default stream
    -linkto    string        (with -create) What the link points at: a path, a path@seq or a pattern
    -npart     int     0     (with -create) Create N partition streams under the new directory
    -parent    regx          (with -create) Partitions that new streams balance across
    -comment   string        (with -create or -update) free-text description, shown by ls; - removes it
    -markerms  int     -1    (with -update) Sequence a time marker after this many idle ms; 0 stops them
    -topiccfg  string        (with -create) a /topic entry: its Kafka configs, x2db.topic attrs
    -p                       Create missing parent directories
    -keyed                   (with -create) Index the new stream's keyed records by key
    -r                       (with -del) Remove every entry below each named directory too
```

### Description
<a href="#description"></a>

`path` creates, removes and annotates entries in the cluster's tree.  Where `ls`
reads the tree, this is what changes it.

`-t` says what kind of entry to create.  A `stream` carries messages, a `dir` holds
other entries, a `link` points at something else, and a `cap` names a privileged
operation.  Left out, `-t` is `stream`.  `-linkto` gives a link its target -- a
path, one message of a path, or a pattern whose streams are then cut -- and
implies `-t:link`.  Name one message as `<path>@<seq>`.

`-npart` creates a directory holding N partition streams at once, balanced across
the partitions `-parent` selects; leaving `-parent` empty lets the cluster choose.
`-npart` implies `-t:dir`.  `-parent` is a regx over partition paths, such as
`/sys/txn/part-%`.  It places a single new stream as well.
`-p` creates the missing parent directories on the way down, and `-comment` records
a description that `ls` shows.

`-keyed` creates a stream with a keyed index, so that a key read and a key-tail
read of it answer.  `-update -markerms:N` asks a stream's appender to sequence a
time marker after N milliseconds without an append.  On a directory it sets the
interval of every stream under it, the streams made later included.  A stream
takes the interval of the nearest path at or above it that states one, so a
stream's own interval wins over its directory's.  Zero removes the entry's own
interval; a stream under a directory with an interval keeps that one.  An
interval on a directory takes `w` on the capability `/sys/cap/marker`, which
admins hold, since it reaches streams whose ACL may deny the caller write.  A link or a cap takes no interval.

Every form of this command changes cluster state, so its endpoint is a POST and a
GET naming it is not an endpoint at all.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `path`.

### REST endpoint
<a href="#rest-endpoint"></a>
`path` is answered by every process matching `x2txn-%-0`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field    | Type      | Default | Comment |
| -------- | --------- | ------- | ------- |
| path     | `string`  |         | Entries to create, remove or update; literal paths, no pattern |
| create   | `bool`    |         | Create the named entries |
| del      | `bool`    |         | Remove the named entries |
| update   | `bool`    |         | Update the named entries |
| t        | `string`  |         | (with -create) Kind of entry: dir, stream, link or cap; default stream |
| linkto   | `string`  |         | (with -create) What the link points at: a path, a path@seq or a pattern |
| npart    | `u32`     |         | (with -create) Create N partition streams under the new directory |
| parent   | `string`  |         | (regx) (with -create) Partitions that new streams balance across |
| comment  | `Comment` |         | (with -create or -update) free-text description, shown by ls; - removes it |
| markerms | `i32`     | -1      | (with -update) Sequence a time marker after this many idle ms; 0 stops them |
| topiccfg | `string`  |         | (with -create) a /topic entry: its Kafka configs, x2db.topic attrs |
| p        | `bool`    |         | Create missing parent directories |
| keyed    | `bool`    |         | (with -create) Index the new stream's keyed records by key |
| r        | `bool`    |         | (with -del) Remove every entry below each named directory too |

#### POST /api/v1/path
<a href="#post-api-v1-path"></a>

Create, remove and annotate entries in the cluster's tree

```bash
curl -s -X POST http://<gateway>:<httpport>/api/v1/path
```
