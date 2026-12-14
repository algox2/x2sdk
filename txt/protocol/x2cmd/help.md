## help - Available commands


### Syntax
<a href="#syntax"></a>
```usage
help: List the commands a process answers
Usage: help [[-cmd:]<regx>]
    OPTION  TYPE  DFLT  COMMENT
    -n                  Show numeric output (default: human-readable)
    -ssim               Print raw ssim tuples instead of a table
    -u                  Use unreliable channel (debugging)
    -count              Show line count
    -v                  List the hidden commands too
    [cmd]   regx  "%"   Command filter
```

### Description
<a href="#description"></a>

`help` lists the commands the cluster answers, one row per command, with the
comment that says what each one does.  A regx as the first argument narrows the
list, and `-v` adds the hidden commands -- the machine-facing ones a person does
not usually type.

### Sample output
<a href="#sample-output"></a>
The commands a cluster answers, without the hidden ones

```
help
from      cmd       comment
x2gw-0-0  at        Execute command at all processes matching regx
x2gw-0-0  acl       Show and change who may read, write and create under each path
x2gw-0-0  alarm     Show the fault conditions observed on the cluster's objects
x2gw-0-0  appmsg    Give an app's openacr layout a type number of the cluster
x2gw-0-0  broker    List the gateway ports a Kafka client discovers
x2gw-0-0  cd        Change the directory a session's relative paths resolve against
x2gw-0-0  cluster   Show the cluster's identity, nickname and build signatures
x2gw-0-0  cmt       Report what the committers store, serve and answer
x2gw-0-0  conn      List the sockets clients hold on the gateways, and their traffic
x2gw-0-0  core      List every node's CPU cores and the state of each
x2gw-0-0  cut       Show saved stream positions
x2gw-0-0  disk      List every node's block devices and what each holds
x2gw-0-0  fault     Make one IO call site misbehave on purpose, for a test
x2gw-0-0  grp       List the multicast and shared-memory rings, and their traffic
x2gw-0-0  gw        Report the client traffic the gateways carry
x2gw-0-0  gwport    List the ports each gateway listens on, and their protocols
x2gw-0-0  help      Available commands
x2gw-0-0  index     Declare and list lookups of a stream's records by a value
x2gw-0-0  intf      Show every node's network devices and their fabric attachment
x2gw-0-0  jsstream  Purge or delete a JetStream stream, as the NATS API would
x2gw-0-0  ls        Directory entries
x2gw-0-0  metric    Show the counters and gauges every process publishes
x2gw-0-0  node      Show the machines the cluster runs on, and take one out of service
x2gw-0-0  oidc      List, create, change and delete the OIDC issuers whose JWTs log users in
x2gw-0-0  part      Show each unit of ordering and storage: its appender and state
x2gw-0-0  passwd    Set a password, prompting for it locally and sending only its hash
x2gw-0-0  path      Create, remove and annotate entries in the cluster's tree
x2gw-0-0  perf      Show the rate and backlog at each processing stage
x2gw-0-0  proc      Show every process the cluster runs, and start, stop or kill one
x2gw-0-0  pub       List the writes not yet committed by enough committers
x2gw-0-0  read      Read stream@range on the client connection
x2gw-0-0  role      List and create the principals other principals belong to
x2gw-0-0  runlevel  Show and set the level of service the cluster is driven to
x2gw-0-0  session   Show who a socket authenticated as, and the state behind it
x2gw-0-0  shm       Show the rings processes on one node exchange messages through
x2gw-0-0  storage   Show the places committers write to, and drain one
x2gw-0-0  stream    List the message logs: their size, partition and members
x2gw-0-0  table     Count the records a process holds in memory, by kind
x2gw-0-0  token     List, mint and revoke the bearer credentials programs sign in with
x2gw-0-0  topo      Show the cluster's configuration, and change what may change live
x2gw-0-0  trace     Turn a process's diagnostic categories on and off, and list them
x2gw-0-0  txn       Report each node's message cache: protected band, delivery, refill
x2gw-0-0  uiwidget  Return the views a widget can take, their flags, and the widgets x2ui ships
x2gw-0-0  user      List, create and change the principals that sign in
x2gw-0-0  userproc  Run a program on a user's behalf, and keep it running
```

### REST endpoint
<a href="#rest-endpoint"></a>
`help` is answered by the process the request arrives at.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type     | Default | Comment |
| ----- | -------- | ------- | ------- |
| n     | `bool`   |         | Show numeric output (default: human-readable) |
| ssim  | `bool`   |         | Print raw ssim tuples instead of a table |
| u     | `bool`   |         | Use unreliable channel (debugging) |
| count | `bool`   |         | Show line count |
| v     | `bool`   |         | List the hidden commands too |
| cmd   | `string` | "%"     | (regx) Command filter |

#### GET /api/v1/help
<a href="#get-api-v1-help"></a>

Available commands

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/help
```

**Response** (`x2rest.Help`):

| Field   | Type     | Default | Comment |
| ------- | -------- | ------- | ------- |
| from    | `string` |         | source process |
| cmd     | `string` |         | command name |
| comment | `string` |         | command description |
