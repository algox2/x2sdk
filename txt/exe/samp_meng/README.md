## samp_meng - Sample matching engine
<a href="#samp_meng"></a>
samp_meng is a small matching engine whose whole interface is a set of AMS
message types.  It reads requests, keeps an order book in its in-memory
database, and writes the book's events as messages.  It runs in one of two
modes.  As a pipe filter it reads requests on stdin and prints events on stdout.
As an X2 reader it reads an order log from a stream, appends its events to
another stream, and checkpoints its book.

### Syntax
<a href="#syntax"></a>
```usage
samp_meng: Sample matching engine
Usage: samp_meng [options]
    OPTION       TYPE    DFLT  COMMENT
    -in          string  ""    Order log to match; required with -cut
    -proc        string  ""    How this process attaches: <proc_id>, or a key:value list
    -out         string  ""    Stream matcher output is appended to
    -cut         string  ""    Cut entry to stand on; naming one makes this matcher checkpoint and resume
    -snap        string  ""    Stream this matcher writes its snapshot to
    -ckpt_every  int     0     Take a checkpoint every N input positions; 0 = only at a snapshot request
    -replica     string  'A'   Append replica tag: distinct tags let two matchers co-append one tape
    -acklevel    int     0     Acklevel the order log is read at; 0 = the cluster's promise
    -verbose     flag          Verbosity level (0..255); alias -v; cumulative
    -debug       flag          Debug level (0..255); alias -d; cumulative
    -trace       string  ""    Trace expression: log categories to enable, as category[:filter],...
    -help                      Print help and exit; alias -h
    -version                   Print version and exit
    -signature                 Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

samp_meng answers each request with zero or more events.  `acr
ctype:ams.SampMeng%` lists the message types.

| Request                        | What samp_meng does                    | Events |
| ------------------------------ | -------------------------------------- | ------ |
| `ams.SampMengNewSymbolReqMsg`  | adds a symbol with an empty book       | `ams.SampMengNewSymbolMsg` |
| `ams.SampMengNewUserReqMsg`    | adds a user                            | `ams.SampMengNewUserMsg` |
| `ams.SampMengNewOrderReqMsg`   | matches the order, then rests the rest | `ams.SampMengOrderTradeMsg`, `ams.SampMengCancelOrderMsg`, `ams.SampMengNewOrderMsg` |
| `ams.SampMengCancelReqMsg`     | removes one resting order              | `ams.SampMengCancelOrderMsg` |
| `ams.SampMengMassCancelReqMsg` | removes every resting order of a user  | `ams.SampMengCancelOrderMsg` |

A symbol or a user that exists already produces no event.  So does an order
that names a symbol or a user the book does not hold, and a cancel of an order
that is not resting.

### Matching
<a href="#matching"></a>

A positive `qty` buys and a negative one sells.  samp_meng gives each new order
the next order id, and matches it against the other side of its symbol's book.
The best resting order trades first: the highest bid or the lowest offer, and at
one price the order that arrived first.  Each fill trades at the resting
order's price, and matching stops at the first resting order whose price does
not cross.

Each fill writes an `ams.SampMengOrderTradeMsg` that names the resting order,
its symbol and side, and the quantity the fill leaves on it.  A resting order
that fills completely also gets an `ams.SampMengCancelOrderMsg`, which names its
symbol too.
What is left of the new order rests on the book, announced by an
`ams.SampMengNewOrderMsg` that carries the quantity left and the side.  With `ioc:true` the
remainder is dropped with no event.

### The two modes
<a href="#the-two-modes"></a>

With no `-cut`, samp_meng is a pipe filter.  It reads requests as ssim text on
stdin and prints events on stdout, or, given a `-proc`, it reads and writes AMS
shared memory.  Each order is stamped with the wall clock.

With `-cut`, samp_meng is a native-api X2 client, usually run as a userproc.
It resumes from the cut that the entry holds, restores its book from the
snapshot, and reads `-in` from the position the cut names.  It appends its
events to `-out` under the tag `-replica`, and checkpoints its book to `-snap`
every `-ckpt_every` requests.  Each order is stamped with the sequencing time of
the record that carried it.  So every run over one order log writes the same
events at the same positions, and two copies with different `-replica` tags can
append to one `-out`.

In this mode samp_meng publishes three metrics: `n_in`, the requests read;
`n_trade`, the fills; and `n_resting`, the orders on the book.

On a local X2 ([README](/txt/x2sdk/guides/local.md#starting-a-local-x2)), create the
three streams and start the matcher, as root in `x2cli`, then write requests to
the order log and read the tape.  The first run finds no cut entry and starts
at the beginning of the log.  In the Docker image a userproc needs a seccomp
profile that allows it ([README](/txt/x2sdk/guides/local.md#userprocs-in-docker)).
[samp_exch](/txt/x2sdk/samples/samp_exch.md) runs a pair of matchers on every
partition.

```bash
x2cli -r <<EOF
path /ex -create -t:dir
path /ex/order /ex/tape /ex/state -create
userproc meng -create -t:native-api -maxrestart:3 -cmd:'samp_meng -in:/ex/order -out:/ex/tape -cut:/cut/meng -snap:/ex/state -ckpt_every:1000'
EOF
x2write -r -payload:x2msg /ex/order <<EOF
ams.SampMengNewSymbolReqMsg symbol:A
ams.SampMengNewUserReqMsg user:1
ams.SampMengNewOrderReqMsg user:1 symbol:A price:10.0 qty:100 ioc:false
EOF
x2read -r /ex/tape@0..eof -format:ssim -q
```

### Examples
<a href="#examples"></a>

Create a symbol and two users, rest a buy order, then sell into it:

```bash
printf '%s\n' \
  'ams.SampMengNewSymbolReqMsg symbol:A' \
  'ams.SampMengNewUserReqMsg user:1' \
  'ams.SampMengNewUserReqMsg user:2' \
  'ams.SampMengNewOrderReqMsg user:1 symbol:A price:10.0 qty:100 ioc:false' \
  'ams.SampMengNewOrderReqMsg user:2 symbol:A price:9.5 qty:-40 ioc:false' \
  | samp_meng
