## samp_cdc - Sample change-data reader: Postgres orders in, per-customer totals out as a change stream
<a href="#samp_cdc"></a>

samp_cdc reads the change stream that `x2cdc` writes from a shop database, and
writes the total that each customer has ordered as a change stream of its own.
The source table, `-table`, holds orders: a key, then a `customer` and an
`amount`.  The output carries one table, `public.custtotal`, with one row per
customer: the customer, the sum of its orders' amounts, and their count.

A source transaction reaches the output whole, when its `x2.CdcSrcpos` row
arrives.  Its changed customers come out as one output transaction: each
customer's row, then a srcpos row that ends it.  A customer's first row is an
insert and every later one a replace.  An order whose customer changes moves its
amount from one customer's row to the other's.  Rows of other tables, and schema
rows, write nothing.

The output is in the format `x2cdc` writes.  A Postgres database applies it with
a stock `CREATE SUBSCRIPTION`
([protocols.md](/txt/x2/protocols.md#postgres-logical-replication)).  On
`/public/imdb`, the default, each row is also a key that RESP reads:
`redis-cli GET public.custtotal:<customer>`.

Run it as a native-api userproc with a cut entry.  The output depends only on the
change stream, so a restart resumes from the last checkpoint and writes the same
records at the same positions.  A checkpoint can fall inside a source
transaction, since the snapshot holds the rows that transaction has delivered so
far.

samp_cdc writes its output by position, so no other writer may share it.  The
`acl` line denies write on the output to every principal but root, and the
userproc runs as root.  samp_geo writes `/public/imdb` by default too, so a
cluster runs one of the two there, and the other takes a different `-out`:

```bash
x2cdc 'pg:host=db1 user=cdc dbname=shop' x2:/cdc/shop -r &
x2cli -r <<EOF
path /public/shop -create -t:dir
path /public/shop/snap -create
acl /public/imdb -addperm:all:-w
userproc shop -t:native-api -create -cmd:'samp_cdc -ckpt_every:1000'
EOF
```

### Syntax
<a href="#syntax"></a>
```usage
samp_cdc: Sample change-data reader: Postgres orders in, per-customer totals out as a change stream
Usage: samp_cdc [options]
    OPTION       TYPE    DFLT                 COMMENT
    -in          string  "/cdc/shop"          Change stream x2cdc writes from the shop database
    -out         string  "/public/imdb"       Output: a keyed change stream of the totals
    -proc        string  ""                   How this process attaches: <proc_id>, or a key:value list
    -cut         string  "/cut/shop"          Cut entry this reader stands on; its cut is what a restart resumes from
    -snap        string  "/public/shop/snap"  Stream this reader writes its snapshot to
    -table       string  "public.orders"      Source table whose rows are orders: a key, then customer and amount
    -ckpt_every  int     0                    Take a checkpoint every N records read, time markers included; 0 = never
    -verbose     flag                         Verbosity level (0..255); alias -v; cumulative
    -debug       flag                         Debug level (0..255); alias -d; cumulative
    -trace       string  ""                   Trace expression: log categories to enable, as category[:filter],...
    -help                                     Print help and exit; alias -h
    -version                                  Print version and exit
    -signature                                Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -in -- Change stream x2cdc writes from the shop database
<a href="#-in"></a>

#### -out -- Output: a keyed change stream of the totals
<a href="#-out"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a comma-separated list of key:value tokens, in which a bare token
is the proc id.  The keys are `id`, `prefix`, `in`, `out`, `nick`, `gw` and
`shadow`.  x2sup sets the option when it runs samp_cdc as a native-api
userproc.

#### -cut -- Cut entry this reader stands on; its cut is what a restart resumes from
<a href="#-cut"></a>

#### -snap -- Stream this reader writes its snapshot to
<a href="#-snap"></a>

#### -table -- Source table whose rows are orders: a key, then customer and amount
<a href="#-table"></a>

#### -ckpt_every -- Take a checkpoint every N records read, time markers included; 0 = never
<a href="#-ckpt_every"></a>
