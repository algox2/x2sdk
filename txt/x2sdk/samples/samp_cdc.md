## samp_cdc: Postgres in, Postgres out
<a href="#samp_cdc-postgres-in-postgres-out"></a>
A shop keeps its orders in Postgres.  The finance team wants a table of what each
customer has ordered, kept current in a reporting database, and the web site
wants to read a customer's total by key.  The usual pipeline is a Debezium
connector into Kafka, a stream job with its own state store, and a sink connector
into the reporting database.  Each piece keeps its own offsets.

In samp_cdc the cluster is the log, the state store and the replication source.
`x2cdc` copies the orders table's changes into a stream.  One reader, samp_cdc,
turns them into per-customer totals and writes those as a change stream that the
reporting database subscribes to.  The reader is about 250 lines of C++.  The
options are in the [tool reference](/txt/exe/samp_cdc/README.md).

### Running it
<a href="#running-it"></a>
You need a Postgres database with `wal_level=logical` and an orders table in a
publication.  The image has `psql` but no server.  One way to get one is to run
Postgres in a second container that shares the SDK container's network.  Run
this on the host, with the SDK container's name or id from `docker ps`:

```bash
docker run -d --name x2pg --network container:<sdk container> \
  -e POSTGRES_HOST_AUTH_METHOD=trust postgres:16 -c wal_level=logical
```

On a Linux host without the image, use `-p 5432:5432` in place of `--network`.
Then `export PGHOST=127.0.0.1 PGUSER=postgres` where you run the commands below,
so that `psql` and `x2cdc` find the database.