```

The sell order fills 40 of the resting 100 at the resting price of 10:

```
ams.SampMengNewSymbolMsg  symbol:A
ams.SampMengNewUserMsg  user:1
ams.SampMengNewUserMsg  user:2
ams.SampMengNewOrderMsg  time:2026-09-26T13:10:09.230415719  price:10  order:1  symbol:A  qty:100  buy:Y
ams.SampMengOrderTradeMsg  order:1  symbol:A  buy:Y  qty:40  price:10  left:60
```

### Caveats
<a href="#caveats"></a>

- A fill names the resting order only.  The new order that caused it gets no
  trade event, and it gets an `ams.SampMengNewOrderMsg` only when part of it
  rests.
- A pipe carries no sequencing time, so the pipe filter stamps orders with the
  wall clock.  Two runs over the same requests print different `time` values.
- A symbol is at most eight characters.

### Options
<a href="#options"></a>
#### -in -- Order log to match; required with -cut
<a href="#-in"></a>

The stream of requests to read, with `-cut`.  The pipe filter ignores it.

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

With `-cut`, how the client reaches its gateway, which x2sup sets for a
userproc.  Without `-cut`, the AMS identity of the filter.  Empty, the filter
reads stdin and writes stdout as text.  With
`id:<proc_id>,prefix:<prefix>,in:<in_grp>,out:<out_grp>` it opens two shared
memory segments that already exist, reads binary requests from the first, and
writes events to the second ([lib_ams](/txt/lib/lib_ams/README.md)).

A bare token is the proc id.  The value may also carry the keys `nick`, `gw`
and `shadow`.

#### -out -- Stream matcher output is appended to
<a href="#-out"></a>

The stream that samp_meng appends its events to, with `-cut`.

#### -cut -- Cut entry to stand on; naming one makes this matcher checkpoint and resume
<a href="#-cut"></a>

The cut entry to resume from.  Naming one makes samp_meng an X2 reader
([The two modes](#the-two-modes)).

#### -snap -- Stream this matcher writes its snapshot to
<a href="#-snap"></a>

The stream that each checkpoint of the book goes to, with `-cut`.  A
checkpoint holds the next order id, the symbols, the users and every resting
order.

#### -ckpt_every -- Take a checkpoint every N input positions; 0 = only at a snapshot request
<a href="#-ckpt_every"></a>

The number of requests between two checkpoints, with `-cut`.  At 0, samp_meng
never checkpoints, so a restart reads the order log from the start.

#### -replica -- Append replica tag: distinct tags let two matchers co-append one tape
<a href="#-replica"></a>

The tag that samp_meng appends its events under, `A` by default.  Two copies of
the matcher with different tags append the same events to one `-out` stream.

#### -acklevel -- Acklevel the order log is read at; 0 = the cluster's promise
<a href="#-acklevel"></a>

The number of nodes that must hold a request before samp_meng reads it, with
`-cut`.  At 0 it reads at the acklevel that the cluster promises.  A level below
the promise reads ahead of replication and takes no checkpoint of its own, so it
runs beside a twin at the promise that takes them
([data-safety.md](/txt/x2/data-safety.md#reading-ahead-of-replication-inside-a-partition)).
