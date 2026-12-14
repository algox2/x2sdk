## topo - Show the cluster's configuration, and change what may change live


### Syntax
<a href="#syntax"></a>
```usage
topo: Show the cluster's configuration, and change what may change live
Usage: topo [[-name:]<regx>] [options]
    OPTION            TYPE    DFLT  COMMENT
    -n                              Show numeric output (default: human-readable)
    -ssim                           Print raw ssim tuples instead of a table
    -help                           Display help and exit; alias -h
    -u                              Use unreliable channel (debugging)
    -count                          Show line count
    -v                              Verbose output
    [name]            regx    "%"   Attributes to show
    -w                              Show only the attributes this command can update
    -update                         (action) Apply the attributes given here to the topology
    -cmtackus         int     -1    (with -update) Least interval between a holder's quick heartbeats, in us
    -ucdelayus        int     -1    (with -update) Unicast coalescing delay, us; 0 flushes at the end of the pass
    -retmb            int     -1    (with -update) Commit retention per partition in MB; 0 = unlimited
    -retsec           int     -1    (with -update) Commit retention per partition in seconds; 0 = unlimited
    -cmtsnapshot      int     -1    (with -update) Commits between a store's durable checkpoints, at least 512
    -cmtsnapshotms    int     -1    (with -update) Most ms a commit waits for its durable checkpoint
    -cmtfloormb       int     -1    (with -update) MB over retention a lagging copy may hold back; 0 = no bound
    -comment          string  ""    (with -update) Annotation on the topology; empty = leave unchanged
    -maxexpiry        int     -1    (with -update) Cap in seconds on a client's session expiry; 0 = unlimited
    -appendhbus       int     -1    (with -update) Append heartbeat delay in microseconds; -1 = leave unchanged
    -backstopus       int     -1    (with -update) Longest wait to re-ask for a missing record, us; -1 = unchanged
    -holegraceus      int     -1    (with -update) Hole grace, us, before a txn asks for a missing record
    -maxconn          int     -1    (with -update) Connections one gateway may hold, bridges included; at least 1
    -maxopen          int     -1    (with -update) Cap on open-stream rows the cluster may hold; 0 = unlimited
    -maxuser          int     -1    (with -update) Cap on users the cluster may hold; 0 = unlimited
    -maxhbtimeout     int     -1    (with -update) Cap in seconds on a client's heartbeat timeout; 0 = unlimited
    -autobatch        int     -1    (with -update) Bytes a record may pack messages into; 0 = one message per record
    -fragbytes        int     -1    (with -update) Cut a record above this many bytes into frags
    -maxpart          int     -1    (with -update) Cap on the partitions one request makes; 0 = unlimited
    -gwmoverate       int     -1    (with -update) Publish rate gap, msg/s, past which a hint moves a client
    -cmtreadskip      int     -1    (with -update) Bytes of other records a committer read may cover
    -kafkahbms        int     -1    (with -update) Interval, ms, a Kafka consumer-protocol member heartbeats at
    -kafkasessionms   int     -1    (with -update) Session timeout, ms, of a Kafka consumer-protocol member
    -usagereport      string  ""    (with -update) Anonymous usage reporting, Y or N; empty = leave unchanged
    -jsmaxchild       int     -1    (with -update) Most subject streams per JetStream stream; -1 = unchanged
    -maxdecodemb      int     -1    (with -update) MB of decoded Kafka frames a gateway holds; 0 = unlimited
    -maxforfeit       int     -1    (with -update) Cap in records on a userproc band's forfeit; -1 = leave unchanged
    -maxholdmb        int     -1    (with -update) Cap in MB on bytes one principal's cuts hold; 0 = retmb
    -storereservemb   int     -1    (with -update) Free MB a committer keeps on each store volume
    -storereservepct  int     -1    (with -update) Cap on the store reserve, percent of each volume
    -usageurl         string  ""    (with -update) Where the usage reporter posts, read at its next filing
    -jsusesec         int     -1    (with -update) Seconds a JetStream stream stays in use after its last reader
    -createtime       string  ""    (with -update) Y: new Kafka topics take CreateTime; N: LogAppendTime
    -maxpayload       int     -1    (with -update) Largest record a client may submit; applies at a full restart
```

