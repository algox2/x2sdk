## Userproc and the shm bridge
<a href="#userproc-and-the-shm-bridge"></a>

A userproc is a command the cluster runs for you on one of its nodes.  It is not
part of the topology, and it reaches cluster streams over shared memory with no
socket.  Its definition is a row the cluster keeps, so the cluster
starts it, restarts it after a crash when `-maxrestart` allows
([Restart](#restart)), starts it again after its node restarts,
and moves it when you point it at another node.

`-t:` picks how the child talks to the cluster:

| `-t:`            | The child                                             | What it reaches |
| ---------------- | ----------------------------------------------------- | --------------- |
| `text` (default) | reads lines on stdin, writes lines on stdout          | one input stream and one output stream |
| `bin`            | reads and writes raw `ams` frames on stdin and stdout | one input stream and one output stream |
| `pty`            | runs on a terminal: job control, window size, curses  | one input stream and one output stream |
| `native-api`     | links `lib_x2cli` and is a full X2 client             | any stream its principal's ACLs allow |

Every userproc holds a client session at its node's gateway.  A `native-api`
child holds it itself, and can open, read, publish and run commands like a
socket client.  The first three modes run the command behind `ams_bridge`,
which holds the session on the command's behalf: it reads `-in` into the
command and publishes what the command writes onto `-out`.

### Usage
<a href="#usage"></a>

```bash
userproc <name> -create -cmd:<cmd> -in:<s> -out:<s>        # a text filter
userproc <name> -create -cmd:<cmd> -t:native-api           # a full client
userproc <name> -create ... -parent:<proc>                 # place it at this attach point
userproc <name> -create ... -session:self                  # end it when this login ends
userproc <name> -create ... -session:<session>             # end it with that session
userproc <name> -create ... -maxrestart:<n>                # re-fork up to n times after a crash
userproc <name> -create ... -memlimitmb:<mb>               # RLIMIT_AS for the child
userproc <name> -create ... -confine:confined              # run it no looser than this
userproc <name> -create ... -detach                        # let its descendants outlive it
userproc <name> -stop                                      # SIGTERM; the definition stands
userproc <name> -kill                                      # SIGKILL; the definition stands
userproc <name> -start                                     # run it again
userproc <name> -update -parent:<proc>                     # move it
userproc <name> -update -backpressure:<A>-<B>              # give a reader a backpressure band
userproc <name> -del                                       # forget it and stop the child
userproc <name> -create -t:native-api -cut:<entry> ...     # one child per stream of a cut
userproc <name> -create ... -cut:<entry> -ha:hothot        # twins per stream: hothot or hotwarm
userproc <name> -create ... -cut:<entry> -lb:home          # a child beside its input's appender
userproc <name> -create ... -lb:pernode                    # one child on every node
userproc [<regx>]                                          # list userprocs
shm user-%                                                 # the shm rings they own
```

[x2cmd userproc](/txt/protocol/x2cmd/userproc.md) lists every option.  The
listing shows each userproc's mode, what it is doing (`state`) and what it was
asked to do (`target`), its attach point (`parent`), its principal (`user`), the
session that owns it, the directory it was created in (`cwd`), its `proc_id`,
the child's `pid`, and `maxrestart` beside `n_restart`, the attempts spent.

### Creating one
<a href="#creating-one"></a>

One name is one userproc cluster-wide, however many gateways the creates race
through.  The cluster places each one:

- **Attach point.**  `-parent:<proc>` names it, a gateway.  Without it the
  cluster picks an eligible attach point.  The answer reports the placement.
  The spawn itself is asynchronous; `proc <name>%` shows the child running, and
  a spawn that fails leaves the proc row offline with the reason.
- **Principal.**  `-user:<principal>` names who the child runs as.  Root may
  name any principal; anyone else runs as themselves, whatever they name.
- **Isolation.**  The principal's isolation, the topology's ceiling and
  `-confine:` together decide what the command can reach, and the strictest of
  the three applies ([confinement.md](/txt/x2/confinement.md)).
- **Position.**  The create records the caller's current directory on the
  userproc.  A `native-api` child's session starts there, so a relative stream
  name means to the child what it meant to its creator.  A later `cd` at the
  creating terminal moves the terminal only.  A relative `-in` or `-out`
  resolves against the same directory, and a range survives it: `-in:feed@0..`.
- **Owner.**  `-session:` names the session whose end kills the userproc.
  `self` is the caller's own login.  `background`, the default, is the
  cluster's named session, which never ends, so it is how a service is run.
  Any other value names a session key.  Your own sessions are yours to name;
  another principal's takes write on `/sys/cap/conn`.  The pre-login session
  `anon` owns nothing, and a spawn naming it is refused.

A name is letters, digits and `_`, at most 30 bytes, and never starts with
`x2`.  It is the key of the cluster's userproc table and the prefix of the
child's metrics.

### Grouping services in a named session
<a href="#grouping-services-in-a-named-session"></a>

A named session is a box you own, with the lifetime of `background`.  Services
in it outlive your login, and ending the box stops them together:

```bash
session feeds -create                                # takes c on /sys/cap/conn
userproc quotes -create -cmd:'...' -session:feeds
userproc trades -create -cmd:'...' -session:feeds
session feeds -del                                   # stops quotes and trades
```

A later login names `feeds` to add a third.  `session` lists your sessions and
`session -all` with r on `/sys/cap/conn` lists every one; the `sesstype` column
reads `client` or `named`.
The `background` session cannot be ended.

### Running one child per stream of a cut
<a href="#running-one-child-per-stream-of-a-cut"></a>

An exchange takes four partitions, and each partition needs a matcher that
checkpoints its book.  The cut over the four order streams is one object, the
joint progress of all of them, and the matchers are its members.  Name the cut
on the create, and the cluster runs one child per stream the cut names:

```bash
path /cut/exch -create -linkto:/public/exch/order/%@eof
userproc meng -create -t:native-api -session:exch -cut:/cut/exch \
    -cmd:'samp_meng -out:/public/exch/tape/% -ckpt_every:10'
```

`meng` is a template.  It runs nothing itself, and its children are `meng-0`
to `meng-3`, named by the position of their stream in the cut, which lists its
streams in stream id order.  The command line is the same for every child,
and the cluster tells each one which stream is its own:

| A child learns            | From |
| ------------------------- | ---- |
| its input                 | the stream at its position in the cut |
| its state stream          | `/userproc/<template>-<position>/state`, made with the child |
| the cut it is a member of | the template's `-cut` |
| a `%` in an output        | its position, so `meng-2` writes `/public/exch/tape/2` |

The cluster assigns each stream to its child's state stream.  Each child
resumes from the cut, which names its input's position and the snapshot that
accounts for it, and the other members' streams are not its own.  The
assignment never moves: a child that dies restarts in place under
`-maxrestart`, since its snapshot holds the state of its own input alone.

`-ha` runs two twins per position, `<template>-<position>-A` and `-B`, and the
platform sets everything else they need:

| `-ha`     | Twin A               | Twin B               | Outputs and state |
| --------- | -------------------- | -------------------- | ----------------- |
| `hothot`  | reads at acklevel 1  | reads at the promise | both append, under replica tags A and B; positional dedup keeps one copy |
| `hotwarm` | reads at the promise | reads at the promise | one twin holds the state stream and the outputs; the other waits, and takes over from the snapshot when the first dies |

Hot-hot needs a deterministic program, since the dedup keeps whichever copy of
a position lands first.  Hot-warm allows any program.  Twin B attaches on a
node other than twin A's whenever another node can host it, and moves to one
when a node comes up later, while twin A runs, and back to an up node when its
new node falls before twin B starts there; so one node lost never takes both
twins while two nodes are up.  `-update -parent` refuses to put a twin on
its partner's node while another node can host it.  `-lb:home` starts twin A
on the node that appends its input.

A verb given on the template, `-stop`, `-start` or `-kill`, reaches every
child, and `-del` forgets the template and its children.  `-update` on the
template rewrites the template and every child as if given on each.  A child
whose command changed restarts on the new one and resumes from its state
stream; twin A restarts first, and twin B once twin A serves again, so one twin
serves throughout.  Twin A serves once its new child has logged in and opened
its state stream for write: a hot-hot twin does so after its resume, a hot-warm
twin as it stands by for the lease.  The cluster reads both from rows
the gateway posts for every client.  Twin B restarts anyway 60 seconds after its
turn came, which bounds the wait for a twin A that never serves again.  A template verb
reaches all of the children or none: a caller who may not command one child,
say one rebound to another login with `-update`, is refused the whole verb.
A child takes verbs of its own as well.

Caveats:
- The children are made once, from the streams the cut names at the create.
  A stream a later cut edit adds is held by the cut and read by nobody until
  the template is created again.
- A template's `-update` takes neither `-parent` nor `-in`, since each child
  keeps its own attach point and input.  `-update` keeps the state; `-del`
  removes the state streams, and a template created again starts over.
- The state streams belong to the template's run user and count against its
  stream cap.
- A template over a cut whose streams another template's children hold is
  refused, since its children would resume their inputs over an empty state.
- A child is a native-api client that checkpoints with `lib_x2cli`, and it
  reads exactly one input.

### Running one child on every node
<a href="#running-one-child-on-every-node"></a>

A service that belongs to the machine, a sniffer beside a network card or a
reporter of a node's own usage, runs once on every node.  Create it with
`-lb:pernode`:

```
userproc snoop -create -lb:pernode -cmd:'...'
```

`snoop` is a template, and its children are `snoop-0`, `snoop-1` and so on, one
per node, named by the node's index.  Each child is attached to its node's first
gateway and runs on that node.  A node that is down when the
template is created runs its child when it comes back, and a node the cluster
admits later with `node -create` gets a child at the admission.

A child that exits 0 has found nothing to do on its node.  It stops, with its
definition standing, and the other nodes' children run on.  `userproc snoop
-start` runs every stopped child again, and a child that exits nonzero is a
crash like any userproc's, under `-maxrestart`.  A verb given on the template,
`-stop`, `-start`, `-kill` or `-del`, reaches every child, and a child takes
verbs of its own as well.  A verb reaches a child whether it runs or not, and a
child on a node that is down finds the verb's effect when the node returns.

Caveats:
- A child that rests reads offline by `rest`, and raises no alarm.
- `-lb:pernode` takes no `-cut` or `-ha`.
- A per-node template runs in the background session.  It stands for nodes the
  cluster admits later, so it outlives any one client session, and the cluster
  refuses `-session:self` or a session key with it.

### Notifications
<a href="#notifications"></a>

Point a session at a stream, and every userproc it owns reports its lifecycle
there:

```bash
session -update -notifystream:/acme/control              # your own login's session
session feeds -update -notifystream:/acme/svc-events     # a named session
x2read '/acme/svc-events@0..'                            # watch the fleet
```

Each record is an `x2.ProcStateMsg` stating what the proc's `x2db.procstate`
row on `/sys/cmd` states: the state, the
pid, what took the proc down (`exit`, `signal`, `oom`, `hbtimeout`, `conn`), the
reason, and the userproc's name.  Setting the channel takes write on the
stream, and reading it takes read on the stream alone, so a fleet is watchable
without read on `/sys/cmd`.  The fleet is the set of procs bound to the stream,
`proc notify_stream:<path>`.

A userproc owned by `background` reports to the channel of the session that
created it.  The spawn copies the channel onto the proc row, so a service keeps
reporting after the session that started it is gone.  With no channel set,
nothing is published.

Caveats:
- A notification says a process exists or has died.  Whether it has loaded its
  state, or has subscribed to anything, is for the process to publish itself.
- A spawn issued after a session update reports to the new channel.
- A setting that matches no session answers nothing; the confirmation names the
  session and the gateway that applied it.

### The definition and the incarnation
<a href="#the-definition-and-the-incarnation"></a>

The definition is the `x2db.userproc` row: the command, mode, principal, owner,
position, streams, restart budget, memory limit, attach point, and a target of
`start` or `stop`.  The incarnation is the running child and its `x2db.proc`
row.  The cluster keeps the incarnation in line with the definition.

| Verb      | Effect |
| --------- | ------ |
| `-create` | records a definition and starts it |
| `-stop`   | sets the target to stop and sends SIGTERM; a child that ignores it is sent SIGKILL |
| `-kill`   | the same with SIGKILL at once |
| `-start`  | sets the target to start and forks again; it also restores the restart budget |
| `-update` | edits the definition in place |
| `-del`    | forgets the definition and stops the child; it answers once the delete is applied |

A stop is recorded as a stop, so it spends no restart attempt.  A child that a
start brings back keeps its `proc_id`, its shm rings, its metrics prefix and its
proc row.  A node that restarts starts the userprocs naming it again.

`-update` applies every attribute you name and keeps the rest.  `-backpressure`,
`-parent` and `-maxrestart` take effect at once: the move stops the child on the
old node and starts it on the new one.  `-cmd` restarts the child on the new
command, and so do `-in` and `-out` for a `bin`, `text` or `pty` child, whose
adapter command line names them.  Otherwise `-user`, `-in`, `-out`,
`-memlimitmb`, `-shmkb` and `-hbtimeout` apply to the next incarnation, and the
answer lists them under `pending`.

```bash
userproc svc -update -backpressure:2000-40000
userproc svc -update -parent:x2gw-1-0
userproc svc -update -maxrestart:3 -memlimitmb:512
userproc svc -update -cmd:'svc -threads:4'                 # restart on a new command
```

Caveats:
- `-t`, `-session`, `-cut`, `-ha`, `-lb` and `-detach` cannot be updated;
  delete and create.
- Only root changes `-user`.
- `-create` and `-update` in one command are refused.
- A node that goes down keeps its userprocs: nothing moves them elsewhere until
  you do, since the node may still be running them.
- After a `-del`, the name is free only once the deletion has gone around
  `/sys/cmd`, so an immediate re-create of the same name can be refused.  Use
  `-stop` and `-start` to restart a service under its name.

### Descendants
<a href="#descendants"></a>
Every process the child starts dies with it.  The child runs in a pid namespace of
its own, so a descendant that calls setsid, or whose parent exits, still goes when
the child exits, when the definition is deleted, or when the supervisor dies.  A
stop's SIGTERM goes to the child alone, which asks the command once, as its mode
says: a hangup for `pty`, the end of its input and one SIGTERM for `text` and `bin`, and
one SIGTERM for `native-api`.
A descendant that a shell runs without exec gets no SIGTERM; it dies with the child.

`-detach` starts the child outside such a namespace, so its descendants outlive
it.  A command that starts a daemon and exits needs it, as the start of a node
beside a running one does (`x2topo -addnode -cohost`).  A SIGTERM reaches the
child alone, and a del's SIGKILL and `proc -kill` reach its process group.  A
descendant that left the group, as a daemon does, outlives all of them, and so does every descendant when
the supervisor dies.  `-detach` is set at
create and is not editable.

### Restart
<a href="#restart"></a>

`-maxrestart:<n>` re-forks the child after a crash, up to n times, one second
apart.  The default is 0, never.  An exit with status 0 is not a crash: the
definition retires with the child.  When the budget is spent the proc row stays
offline with the death on it, which raises `proc_offline`, and the target still
reads `start`.  Time returns no attempts, so a service that crashes once a month
goes down for good on its nth crash; `-start` restores the budget.  An
adapter-mode command's crash counts the same way, because the adapter in front
of it exits with the command's status.

### Asking for a checkpoint
<a href="#asking-for-a-checkpoint"></a>

Write an `x2.SnapReqMsg` into the child's input to ask it for a checkpoint:

```bash
echo x2.SnapReqMsg | x2write -payload:x2msg /public/orders
```

The child takes the checkpoint when it reads the request, at the request's
position, and its app never sees the record.  Every copy of the child reads the
request at that position, and so does a replay after a restart, so twins write
the same snapshot at the same place on their shared state stream.  A checkpoint
only shortens the replay after a restart, so no correctness depends on it.

Caveats:
- No signal takes a checkpoint.  `-stop` sends SIGTERM, and a checkpoint-aware
  child exits once its publishes leave, without a checkpoint; the next
  incarnation replays from the last cut.
- Every reader of the stream meets the request, and each checkpointing one takes
  a checkpoint there.  A reader that does not checkpoint sees an `x2.SnapReqMsg`
  record.
- A template child reads a whole partition, so a request written to any stream
  of that partition reaches it.

### Native-api clients
<a href="#native-api-clients"></a>

A `native-api` child is an ordinary `lib_x2cli` client whose connection runs
over shm to its attach-point gateway.  `x2cli`, `x2read` and `x2write` all work
this way when given `-proc:`.  The child connects with no credentials, and the
gateway gives it the principal of its userproc, so it runs as no other.

It reads streams over shared memory, so a record reaches it without a network
hop.  Opening a stream goes through the gateway, which authorizes the read.

Caveats:
- An `-inorder` read is refused.
- The connection is not re-established.  When the gateway drops it, for
  instance at the heartbeat deadline of a wedged child, the gateway marks the
  proc offline with `by:conn` and the child is killed.
- A child sends no heartbeats unless its definition sets `-hbtimeout`.  Its
  connection lives as long as the child, as a process lives until it exits:
  the child may stop running for any length of time (a debugger, a long
  computation, a stopped signal), and while it reads nothing its own data
  waits.  The supervisor, its parent, sees it end.
- `-hbtimeout:<sec>` asks for heartbeats and sets the gateway's idle deadline
  for the child: a child whose main loop stops for longer is dropped.  The
  definition alone decides: the gateway reads no `-hb` or `-hbtimeout` from
  the child's command line, and its connect reply tells the child the
  figure in force.

### Adapter modes
<a href="#adapter-modes"></a>

The `bin`, `text` and `pty` modes run the command behind `ams_bridge`, a
native-api client that reads `-in`
from its end and publishes onto `-out` as one of the stream's many writers.  It
hands the command each message of each record, and translates:

- `bin` passes raw `ams` frames both ways.
- `text` writes each `x2.RawMsg`'s data with a newline, and wraps each output
  line in an `x2.RawMsg`.  Anything that is not an `x2.RawMsg` is dropped on the
  way in.
- `pty` runs the command on a terminal.  Output chunks and keystrokes travel as
  `x2.RawMsg`, an `x2.TtyWinszMsg` resizes the terminal, and the child's exit
  publishes an `x2.TtyExitMsg` on `-out`.  `-del` hangs the terminal up.  The
  x2ui Console runs its sessions this way, as stream pairs under `/tty/`, where
  the session's streams are readable by its owner and root and double as a
  recording.

Backpressure runs end to end: a slow command holds its reads back at the
gateway, and a slow cluster holds the command's output back in its pipe.

Caveats:
- One input stream and one output stream per adapter-mode userproc.  A bare
  `-in` name follows the stream from its end; `-in:name@<range>` names a
  window, and the end of a bounded window stops the command.
- A `text` filter sees nothing of a stream of typed messages, such as a matching
  engine's tape.  Run a native-api client instead, as `samp_exch` runs
  `samp_cat -inc`.
- stderr is merged into stdout.
- `-in` and `-out` must exist before the create; a bad name is refused at once.
- A stop reaches the command through the adapter, which also closes its stdin,
  so a program that only reads learns of it.  An `ams.TerminateMsg` on `-in`
  stops it the same way without a signal.

### Metrics
<a href="#metrics"></a>

A `lib_ams` child defines a metric with `lib_ams::MetricDef` and sets it with
`MetricSet` or `MetricInc`.  It reaches the monitor under
`<userproc name>.<metric>`, so `metric meng.%` finds a userproc named `meng`,
and the name stays the same across restarts.

The supervisor makes the child's metrics ring before the fork, as
`<prefix>-<id>.prmon-0.ams`, with the node's monitor as its reader; a node with
no monitor gets no ring, and the child runs without publishing (`MetricDb::open`
returns none).  The child
writes a definition (`x2.DefMetricMsg`) the first time it publishes a metric,
a sample (`x2.PubMetricMsg`) each time the value moves, and a retirement
(`x2.UndefMetricMsg`) when the metric goes away.  A metric whose definition
carries a label tuple, the Prometheus family and its labels, is on the
gateway's `/metrics` page too, with `x2node` added by the monitor.

A Rust child does the same with `lib_ams::MetricDb` (`rs/lib_ams`):
`MetricDb::open` takes the parsed `-proc:` spec and opens the ring the spec
names, `def` defines `<nick>.<name>` with its type, unit and label tuple
(`label_tuple`), `set`, `set_n`, `touch` and `inc` move it, `undef` retires
it, and `publish` writes what is due.  Nothing waits: a message the ring has
no room for stays queued for the next `publish`, so the child calls it on a
cadence of its own, once a second say.

A process that is not a userproc has no metrics ring, and publishes through its
gateway session instead ([client metrics](/txt/protocol/x2/README.md#client-metrics)).
A C++ client does it with `lib_x2cli::MetricDef` and `MetricSet`.  The
gateway keeps such a metric under the head `client.` and the session's principal, as
`client.<principal>.<client>.<metric>`, so no userproc's name can equal one; the name
`client` is not a userproc's.

### Where the data lives
<a href="#where-the-data-lives"></a>

| What                      | Where |
| ------------------------- | ----- |
| the definition            | `x2db.userproc` row on `/sys/cmd`; a child's row names its template |
| a child's state           | `/userproc/<template>-<position>/state`, and its `x2db.cutmember` row |
| the incarnation           | `x2db.proc` row, keyed `user-<node>-<slot>`, stable per name |
| the bridge to the gateway | `x2db.bridge` row, and `/dev/shm/<prefix>-user-<n>-<s>.userpr-<s>.ams` (child writes) and `.pruser-<s>.ams` (child reads) |
| metrics                   | the monitor, under `<name>.<metric>`, published on `/dev/shm/<prefix>-user-<n>-<s>.prmon-0.ams` |
| lifecycle                 | `/sys/cmd`, and the session's notification stream when one is set |

### The -proc: argument
<a href="#the-proc-argument"></a>

The cluster appends one argument to your command, `-proc:`, and a child that
links `lib_ams` passes it to `lib_ams::Init`.  It is a comma-separated list of
`key:value` tokens:

```bash
-proc:id:user-0-7,prefix:/dev/shm/x2,in:pruser-0-7,out:userpr-0-7,nick:matcher
```

| Key                          | Meaning |
| ---------------------------- | ------- |
| `id`                         | the child's proc id |
| `prefix`                     | the shm file prefix |
| `in`                         | the shm group the child reads |
| `out`                        | the shm group the child writes |
| `nick`                       | the userproc name, the prefix of the child's metrics |
| `cut`, `src`, `state`, `pos` | for a template's child: its cut, its input, its state stream and its position |
| `replica`, `ha`              | for a twin: its tag and the redundancy of the pair |

The other keys include `shadow`, which runs a checkpointed reader as a shadow of its
own output ([checkpoint.md](/txt/x2/checkpoint.md#shadowing-a-reader)).

A native-api child's command schema must include the `proc` field.  The
argument carries no stream position; a reading child is given its streams, and
its consumer group's entry, on its own command line
([checkpoint.md](/txt/x2/checkpoint.md)).

### Debugging
<a href="#debugging"></a>

- `shm user-%` lists every ring a userproc owns with its file and owner, from any
  client; `shm <name>.userpr-%` narrows it to one child's output ring, for
  `amsspy`.
- `userproc <name> -v -create ...` passes `-v` to the adapter, which traces every
  message and byte.

### Examples
<a href="#examples"></a>

```bash
# a text filter from one stream to another
userproc upper -create -cmd:"tr a-z A-Z" -in:/public/in -out:/public/out

# a reader as a service, restarted after crashes, in its own box
session feeds -create
userproc quotes -t:native-api -session:feeds -maxrestart:3 -create -cmd:'...'

# a packet sniffer pinned to the node whose interface it captures
userproc data0_3 -t:native-api -parent:x2gw-0-0 -create \
    -cmd:'x2snf -net:ext-0 -stream:/public/snf/sample/data0_3'
```

`x2bench` spawns its shm workers with `-session:self`, so a killed benchmark
leaves no orphans, and points its session's channel at its command stream, so a
worker that dies early is reported with its cause.  `samp_exch` runs its
matchers in one named session, and waits on the channel for the death a kill
causes.
