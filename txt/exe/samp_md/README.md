## samp_md - Sample market data: a matcher's book, a keyed stream per symbol
<a href="#samp_md"></a>
samp_md reads the tape that samp_meng writes and serves the book on it as market
data.  Each symbol has a keyed stream, and each resting order is one key of it,
so a reader takes one symbol's book with a snapshot read and then follows that
symbol's stream for its changes.
Like samp_meng it runs as a pipe filter or as a checkpointing X2 reader.

### Syntax
<a href="#syntax"></a>
```usage
samp_md: Sample market data: a matcher's book, keyed by order
Usage: samp_md [options]
    OPTION       TYPE    DFLT  COMMENT
    -in          string  ""    Matcher tape to read; required with -cut
    -proc        string  ""    How this process attaches: <proc_id>, or a key:value list
    -out         string  ""    Directory of the keyed streams, one per symbol, <out>/<symbol>
    -symbol      string  ""    Symbols to serve, comma-separated, in a fixed order
    -cut         string  ""    Cut entry to stand on; naming one makes this reader checkpoint and resume
    -snap        string  ""    Stream this reader writes its snapshot to
    -ckpt_every  int     0     Take a checkpoint every N input records; 0 = never
    -verbose     flag          Verbosity level (0..255); alias -v; cumulative
    -debug       flag          Debug level (0..255); alias -d; cumulative
    -trace       string  ""    Trace expression: log categories to enable, as category[:filter],...
    -help                      Print help and exit; alias -h
    -version                   Print version and exit
    -signature                 Show signatures and exit; alias -sig
```

### Description
<a href="#description"></a>

samp_md writes each symbol's book to a keyed stream of its own, `<out>/<symbol>`,
for every symbol that `-symbol` names.  It writes one `x2.KeyedMsg` per change
to the book.  Every value is the whole state of what its key names, so a reader
that sees a record twice draws the same book.

| Key         | Value                | Written when |
| ----------- | -------------------- | ------------ |
| `o/<order>` | `ams.SampMdOrderMsg` | an order rests, or a trade leaves part of it |
| `o/<order>` | delete               | the matcher cancels the order, or a fill empties it |
| `last`      | `ams.SampMdTradeMsg` | a trade fills a resting order |

- An order value carries its symbol, side, price and the quantity still
  resting.
- A trade value names the resting order it filled and that order's side.  The
  order that came in took the other side.

So `x2read '/public/exch/md/SYM0[]..'` prints the book of SYM0, and
`x2read /public/exch/md/SYM0@eof..` follows its changes and no other symbol's.

Each tape record names its symbol, and a trade states what it leaves of the
resting order, so samp_md maps each record to its market data and holds no
book.

### The two modes
<a href="#the-two-modes"></a>

Named no cut, samp_md is a pipe filter: it reads the tape as ssim on stdin and
prints each record on stdout, with the path of its stream as the attribute
`stream` at the end of the line.

```
grep '^samp_meng <- ' test/atf_comp/samp_meng.Smoke | sed 's/^samp_meng <- //' \
  | samp_meng | samp_md -out:/md -symbol:A,B
```

Named a cut, it runs as a native-api user process.  It reads the tape under the
cut and appends each record to its symbol's stream.  It checkpoints every
`-ckpt_every` records to `-snap`, and the snapshot holds the output positions
alone.  A restart resumes from the cut.  Each symbol's stream needs its keyed
index declared before samp_md writes to it:

```
echo 'path /public/exch/md -create -t:dir' | x2cli -r
echo 'path /public/exch/md/SYM0 /public/exch/md/SYM1 -create' | x2cli -r
echo 'index /public/exch/md/SYM0:kv -create' | x2cli -r
echo 'index /public/exch/md/SYM1:kv -create' | x2cli -r
echo "userproc md -create -t:native-api -cmd:'samp_md -in:/public/exch/orderout -out:/public/exch/md -symbol:SYM0,SYM1 -cut:/cut/md -snap:/public/exch/mdsnap -ckpt_every:1000'" | x2cli -r
```

### Caveats
<a href="#caveats"></a>

- samp_md drops a tape record of a symbol that `-symbol` leaves out.  A process
  declares its output streams when it starts, so a new symbol takes a restart
  with the longer list.
- Start a new symbol under a fresh cut, whose read starts at the tape's first
  record.  samp_md holds no book, so a restart under the old cut writes only
  the orders that reach the new symbol after the cut.  The orders that rested
  before it are missing from its stream.
- Keep the order of `-symbol` across restarts under one cut.  The cut pairs
  each output with its position by its place in the list.
- samp_md refuses to start with no symbol, as `samp_md.no_symbol`.

### Options
<a href="#options"></a>
#### -in -- Matcher tape to read; required with -cut
<a href="#-in"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

#### -out -- Directory of the keyed streams, one per symbol, <out>/<symbol>
<a href="#-out"></a>

#### -symbol -- Symbols to serve, comma-separated, in a fixed order
<a href="#-symbol"></a>

#### -cut -- Cut entry to stand on; naming one makes this reader checkpoint and resume
<a href="#-cut"></a>

#### -snap -- Stream this reader writes its snapshot to
<a href="#-snap"></a>

#### -ckpt_every -- Take a checkpoint every N input records; 0 = never
<a href="#-ckpt_every"></a>
