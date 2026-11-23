## x2cdc - X2 - Change data capture: a Postgres log into an x2 stream


### Syntax
<a href="#syntax"></a>
```usage
x2cdc: X2 - Change data capture: a Postgres log into an x2 stream
Usage: x2cdc [-src:]<string> [-dst:]<string> [options]
    OPTION           TYPE    DFLT     COMMENT
    -in              string  "data"   Input directory or filename, - for stdin
    [src]            string           Source: pg:<libpq conninfo>
    [dst]            string           Destination: x2:<path>
    -slot            string  "x2cdc"  Logical replication slot on the source, created when missing
    -publication     string  "x2cdc"  Source publication naming the tables captured
    -acklevel        int     1        Confirm a transaction to the source once this many nodes hold it
    -gw              string  ""       X2 gateway address(es), comma-separated (empty: every gateway node)
    -tlsconf         string  ""       TLS configuration to use
    -conn_timeout    double  10.0     Connect timeout, sec (0 - system-defined)
    -conn_backoff    double  10.0     Least time between two dials of one gateway, sec (0-immediate)
    -conn_max_retry  int     6        Passes over the gateway set per outage; 0 tries each gateway once, then exits
    -token           string  ""       Present this token outright, instead of finding one for -user
    -user            string  ""       Authenticate as this principal, using a stored token
    -r                                Authenticate as root; shorthand for -user:root
    -q                                Quiet mode (don't print 'connected', 'disconnected' etc)
    -verbose         flag             Verbosity level (0..255); alias -v; cumulative
    -debug           flag             Debug level (0..255); alias -d; cumulative
    -trace           string  ""       Trace expression: log categories to enable, as category[:filter],...
    -help                             Print help and exit; alias -h
    -version                          Print version and exit
    -signature                        Show signatures and exit; alias -sig
```

### Overview
<a href="#overview"></a>

x2cdc copies the committed changes of a Postgres database into one x2 stream,
in the order the database committed them, and keeps copying while the database
runs.  It reads the database's log over logical replication, as a Postgres
subscriber would, so the tables it captures are the ones a publication names.

```bash
x2cdc 'pg:host=db1 user=cdc dbname=shop' x2:/cdc/shop -r
```

The source is `pg:` followed by a libpq connection string.  The destination is
the stream, created with its parent directories when it does not exist.

### Preparing the source
<a href="#preparing-the-source"></a>

The database needs `wal_level=logical`, a user allowed to replicate, and a
publication naming the captured tables:

```sql
create publication x2cdc for table orders, accounts;
```

x2cdc creates its replication slot, `-slot`, when the slot is missing.  A new
slot starts at the database's current position, so the stream carries the
changes committed from then on and holds no copy of the rows already there.

Postgres keeps its log for a slot until the slot's reader confirms it.  x2cdc
confirms a transaction once it reads the transaction back from the stream at
`-acklevel`, so the database keeps a transaction's log until x2 holds it on that
many nodes.  While x2cdc is down the log grows, and `max_slot_wal_keep_size` on
the database bounds how far.

### What the stream holds
<a href="#what-the-stream-holds"></a>

Every message is an `x2.SsimMsg`, and an `x2.SsimMsg` is keyed by its first
attribute.  A row of a source table is a tuple headed by the table's
schema-qualified name, with the replica identity's columns first, so the first
attribute is the key; a null column is left out.

```
x2.SsimMsg  verb:insert   data:"public.t  id:1  v:one"
x2.SsimMsg  verb:replace  data:'public.t  id:1  v:"a b"'
x2.SsimMsg  verb:del      data:"public.t  id:1"
```

A replica identity of two or more columns heads the row with one more attribute.
Its name is the key columns' names joined by a slash, and its value holds the key
columns as ssim attributes, so each row keeps a key of its own.  x2cdc refuses a
table with a column already carrying that name.  It also refuses a table whose
replica identity names no column, a table with no primary key or one set to
`REPLICA IDENTITY NOTHING`, since nothing would identify its rows; give it a
primary key or set `REPLICA IDENTITY FULL`.

```
x2.SsimMsg  verb:insert   data:'public.u  a/b:"a:1  b:2"  a:1  b:2  v:y'
```

An insert is `insert`, an update is `replace` carrying the whole row, and a
delete is `del` naming the key.  An update that changes the key is a `del` of
the old key followed by an `insert` of the new row.

A table's columns reach the stream as schema rows before its first change, and
again whenever they change: one `x2.CdcTable` row, then one `x2.CdcColumn` row
per column with its type oid, its key flag and its rank.

Each transaction ends with an `x2.CdcSrcpos` row naming the slot, the log
position just past the commit, the transaction id and the commit time.  A reader
applies the rows before a srcpos row once its position is past the one the
previous srcpos row states.  Two srcpos rows stating the same position mean the
rows between them are a transaction a crashed run left half written, and a
reader drops them.

The gateway serves such a stream to a Postgres subscriber, which applies it to
another database with a stock `CREATE SUBSCRIPTION`
([protocols.md](/txt/x2/protocols.md#postgres-logical-replication)).

### Restarting
<a href="#restarting"></a>

x2cdc keeps no local state.  A restarted run reads its stream back from the
start, takes the newest srcpos row and the schema from it, and starts
replication at that position.  The database then sends every transaction past
it, so a transaction committed while x2cdc was down lands once.

A run whose gateway connection drops exits non-zero, since publishes on the lost
connection may not have landed, and the next run resumes from the stream.  Run
x2cdc as a userproc so that x2sup restarts it.

### Limits
<a href="#limits"></a>

- A table whose rows hold TOAST values must have `REPLICA IDENTITY FULL`.  An
  update of such a row otherwise leaves the unchanged values out, a `replace`
  cannot carry the whole row, and x2cdc exits with `x2cdc.fail`.
- Every published table needs a replica identity: a primary key, or
  `REPLICA IDENTITY FULL`.  x2cdc exits with `x2cdc.fail` at the first change of a
  table with none.
- `TRUNCATE` is reported as `x2cdc.truncate` and does not reach the stream.
- A row larger than the cluster's payload allowance cannot be published.
- A restart reads the whole stream back, so it takes time in proportion to the
  stream's length.

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -src -- Source: pg:<libpq conninfo>
<a href="#-src"></a>

#### -dst -- Destination: x2:<path>
<a href="#-dst"></a>

#### -slot -- Logical replication slot on the source, created when missing
<a href="#-slot"></a>

#### -publication -- Source publication naming the tables captured
<a href="#-publication"></a>

#### -acklevel -- Confirm a transaction to the source once this many nodes hold it
<a href="#-acklevel"></a>

#### -gw -- X2 gateway address(es), comma-separated (empty: every gateway node)
<a href="#-gw"></a>

#### -tlsconf -- TLS configuration to use
<a href="#-tlsconf"></a>

#### -conn_timeout -- Connect timeout, sec (0 - system-defined)
<a href="#-conn_timeout"></a>

#### -conn_backoff -- Least time between two dials of one gateway, sec (0-immediate)
<a href="#-conn_backoff"></a>

#### -conn_max_retry -- Passes over the gateway set per outage; 0 tries each gateway once, then exits
<a href="#-conn_max_retry"></a>

#### -token -- Present this token outright, instead of finding one for -user
<a href="#-token"></a>

#### -user -- Authenticate as this principal, using a stored token
<a href="#-user"></a>

#### -r -- Authenticate as root; shorthand for -user:root
<a href="#-r"></a>

#### -q -- Quiet mode (don't print 'connected', 'disconnected' etc)
<a href="#-q"></a>
