## Tutorial 1: A local X2
<a href="#tutorial-1-a-local-x2"></a>
In this tutorial you start X2 on your own machine, look at what is running, and
stop it again.  You need the X2 binaries on your `PATH`: `x2sup`, `x2cli` and the
server processes that `x2sup` starts.  Run every command from the same
directory, since the tools find the instance through a file under `temp/`.

The commands below are live.  `abt_md -tut` runs them in a sandbox when this page
is rebuilt, and the output shown is the output of that run.

### Starting the instance
<a href="#starting-the-instance"></a>
`x2sup` is the supervisor.  It starts every other X2 process on a node and
restarts one that exits.  With `-temp` it first creates a fresh one-node
instance under `temp/`, and with `-daemon` it moves to the background.  The
command returns once the instance is ready, so the next command finds a cluster
that takes it.

```
inline-command: x2sup -temp -daemon </dev/null >/dev/null
```

Run in a terminal without the redirection, `x2sup` prints the directory that it
made and the name of its log file.  It also writes that directory's name to
`temp/x2dir`.  `x2cli`, `x2read` and `x2write` read `temp/x2dir` to find the
instance, so none of them needs an address.

### Asking the cluster what it holds
<a href="#asking-the-cluster-what-it-holds"></a>
`x2cli` is the console.  In a terminal it prompts for commands.  It also reads
commands from its standard input, one per line, which is how this page runs it.
Start with `ls /`, which lists the top of the cluster's tree:

```
inline-command: echo 'ls /' | x2cli
from       flags  path      target  owner  comment
x2mon-0-0  d      /sys
x2mon-0-0  drwct  /cut              root   Cuts: an entry here references a cut, and the cut is what a consumer stands on or an operator pins
x2mon-0-0  drw    /dev              root
x2mon-0-0  dr     /group            root   Kafka consumer groups: /group/<id>/state carries the map, /group/<id>/cut references the cut
x2mon-0-0  drt    /home             root   Home directories; each user owns /home/<user>
x2mon-0-0  drwct  /nats             root   NATS gateway root: the JetStream streams
x2mon-0-0  d      /private
x2mon-0-0  drwct  /public           root
x2mon-0-0  drwct  /topic            root
x2mon-0-0  dct    /tty
x2mon-0-0  drw    /txn              root   Kafka transactional ids: write on /txn/<id> lets a login use the id
x2mon-0-0  d      /var
```

The `from` column names the process that answered.  Every entry is a directory
or a stream.  `/public` holds streams that anyone may read and write, `/home`
holds a directory for each user, and `/sys` holds the cluster's own streams.

`node` lists the machines of the cluster.  This instance has one node, and it
is up.  With `-ssim`, `x2cli` prints each row as a tuple, and `ssimfilt`
picks the columns to show:

```
inline-command: echo 'node' | x2cli -ssim | ssimfilt x2rest.Node -field:'node|state' -t
NODE    STATE
node-0  up

```

`runlevel` says what the cluster allows.  At `service` it accepts every client
and runs user programs:

```
inline-command: echo 'runlevel' | x2cli
from       runlevel  target
x2txn-0-0  service   service
```

The entries under `/sys` carry the cluster's commands, its alarms, its schemas
and its partitions.  An anonymous session lists only the entries a role opens
to it: `/sys/alarm`, `/sys/cap`, `/sys/schema` and `/sys/txn`, which holds the
partitions that give the streams placed in them one shared order:

```
inline-command: echo 'ls /sys' | x2cli
from       flags  path         target  owner  comment
x2mon-0-0  sr     /sys/alarm           root
x2mon-0-0  dr     /sys/cap             root   Capability targets gating privileged commands
x2mon-0-0  sr     /sys/schema          root   Payload schemas, each x2.SchemaMsg keyed by its x2.SchemaId
x2mon-0-0  dr     /sys/txn             root
```

### Stopping the instance
<a href="#stopping-the-instance"></a>
To stop the cluster, set its runlevel target to `shutdown`.  This needs the
`root` principal, and `-r` signs `x2cli` in as root.  A `-temp` instance holds
a token for root, so no password is asked for.

```
inline-command: echo 'runlevel -update -target:shutdown' | x2cli -r
from       runlevel  target
x2txn-0-0  service   shutdown
```

The answer shows the level in force and the target.  The cluster then steps
down to `shutdown`, and `x2sup` exits a moment later.

[Tutorial 2](/txt/x2sdk/tutorials/tut02.md) starts an instance again and writes the
first stream.