Start a local X2 ([README](/txt/x2sdk/guides/local.md#starting-a-local-x2)), then run
the commands below.  `<respport>` is the gateway's RESP port: `x2cfg
-gw:resp-0` prints it as host:port, and `gwport` in `x2cli` lists every port.
In the Docker image the userproc needs a seccomp profile that allows it
([README](/txt/x2sdk/guides/local.md#userprocs-in-docker)).

```bash
psql -c 'create table orders(id int primary key, customer text, amount int8)'
psql -c 'create publication x2cdc for table orders'
x2cdc 'pg:dbname=postgres' x2:/cdc/shop -r &
x2cli -r <<EOF
path /public/shop -create -t:dir
path /public/shop/snap -create
acl /public/imdb -addperm:all:-w
userproc shop -t:native-api -create -cmd:'samp_cdc -ckpt_every:1000'
EOF
psql -c "insert into orders values (1, 'alice', 30), (2, 'bob', 50)"
redis-cli -p <respport> GET public.custtotal:alice
```

### x2cdc puts the database's log on a stream
<a href="#x2cdc-puts-the-database-s-log-on-a-stream"></a>
x2cdc reads the database's log over logical replication, as a Postgres
subscriber would, and writes every committed change to `/cdc/shop` in commit
order ([x2cdc](/txt/exe/x2cdc/README.md)).  A changed row is an `x2.SsimMsg`
whose verb is `insert`, `replace` or `del`.  Each source transaction ends with an
`x2.CdcSrcpos` row naming its log position and commit time.  x2cdc keeps no state
of its own: the stream is its record of how far it got.

### The reader holds a transaction's rows until it ends
<a href="#the-reader-holds-a-transaction-s-rows-until-it-ends"></a>
samp_cdc is a native-api userproc built like [samp_agg](/txt/x2sdk/samples/samp_agg.md).
Its input hook holds each row of the orders table, and acts when a srcpos row
ends the transaction:

```c++
inline-command: src_ed -where:name:samp_cdc.CkptInputCb -text
// h_ckpt_input hook: read one record MSG of the change stream.  A row of the orders table is
// held until a srcpos row ends its transaction.  Schema rows, rows of other tables and
// non-row records write nothing.
//
// A checkpoint every ckpt_every records is counted by the checkpoint library's input
// position, so it falls at the same record in every run, even inside a transaction.
static void CkptInputCb(samp_cdc::FDb &db, ams::MsgHeader &msg) {
    x2::SsimMsg *row = x2::SsimMsg_Castdown(msg);
    algo::strptr data = row ? x2::data_Getary(*row) : algo::strptr();
    x2::CdcSrcpos srcpos;
    u64 pos = lib_x2cli::_db.c_ckpt->c_cur->resume.value;
    if (row && StartsWithQ(data, "x2.CdcSrcpos ") && x2::CdcSrcpos_ReadStrptrMaybe(srcpos, data)) {
        EndTxn(srcpos, pos - 1);
    } else if (row && algo::Pathcomp(data, " LL") == db.cmdline.table) {
        samp_cdc::FPending &pending = samp_cdc::pending_Alloc();
        pending.verb = row->verb;
        pending.data = data;
        vrfy_(samp_cdc::pending_XrefMaybe(pending));
    }
    u32 every = db.cmdline.ckpt_every;
    if (every > 0 && pos % every == 0) {
        lib_x2cli::CkptNow();
    }
}
```

Applying a transaction at its end keeps the output from ever showing half of
one.

A crashed x2cdc can leave half a transaction on the stream.  The run that
replaces it writes the last srcpos again, so two srcpos rows state one log
position, and the rows between them are dropped:

```c++
inline-command: src_ed -where:name:samp_cdc.EndTxn -text
// End the source transaction that SRCPOS closes, at input position POS.  A srcpos past the
// last one applies the held rows in order and writes what they changed.  A srcpos at or
// below it closes a transaction a crashed x2cdc left half written, and its rows are dropped.
static void EndTxn(x2::CdcSrcpos &srcpos, u64 pos) {
    bool apply = srcpos.lsn > samp_cdc::_db.progress.lsn;
    while (samp_cdc::FPending *row = samp_cdc::zd_pending_First()) {
        if (apply) {
            ApplyRow(row->verb, row->data);
        }
        samp_cdc::pending_Delete(*row);
    }
    if (apply) {
        samp_cdc::_db.progress.lsn = srcpos.lsn;
    }
    if (!samp_cdc::zd_dirty_EmptyQ()) {
        EmitTxn(pos, srcpos.time);
    }
}
```

### The state is the orders, and the totals are computed
<a href="#the-state-is-the-orders-and-the-totals-are-computed"></a>
The reader keeps every order, filed under its customer through an `Upptr` and a
list, both declared in the schema.  A row replaces the order it names, and both
the old customer and the new one are touched:

```c++
inline-command: src_ed -where:name:samp_cdc.ApplyRow -text
// Apply one row of the orders table, DATA with VERB.  The row's first attribute is its key;
// an insert and a replace carry the customer and amount, and a del the key alone.  The
// order's old and new customers are both touched, since an update may move an order.  A row
// whose amount is not an integer is reported and changes nothing.
static void ApplyRow(x2::SsimVerb verb, algo::strptr data) {
    algo::Tuple tuple;
    algo::Tuple_ReadStrptrMaybe(tuple, data);
    algo::Attr *key = attrs_Find(tuple, 0);
    bool del = verb == x2_SsimVerb_del;
    samp_cdc::Order row;
    bool ok = key != NULL;
    if (ok && !del) {
        ok = i64_ReadStrptrMaybe(row.amount, algo::attr_GetString(tuple, "amount"));
    }
    samp_cdc::FOrder *old = ok ? samp_cdc::ind_order_Find(key->value) : NULL;
    if (!ok) {
        prerr("samp_cdc.badrow" << Keyval("data", data) << Keyval("comment", "no key, or an amount that is not an integer"));
    }
    if (old) {
        TouchCustomer(old->customer);
        samp_cdc::order_Delete(*old);
    }
    if (ok && !del) {
        row.id = key->value;
        row.customer = algo::attr_GetString(tuple, "customer");
        samp_cdc::zd_dirty_Insert(*AddOrder(row).p_customer);
    }
}
```

A total and a count are computed from a customer's orders when its row is
written.  So an update that moves an order to another customer changes both rows,
and no running sum can drift from the orders it summarizes.

### A checkpoint can fall inside a transaction
<a href="#a-checkpoint-can-fall-inside-a-transaction"></a>
samp_cdc checkpoints every `-ckpt_every` input records, and the supervisor asks
for one when it stops the userproc.  Either can land between a transaction's
first row and its srcpos row.  Say a transaction inserts 200K orders for bob,
and the checkpoint lands halfway through them.  The cut records an input
position past the first 100K rows.  If the snapshot held only the orders, a
restart would apply the second half at the srcpos row, and bob's total would be
wrong for good.

So the snapshot holds the reader's whole state, and the held rows are part of
it.  It writes them after the orders, in stream order:

```c++
inline-command: src_ed -where:name:samp_cdc.SnapCb -text
// h_ckpt_snap hook: write the progress, every customer, every customer's orders, then the
// held rows of the transaction being read, in stream order.
static void SnapCb(samp_cdc::FDb &, lib_x2cli::FCkptstream &) {
    PublishSnapText(tempstr() << samp_cdc::_db.progress);
    ind_beg(samp_cdc::_db_customer_curs, customer, samp_cdc::_db) {
        samp_cdc::Customer row;
        customer_CopyOut(customer, row);
        PublishSnapText(tempstr() << row);
    }ind_end;
    ind_beg(samp_cdc::_db_customer_curs, customer, samp_cdc::_db) {
        ind_beg(samp_cdc::customer_zd_order_curs, order, customer) {
            samp_cdc::Order row;
            order_CopyOut(order, row);
            PublishSnapText(tempstr() << row);
        }ind_end;
    }ind_end;
    ind_beg(samp_cdc::_db_zd_pending_curs, pending, samp_cdc::_db) {
        samp_cdc::Pending held;
        pending_CopyOut(pending, held);
        PublishSnapText(tempstr() << held);
    }ind_end;
    prlog("samp_cdc.ckpt" << Keyval("ncustomer", samp_cdc::customer_N()) << Keyval("npending", samp_cdc::zd_pending_N()));
}
```

A restart restores the held rows, reads the rest of the transaction after them,
and applies all of it at the srcpos row, as a run that never stopped does.

### One output serves Postgres and Redis
<a href="#one-output-serves-postgres-and-redis"></a>
The output rows are in the format x2cdc writes, so a second Postgres applies them
with a stock `CREATE SUBSCRIPTION`
([protocols.md](/txt/x2/protocols.md#postgres-logical-replication)).  The
cluster keys each row by its table and its first attribute, so on
`/public/imdb`, which carries a keyed index, `GET public.custtotal:alice` answers
with alice's row ([kvstream.md](/txt/x2/kvstream.md)).
[samp_fleet](/txt/x2sdk/samples/samp_fleet.md) writes its output the same way.

samp_cdc writes `/public/imdb` by position.  A Redis `SET` from some other
client would take the position that samp_cdc's next row needs, and the gateway
would then drop that row as a duplicate.  `acl /public/imdb -addperm:all:-w`
denies write to every principal but root, and samp_cdc runs as root.  A `SET`
answers `NOPERM` ([acl.md](/txt/x2/acl.md)).

```c++
inline-command: src_ed -where:name:samp_cdc.EmitTxn -text
// Write the row of every customer the source transaction touched, then a srcpos row that
// ends the output transaction.  POS is the source srcpos row's input position and TIME its
// commit time.
//
// A customer's first row is an insert and every later one a replace, since a Postgres
// subscriber applies a replace as an UPDATE and skips it for a row it does not hold.  The
// output srcpos states POS plus one, so the log position rises with every source
// transaction and repeats across a restart.
static void EmitTxn(u64 pos, algo::UnTime time) {
    EmitSchema();
    while (samp_cdc::FCustomer *customer = samp_cdc::zd_dirty_First()) {
        i64 total = 0;
        ind_beg(samp_cdc::customer_zd_order_curs, order, *customer) {
            total += order.amount;
        }ind_end;
        tempstr data;
        data << "public.custtotal"
             << Keyval("customer", customer->customer)
             << Keyval("total", total)
             << Keyval("norder", samp_cdc::zd_order_N(*customer));
        EmitRow(x2::SsimVerb(customer->emitted ? x2_SsimVerb_replace : x2_SsimVerb_insert), data);
        customer->emitted = true;
        samp_cdc::zd_dirty_RemoveFirst();
    }
    x2::CdcSrcpos srcpos;
    srcpos.srcpos = "samp_cdc";
    srcpos.lsn = pos + 1;
    srcpos.xid = u32(pos);
    srcpos.time = time;
    EmitRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << srcpos);
}
```

A customer's first row is an insert, because a subscriber applies a replace as an
UPDATE and skips it for a row it does not hold.  The output srcpos states the
input position of the source srcpos plus one, and the source commit time.  So a
restart from a checkpoint writes every record at the position it took the first
time, and the subscriber never applies a transaction twice.

### The X2 features it uses
<a href="#the-x2-features-it-uses"></a>
| feature                               | in samp_cdc                        | read about it in |
| ------------------------------------- | ---------------------------------- | ---------------- |
| change data capture from Postgres     | `x2cdc` into `/cdc/shop`           | [x2cdc](/txt/exe/x2cdc/README.md) |
| native-api userproc with a checkpoint | `samp_cdc`                         | [checkpoint.md](/txt/x2/checkpoint.md) |
| Postgres logical replication          | the output in x2cdc's format       | [protocols.md](/txt/x2/protocols.md#postgres-logical-replication) |
| keyed index read by RESP `GET`        | `/public/imdb`                     | [kvstream.md](/txt/x2/kvstream.md) |
| output at positions it counts         | `CkptEmit`                         | [idempotency.md](/txt/x2/idempotency.md) |
| ACL on a stream                       | `acl /public/imdb -addperm:all:-w` | [acl.md](/txt/x2/acl.md) |

### Making it yours
<a href="#making-it-yours"></a>
- Read another table.  `-table` names it, and `ApplyRow` reads its columns.
  Every row's first attribute is its key, as x2cdc writes it.
- Compute something else.  The state is the source rows, so any function of them
  can be written at the end of a transaction.
- Join two tables.  Publish both, file each table's rows under the shared key,
  and mark the joined key touched when either side changes.
- Read the source changes from Kafka.  Link `/cdc/shop` under `/topic`, and a
  Kafka client reads it as a topic ([protocols.md](/txt/x2/protocols.md#kafka)).
