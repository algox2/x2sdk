## samp_exch - Sample X2 exchange: fan-in order entry, a hot-hot matcher pair and a trade tape
<a href="#samp_exch"></a>

`samp_exch` stands up an entire exchange and drives it from the command line.
The exchange takes `-npart` partitions, one by default, and each partition owns
some of the symbols.  Orders from many users fan into the log of the partition
that owns their symbol, and two matchers read each log hot-hot.  Two filters
per partition copy the trades and the reference data off its tape.

```bash
samp_exch -start                              # bring the exchange up on dev3
samp_exch -addorder:1,SYM0,100@10.0
samp_exch -addorder:2,SYM0,-100@10.0
samp_exch -listsymbol -listuser
samp_exch -stop                               # take it down
samp_exch -start -npart:16                    # sixteen partitions, 32 matchers
samp_exch -sim -rate:20 | x2write -stream:/public/exch/in/0/u0 -payload:x2msg
```

How many nodes it runs on is `-env`'s to say, and the default `dev3` is three
nodes.  The same exchange on one node is `samp_exch -start -env:dev1`, with
nothing else to change — see [The node count](#the-node-count).

[The SDK walk-through](/txt/x2sdk/samples/samp_exch.md) follows the source and names the
X2 feature each part uses.  The matcher itself is
[samp_meng](/txt/exe/samp_meng/README.md).

### Syntax
<a href="#syntax"></a>
```usage
samp_exch: Sample X2 exchange: fan-in order entry, a hot-hot matcher pair and a trade tape
Usage: samp_exch [options]
    OPTION        TYPE    DFLT      COMMENT
    -in           string  "data"    Input directory or filename, - for stdin
    -start                          Launch exchange
    -stop                           Stop exchange
    -env          string  "dev3"    Target environment
    -listsymbol                     List symbols
    -listuser                       List users
    -addorder...  string            Add order: usr,symbol,qty@price
    -sim                            Print random order requests to stdout, for x2write -payload:x2msg
    -rate         double  20        (with -sim) Messages per second
    -nmsg         int     0         (with -sim) Messages to print before exiting; 0 = forever
    -nsymbol      int     3         (with -sim) Symbols the orders spread over, from SYM0
    -npart        int     1         Partitions the exchange takes, one matcher position on each
    -ha           string  "hothot"  Redundancy of each partition's matchers: hothot or hotwarm
    -nusers       int     3         Order-entry streams per partition (/public/exch/in/<k>/u<u>)
    -fg                             Run x2sup as a child; print EXCH_READY and wait until stdin closes
    -verbose      flag              Verbosity level (0..255); alias -v; cumulative
    -debug        flag              Debug level (0..255); alias -d; cumulative
    -trace        string  ""        Trace expression: log categories to enable, as category[:filter],...
    -help                           Print help and exit; alias -h
    -version                        Print version and exit
    -signature                      Show signatures and exit; alias -sig
```

### The streams
<a href="#the-streams"></a>

`-start` brings up a cluster and then creates the exchange's own namespace under
`/public/exch`.  The first partitions take the system's streams and everything
placed automatically: one per node, so every node has one, plus one for the
metric history when the topology keeps it, and never fewer than two.  On `dev1`
that is partitions 0 and 1, and on `dev3` partitions 0 to 3.  The order
partitions follow them, and the partition after the last of them carries every
trade tape.  The order
partitions and the tape partition are reserved from automatic stream
assignment, so nothing lands on any of them except the streams that name it.

| Stream                     | What it carries                                       | Where it lives |
| -------------------------- | ----------------------------------------------------- | -------------- |
| `/public/exch/in/<K>/u<u>` | order entry for the symbols partition K owns          | order partition K |
| `/public/exch/order/<K>`   | the matchers' input: a link to order partition K      | — |
| `/cut/exch`                | the cut over every order link                         | — |
| `/public/exch/tape/<K>`    | partition K's trade tape: trades, new orders, cancels | the tape partition |
| `/public/exch/trade/<K>`   | partition K's trades only                             | wherever placement puts it |
| `/public/exch/refdata/<K>` | partition K's symbol and user definitions             | wherever placement puts it |
| `/userproc/meng-<K>/state` | the book of partition K's matchers                    | wherever placement puts it |
| `/public/exch/procevent`   | the lifecycle of every process the exchange runs      | wherever placement puts it |

A symbol belongs to the partition its name hashes to, so every order for one
symbol meets the one book that matches it.  `-addorder` routes each order there,
and `-start` seeds each partition with the symbols it owns and with every user.

### The node count
<a href="#the-node-count"></a>

`-env` names a registered topology, and the exchange takes its node count from
that row.  `acr topo` lists them: `dev1` is one node, `dev2` two, `dev3` three.  Nothing
else about the exchange changes with the count.  The same partitions are created
either way, and the same namespace is built on top of them.

What moves is where those partitions live.  Partition `P` is homed on node
`P mod nsup`, so with `-npart:1` the order log and the tape land on different
nodes as the count grows:

| `-env` | nodes | order entry    | trade tape |
| ------ | ----- | -------------- | ---------- |
| `dev1` | 1     | part-2, node 0 | part-3, node 0 |
| `dev2` | 2     | part-2, node 0 | part-3, node 1 |
| `dev3` | 3     | part-4, node 1 | part-5, node 2 |

On `dev2` an order lands on node 0, and the trade a matcher computes from it
lands on node 1.

`-lb:home` starts each partition's twin A on the node that hosts its order
log, and twin B on another node, so on `dev3` one node lost never takes both
twins of a partition.

### The processes
<a href="#the-processes"></a>

Every userproc of the exchange is created with `-session:exch`.

| Userproc                   | Mode         | What it does |
| -------------------------- | ------------ | ------------ |
| `meng`                     | template     | runs nothing; stands for the matchers made from it |
| `meng-<K>-A`, `meng-<K>-B` | `native-api` | read order partition K into a book and append tape K |
| `trade_filter<K>`          | `native-api` | copy the trades off tape K into `/public/exch/trade/<K>` |
| `refdata_filter<K>`        | `native-api` | copy the symbol and user definitions into `/public/exch/refdata/<K>` |

`samp_exch -stop` sends `session exch -del`, and the cluster kills every
process of the session, on whatever node it runs.

The filters are `samp_cat` userprocs.  Each copies the records that its `-inc`
pattern selects, as the typed messages the matcher wrote.

Every process riding `exch` reports its comings and goings to
`/public/exch/procevent`, as an `x2.ProcStateMsg`.  Watch them there:

```bash
x2read -r /public/exch/procevent@0.. -format:ssim -hdr:0
```

A notification reports existence, never readiness: that a child was forked and
that it exited, never that the matcher is caught up.

### The matchers
<a href="#the-matchers"></a>

One create runs every matcher.  `meng` is a template over `/cut/exch`, so the
cluster runs a pair of children on each partition the cut names
([userproc.md](/txt/x2/userproc.md#running-one-child-per-stream-of-a-cut)):

```bash
userproc meng -create -t:native-api -session:exch -cut:/cut/exch -ha:hothot -lb:home \
    -cmd:'samp_meng -out:/public/exch/tape/% -ckpt_every:10'
```

The command line names no input, no cut and no snapshot.  The cluster tells
each child its partition and its state stream, and the `%` becomes the child's
position, so the pair on partition K writes tape K.  `meng-<K>-A` and
`meng-<K>-B` read the same log and append the same tape, under replica tags `A`
and `B`.  The tape holds one copy of each record, and either matcher keeps it
moving when the other dies.

The pair shares one state stream, `/userproc/meng-<K>/state`, and `/cut/exch`
holds the joint progress of every partition.  `ls -l /cut/exch/` lists each
order log's position and each pair's snapshot beside it.  `userproc meng -stop`
and `userproc meng -start` stop and start every matcher, and each resumes its
book from the cut.

### Simulating order flow
<a href="#simulating-order-flow"></a>

`samp_exch -sim` prints a random order flow to stdout as ssim request messages,
which `x2write -payload:x2msg` sends to a matcher's order stream.  It needs no
cluster of its own.  The flow lists `-nsymbol` symbols, SYM0 and up, and users 1
to 4, and then prints one message every `1/-rate` seconds until `-nmsg`.

Each symbol has a reference price that walks one tick at a time around its
anchor, 10 + 15 times the symbol's index.  An order rests near the reference on
its own side, mostly within 1% of it, or prices a few ticks through it and
trades.  Every 250th message cancels all the orders of one user in turn, so the
book stays bounded: through samp_meng, a few hundred orders rest over three
symbols.  The flow depends only on the options, and `-rate` only paces it, so
the `samp_exch.Sim` comptest pins it.

The Matching engine demo runs the flow as a user process beside the matcher:

```bash
echo "userproc gen -create -t:native-api -cmd:'samp_exch -sim -rate:20 | x2write -stream:/public/exch/order -payload:x2msg -q'" | x2cli -r
```

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -start -- Launch exchange
<a href="#-start"></a>

#### -stop -- Stop exchange
<a href="#-stop"></a>

#### -env -- Target environment
<a href="#-env"></a>

Names a row in `x2db.topo`, which decides how many nodes the exchange comes up
on; see [The node count](#the-node-count).  It also names the instance: the
rundir is `run/public/exch.<env>` and the supervisor is `<env>.x2sup-0-0`, so
two envs run side by side without colliding.  The default is `dev3`, three
nodes.

#### -listsymbol -- List symbols
<a href="#-listsymbol"></a>

#### -listuser -- List users
<a href="#-listuser"></a>

#### -addorder -- Add order: usr,symbol,qty@price
<a href="#-addorder"></a>

#### -sim -- Print random order requests to stdout, for x2write -payload:x2msg
<a href="#-sim"></a>

#### -rate -- (with -sim) Messages per second
<a href="#-rate"></a>

#### -nmsg -- (with -sim) Messages to print before exiting; 0 = forever
<a href="#-nmsg"></a>

#### -nsymbol -- (with -sim) Symbols the orders spread over, from SYM0
<a href="#-nsymbol"></a>

#### -npart -- Partitions the exchange takes, one matcher position on each
<a href="#-npart"></a>

Each partition gets an order log, a trade tape and a hot-hot pair of matchers,
so `-npart:N` runs `2N` matchers.  The default is one partition.

#### -ha -- Redundancy of each partition's matchers: hothot or hotwarm
<a href="#-ha"></a>

`hothot`, the default, runs both twins of a partition and lets positional dedup
keep one copy of the tape.  `hotwarm` runs one twin at a time: the other waits on
the state stream's lease and takes over from the snapshot when the first dies
([userproc.md](/txt/x2/userproc.md#running-one-child-per-stream-of-a-cut)).

#### -nusers -- Order-entry streams per partition (/public/exch/in/<k>/u<u>)
<a href="#-nusers"></a>

#### -fg -- Run x2sup as a child; print EXCH_READY and wait until stdin closes
<a href="#-fg"></a>

With `-start`, samp_exch runs x2sup in the foreground as its child.  x2sup dies
with samp_exch, even when samp_exch gets a SIGKILL.  Once the exchange is up,
samp_exch prints `EXCH_READY` and reads stdin.  Close stdin or send SIGTERM to
stop the exchange.
