## part - Show each unit of ordering and storage: its appender and state


### Syntax
<a href="#syntax"></a>
```usage
part: Show each unit of ordering and storage: its appender and state
Usage: part [[-name:]<regx>] [options]
    OPTION     TYPE    DFLT  COMMENT
    -n                       Show numeric output (default: human-readable)
    -ssim                    Print raw ssim tuples instead of a table
    -help                    Display help and exit; alias -h
    -u                       Use unreliable channel (debugging)
    -count                   Show line count
    -v                       Verbose output
    [name]     regx    "%"   Partition selector
    -create                  (action) Create the next partition, homed on the node with the fewest
    -home      string  ""    (with -create) Home node, node-2 or 2; empty picks the node homing the fewest
    -isol                    (with -create) Reserve the new partition from automatic stream assignment
    -addcmt    string  ""    Assign an additional committer: an x2cmt proc id, or 'any', the first ranked
    -delcmt    string  ""    Remove a committer permanently: an x2cmt proc id; allowed while the proc is dead
    -update                  (action) Apply the attributes given here to the matched partitions
    -prefer    string  ""    (with -update) Preferred node, node-2 or 2; lb spreads them; home = home node
    -target    enum    none  (with -update) open: assign the preferred appender; close: rest closed (none|open|close)
    -retmb     int     -1    (with -update) commit retention MB (0 = unlimited); -1 = leave unchanged
    -retsec    int     -1    (with -update) commit retention seconds (0 = unlimited); -1 = leave unchanged
    -force                   Allow an edit whose selector matches more than one partition
    -showcopy                Show the serving copies in node order, with their lags behind eof
    -hold                    List every hold a referenced cut places on the matched partitions
    -acklevel  int     1     (with -hold) Who answers each held end: 1 the appender, 2 the committers
```

### Description
<a href="#description"></a>

A partition is the unit of ordering and storage: one process appends to it, several
commit it to disk, and the streams that embed into it are interleaved in the order
the appender chose.  `part` shows the cluster-wide view of each -- who appends, what
state it is in, which committers hold it, and how far each has got.

`-showcopy` puts the serving copies side by side in node order with their lags
against the end of the log, which is how a replica that has fallen behind is found.
`-hold` lists what the referenced cuts are keeping alive on these partitions, the
same information `cut` gives from the stream side, each held stream's end taken
from its holders at `-acklevel`, as `cut` takes it.

The editing options change the configuration, and the cluster then acts on it.
`-update` writes the attributes given beside it on each matched partition.
`-prefer` names the node whose txn appends the partition, and `-target:open`
assigns that appender.  `-target:close` has the appender resign, which closes
the partition's epoch and leaves it with no appender.  `-retmb` sets how many
bytes of history the partition retains, and `-retsec` how many seconds of it.  `-addcmt` assigns another committer,
taking `any` to mean the one storing the least, and `-delcmt` ends an assignment
permanently, which is allowed while that committer is dead.

`-prefer` takes a node, as `node-2` or `2`, or one of two words.  `home` sends
each matched partition back to its home node, when that node may take a
partition.  `lb` spreads the open partitions evenly over the nodes, and moves
only when some node holds two more open partitions than another, or when a
partition sits on a node that may not take one, since each move costs the
partition an epoch.  It then sends partitions home from any node that holds more
than the home, and moves partitions from the most loaded node to the least
loaded one while the two differ by two.  It stops when neither applies, so a
second `lb` moves nothing.  It moves only the open partitions the selector
matches, so a node holding only partitions it may not move can stay two above
another.  Neither word moves the root partition.

`-prefer`, `-target`, `-retmb` and `-retsec` are written by `-update`, and a
command that gives one without it is refused.  A partition whose row already
holds what the edit sets is left alone, so it is neither written nor previewed.

An edit whose selector matches more than one partition is written only with
`-force`.  Without it the command writes nothing, prints one error for each
partition it would change, and fails, so the edit previews itself:

```
part /sys/txn/part-% -update -prefer:lb
part /sys/txn/part-% -update -prefer:lb -force
part /sys/txn/part-3 -update -target:close
```

`-create` adds one partition to the running cluster, numbered after the last, and
`topo` then reports `npart` one higher.  The partition is homed on the node `-home`
names, or on the node that homes the fewest partitions, and opens there with its
committers on other nodes.  Every node learns it from `/sys/cmd`, a node that
restarts later included, so a stream placed on it with `path -create -parent`
takes writes at once.  The office refuses the create, and adds nothing, when the
stores of one more partition would need more than 80% of some node's smallest sized
store volume at the topology's retention; the refusal names `max_retmb`, the largest
`retmb` that fits.  Lower `retmb` with `topo -update` first.

