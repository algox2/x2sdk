## node - Show the machines the cluster runs on, and take one out of service


### Syntax
<a href="#syntax"></a>
```usage
node: Show the machines the cluster runs on, and take one out of service
Usage: node [[-name:]<regx>] [options]
    OPTION   TYPE    DFLT     COMMENT
    -n                        Show numeric output (default: human-readable)
    -ssim                     Print raw ssim tuples instead of a table
    -help                     Display help and exit; alias -h
    -u                        Use unreliable channel (debugging)
    -count                    Show line count
    -v                        Verbose output
    [name]   regx    "%"      Node filter: name (node-2), key or index (2), as a SQL regex
    -mem                      Show node memory (total/used/avail)
    -create                   (action) Admit a node: -rows stages its rows at the office, -commit publishes
    -rows    string  ""       (with -create) Rows x2topo -addnode printed, one per line, staged until -commit
    -commit                   (with -create) Check the staged rows as one node's and publish them
    -clone                    (action) Add a node on the host of the one node named, and start it there
    -update                   (action) Apply the attributes given here to the matched nodes
    -state   enum    unknown  (with -update) Desired state: stopping, offline or online (offline|stopping|online|unknown)
    -voter   string  ""       (with -update) Y or N sets the node's voter mark; one node per command
```

### Description
<a href="#description"></a>

`node` shows the cluster's nodes and lets an operator take one out of service.
A node is a machine running a set of processes, and the state column says whether
it is serving, leaving, or down.  A node is named by its name or by its index,
the way `-gw:2` names a gateway of node 2, so `node 2` and `node node-2` select
the same node.

`-mem` adds the node's memory: how much it has, how much is in use, and how much
is available.

`-update -state` changes where a node is heading.  `stopping` retires the node
gracefully: the streams that it serves move to other nodes first, and then it
exits.  `offline` takes the node down without waiting; `online` cancels a
departure already under way.  Changing a node's state requires write on
`/sys/cap/node`.

`-create` admits a node to the running cluster.  `x2topo -addnode -x2cli` prints
the commands: one or more `-create -rows` lines carry the node's rows, and
`-create -commit` publishes them with the node's streams and raises the
topology's node count by one.  The commit refuses rows that do not make the
next node, and publishes none of them.  The rows wait for the commit on the node
that answers cluster commands.  When that role moves to another node, the rows
are dropped, the commit is refused, and the rows have to be sent again.  The
node starts recorded down.  Its supervisor starts with `/sys/cmd` as a gateway
serves it after the commit, saved as `x2fs/sys/cmd.join` in the instance
directory.  A file read before the commit holds none of the node's rows, and the
supervisor stops with `lib_x2.join_norows`; read the file again.  A format
starts the cluster again from its genesis and deletes the join file, so admit
the node again after a format.  Admitting a node requires write on
`/sys/cap/node`.

`node <node> -clone` adds a node on the host of the node named, given as
`node-2` or `2`, and starts it there.  The name must select exactly one node;
one that selects none is refused as `no such node`.  The clone runs on that host
as a userproc of node N's gateway, named `clone_<N>`, under the caller's
principal.  Its output goes where a text userproc's goes when it names no
`-out`, to `/sys/log-0`.  Cloning a node requires write on `/sys/cap/node`, as
admitting one does.

The command answers when the clone ends.  It succeeds once the userproc has
exited cleanly and the cluster records the new node up, so the next command can
already reach the node.  The clone waits for every node added since it began,
so a node admitted beside it holds the answer until that node is up too.  The
command fails with the reason when the userproc goes offline: its spawn was
refused, or the admission failed, or the node did not start, as in
`the clone userproc clone_1 is offline  by:exit  reason:"exit code 1"`.  An
offline clone leaves `clone_<N>` standing, with the reason on its proc row, so
remove it with `userproc clone_<N> -del` before cloning that node again.

An edit of `node` may run 120 seconds before the gateway answers timed out.  The
clone fails on its own a little earlier, and then deletes `clone_<N>`, which
stops a job still running.  A retry sent before the delete applies is refused,
because `clone_<N>` still exists.  Two failures surface only at this deadline.
A node that started and then died reads as a node not recorded up in time.  A
spawn that was refused early reads as a clone userproc that was never created.
A spawn that fails later, for want of shared memory say, fails the clone at once
with its reason.

### Sample output
<a href="#sample-output"></a>
```
node
from       node    state  target  voter  total  used  avail  by  reason  runid
x2mon-0-0  node-0  up     online  Y
```

### REST endpoint
<a href="#rest-endpoint"></a>
`node` is answered by every process matching `x2mon-%|x2txn-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field  | Type        | Default | Comment |
| ------ | ----------- | ------- | ------- |
| name   | `string`    | "%"     | (regx) Node filter: name (node-2), key or index (2), as a SQL regex |
| mem    | `bool`      | false   | Show node memory (total/used/avail) |
| create | `bool`      | false   | (action) Admit a node: -rows stages its rows at the office, -commit publishes |
| rows   | `string`    | ""      | (with -create) Rows x2topo -addnode printed, one per line, staged until -commit |
| commit | `bool`      | false   | (with -create) Check the staged rows as one node's and publish them |
| clone  | `bool`      | false   | (action) Add a node on the host of the one node named, and start it there |
| update | `bool`      |         | (action) Apply the attributes given here to the matched nodes |
| state  | `Nodestate` |         | (with -update) Desired state: stopping, offline or online |
| voter  | `string`    | ""      | (with -update) Y or N sets the node's voter mark; one node per command |

#### GET /api/v1/node
<a href="#get-api-v1-node"></a>

Show the machines the cluster runs on, and take one out of service

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/node
```

**Response** (`x2rest.Node`):

| Field  | Type     | Default | Comment |
| ------ | -------- | ------- | ------- |
| from   | `string` |         | source process |
| node   | `string` |         |  |
| state  | `string` |         | observed liveness: up, down, or suspect |
| target | `string` | ""      | recorded target state (online/offline); empty = never set |
| voter  | `bool`   |         | Y when the node votes in partition elections |
| total  | `u64`    |         | node RAM total bytes |
| used   | `u64`    |         | node RAM used bytes (total minus free; counts page cache) |
| avail  | `u64`    |         | available bytes (MemAvailable: free plus reclaimable) |
| by     | `string` | ""      | module whose death took the node down; empty for operator |
| reason | `string` | ""      | why the node went down |
| runid  | `Uuid`   |         | recorded runid: the incarnation the last up record named |