### Description
<a href="#description"></a>

The topology is the cluster's configuration: how many processes of each kind run,
how large the caches are, what the timings are.  `topo` shows those settings and
changes the ones that may be changed while the cluster runs.

Most of them cannot be.  A setting the cluster was built from decides how many
partitions exist and how large each process's memory terms are, and moving it
would leave a running cluster describing itself wrongly; those have no option
here at all, so naming one is an unknown option rather than a change that
quietly does nothing.  `-w` narrows the listing to the settings `-update` can
set, and a setting a process reads only as it starts says `requires cluster
reboot` in its own description.

`-update` applies the settings given beside it, and each takes -1 to mean leave it
alone.  Changing the topology requires write on `/sys/cap/topo`.
[Tuning a cluster](/txt/x2sdk/guides/tuning.md) gives the settings that move
latency and throughput, and the runs that measure a change
([Measuring a cluster's performance](/txt/x2sdk/guides/performance.md)).

A zero `-retmb` puts no bound on the bytes a partition retains.  A zero
`-fragbytes` leaves the frag size to the sending interface.  A committer applies
`-cmtsnapshot` to a store as it opens the store.  `-cmtreadskip` lets one
committer read cover other records, up to that many bytes, to join two records of
one stream.  Its default is 65536.

### Sample output
<a href="#sample-output"></a>
The commit-side topology settings; a bare topo shows every attribute

```
topo cmt%
from      topoattr       value   comment
x2gw-0-0  cmtackus       100     Least interval between a holder's quick heartbeats, us; an advance after a quiet interval goes out at once
x2gw-0-0  cmtcachemb     1,000   Storage cache budget of each committer (MB), across its open partitions
x2gw-0-0  cmtdefragmb    0       Memory for defragmenting indexes, MB; 0 disables
x2gw-0-0  cmtfloormb     1,000   MB over the retention budget that a lagging storage copy may hold back (0=no bound)
x2gw-0-0  cmthome        N       First committer on the home node; saves a unicast copy, costs one-loss acklevel 2
x2gw-0-0  cmtpacekb      4,096   Storage write pacing step, KB; 0 disables pacing
x2gw-0-0  cmtpernode     1       Committer processes (x2cmt) placed on each node
x2gw-0-0  cmtreadskip    65,536  Bytes of other records a committer read may cover to join one stream's records into one read
x2gw-0-0  cmtsegmb       500     Storage file size (MB); retention frees space a file at a time
x2gw-0-0  cmtsnapshot    0       Commits between a store's durable checkpoints, at least 512; 0 keeps the store's own
x2gw-0-0  cmtsnapshotms  0       Most ms a commit waits for a durable checkpoint that covers it; 0 = no time bound
```

### REST endpoint
<a href="#rest-endpoint"></a>
`topo` is answered by the process the request arrives at.

Every endpoint below takes these parameters, as URL query parameters:

| Field           | Type     | Default | Comment |
| --------------- | -------- | ------- | ------- |
| name            | `string` | "%"     | (regx) Attributes to show |
| w               | `bool`   |         | Show only the attributes this command can update |
| update          | `bool`   |         | (action) Apply the attributes given here to the topology |
| cmtackus        | `i64`    | -1      | (with -update) Least interval between a holder's quick heartbeats, in us |
| ucdelayus       | `i64`    | -1      | (with -update) Unicast coalescing delay, us; 0 flushes at the end of the pass |
| retmb           | `i64`    | -1      | (with -update) Commit retention per partition in MB; 0 = unlimited |
| retsec          | `i64`    | -1      | (with -update) Commit retention per partition in seconds; 0 = unlimited |
| cmtsnapshot     | `i64`    | -1      | (with -update) Commits between a store's durable checkpoints, at least 512 |
| cmtsnapshotms   | `i64`    | -1      | (with -update) Most ms a commit waits for its durable checkpoint |
| cmtfloormb      | `i64`    | -1      | (with -update) MB over retention a lagging copy may hold back; 0 = no bound |
| comment         | `string` | ""      | (with -update) Annotation on the topology; empty = leave unchanged |
| maxexpiry       | `i64`    | -1      | (with -update) Cap in seconds on a client's session expiry; 0 = unlimited |
| appendhbus      | `i64`    | -1      | (with -update) Append heartbeat delay in microseconds; -1 = leave unchanged |
| backstopus      | `i64`    | -1      | (with -update) Longest wait to re-ask for a missing record, us; -1 = unchanged |
| holegraceus     | `i64`    | -1      | (with -update) Hole grace, us, before a txn asks for a missing record |
| maxconn         | `i64`    | -1      | (with -update) Connections one gateway may hold, bridges included; at least 1 |
| maxopen         | `i64`    | -1      | (with -update) Cap on open-stream rows the cluster may hold; 0 = unlimited |
| maxuser         | `i64`    | -1      | (with -update) Cap on users the cluster may hold; 0 = unlimited |
| maxhbtimeout    | `i64`    | -1      | (with -update) Cap in seconds on a client's heartbeat timeout; 0 = unlimited |
| autobatch       | `i64`    | -1      | (with -update) Bytes a record may pack messages into; 0 = one message per record |
| fragbytes       | `i64`    | -1      | (with -update) Cut a record above this many bytes into frags |
| maxpart         | `i64`    | -1      | (with -update) Cap on the partitions one request makes; 0 = unlimited |
| gwmoverate      | `i64`    | -1      | (with -update) Publish rate gap, msg/s, past which a hint moves a client |
| cmtreadskip     | `i64`    | -1      | (with -update) Bytes of other records a committer read may cover |
| kafkahbms       | `i64`    | -1      | (with -update) Interval, ms, a Kafka consumer-protocol member heartbeats at |
| kafkasessionms  | `i64`    | -1      | (with -update) Session timeout, ms, of a Kafka consumer-protocol member |
| usagereport     | `string` | ""      | (with -update) Anonymous usage reporting, Y or N; empty = leave unchanged |
| jsmaxchild      | `i64`    | -1      | (with -update) Most subject streams per JetStream stream; -1 = unchanged |
| maxdecodemb     | `i64`    | -1      | (with -update) MB of decoded Kafka frames a gateway holds; 0 = unlimited |
| maxforfeit      | `i64`    | -1      | (with -update) Cap in records on a userproc band's forfeit; -1 = leave unchanged |
| maxholdmb       | `i64`    | -1      | (with -update) Cap in MB on bytes one principal's cuts hold; 0 = retmb |
| storereservemb  | `i64`    | -1      | (with -update) Free MB a committer keeps on each store volume |
| storereservepct | `i64`    | -1      | (with -update) Cap on the store reserve, percent of each volume |
| usageurl        | `string` | ""      | (with -update) Where the usage reporter posts, read at its next filing |
| jsusesec        | `i64`    | -1      | (with -update) Seconds a JetStream stream stays in use after its last reader |
| createtime      | `string` | ""      | (with -update) Y: new Kafka topics take CreateTime; N: LogAppendTime |
| maxpayload      | `i64`    | -1      | (with -update) Largest record a client may submit; applies at a full restart |

#### GET /api/v1/topo
<a href="#get-api-v1-topo"></a>

Show the cluster's configuration, and change what may change live

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/topo
```

**Response** (`x2rest.Topoattr`):

| Field    | Type      | Default | Comment |
| -------- | --------- | ------- | ------- |
| from     | `string`  |         | source process |
| topoattr | `string`  |         | attribute name |
| value    | `string`  |         | value this process holds, or the value asked for by -update |
| comment  | `Comment` |         | what the attribute does |