```
part -create
path /public/p4 -create -parent:/sys/txn/part-4
```

### Sample output
<a href="#sample-output"></a>
```
part -ssim
x2rest.Part  part:/sys/txn/part-0  from:x2txn-0-0  id:***  appender:x2txn-0-0  state:open  target:""  health:healthy  cmt:1/1  ncmt:1  retmb:0  retsec:0  nmsg:***  lag1:***  lag2:***  n_stream:12  epoch:1  settle:***  hold:""  holdcut:***  closeage:""  closewait:""
x2rest.Part  part:/sys/txn/part-1  from:x2txn-0-0  id:***  appender:x2txn-0-0  state:open  target:open  health:healthy  cmt:1/1  ncmt:1  retmb:0  retsec:0  nmsg:***  lag1:***  lag2:***  n_stream:4  epoch:1  settle:***  hold:""  holdcut:***  closeage:""  closewait:""
```

### REST endpoint
<a href="#rest-endpoint"></a>
`part` is answered by every process matching `x2txn-%`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field    | Type         | Default | Comment |
| -------- | ------------ | ------- | ------- |
| name     | `string`     | "%"     | (regx) Partition selector |
| create   | `bool`       | false   | (action) Create the next partition, homed on the node with the fewest |
| home     | `string`     | ""      | (with -create) Home node, node-2 or 2; empty picks the node homing the fewest |
| isol     | `bool`       | false   | (with -create) Reserve the new partition from automatic stream assignment |
| addcmt   | `string`     | ""      | Assign an additional committer: an x2cmt proc id, or 'any', the first ranked |
| delcmt   | `string`     | ""      | Remove a committer permanently: an x2cmt proc id; allowed while the proc is dead |
| update   | `bool`       |         | (action) Apply the attributes given here to the matched partitions |
| prefer   | `string`     | ""      | (with -update) Preferred node, node-2 or 2; lb spreads them; home = home node |
| target   | `PartTarget` |         | (with -update) open: assign the preferred appender; close: rest closed |
| retmb    | `i32`        | -1      | (with -update) commit retention MB (0 = unlimited); -1 = leave unchanged |
| retsec   | `i32`        | -1      | (with -update) commit retention seconds (0 = unlimited); -1 = leave unchanged |
| force    | `bool`       | false   | Allow an edit whose selector matches more than one partition |
| showcopy | `bool`       | false   | Show the serving copies in node order, with their lags behind eof |
| hold     | `bool`       |         | List every hold a referenced cut places on the matched partitions |
| acklevel | `u8`         | 1       | (with -hold) Who answers each held end: 1 the appender, 2 the committers |

#### GET /api/v1/part
<a href="#get-api-v1-part"></a>

Show each unit of ordering and storage: its appender and state

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/part
```

**Response** (`x2rest.Part`):

| Field     | Type     | Default | Comment |
| --------- | -------- | ------- | ------- |
| part      | `string` |         | partition path |
| from      | `string` |         | source process |
| id        | `string` |         | stream id |
| appender  | `string` |         | appender process |
| state     | `string` |         | open/closing/closed; vote = awaiting an appender; attach = appender named, not yet attached |
| target    | `string` |         | configured target state (open/close); empty = none |
| health    | `string` |         | healthy: every copy takes records; degraded: some; failed: none |
| cmt       | `string` |         | Copies that take records / copies expected |
| ncmt      | `i32`    |         | Target commit copies (part row; -1 resolved to topo default) |
| retmb     | `i32`    |         | Commit retention MB (0 = unlimited) |
| retsec    | `i32`    |         | Commit retention seconds (0 = unlimited) |
| nmsg      | `u64`    |         | committed message count |
| lag1      | `string` | ""      | the most advanced serving copy's lag behind eof (+N); part -showcopy names the copies |
| lag2      | `string` | ""      | the second copy's lag behind the first (+N) |
| n_stream  | `u32`    |         | embedded streams, lanes excluded |
| epoch     | `u64`    |         | The partition's current epoch |
| settle    | `u64`    |         | Settlement: the partition position enough copies hold; acklevel gates only above it |
| hold      | `string` | ""      | lowest position a referenced cut holds; empty = nothing holds this partition |
| holdcut   | `string` | ""      | a cut whose component sets the hold; part -hold lists them all |
| closeage  | `string` | ""      | seconds a forced close round has waited on committer eofs; empty = no round in flight |
| closewait | `string` | ""      | a committer whose eof answer the close round waits for; +N = how many more |
