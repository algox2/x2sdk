## RocksDB state for a native userproc
<a href="#rocksdb-state-for-a-native-userproc"></a>
A checkpointing userproc keeps its state in memory unless it opts in to
RocksDB.  To opt in, the program links `lib_rocksdb`, declares keyed tables,
and opens the store with `CkptOpen`.  The tables then live in a local RocksDB,
on disk, so they can exceed memory.  Each checkpoint copies the store into the
program's state stream, and a restart restores it from there
([checkpoint.md](/txt/x2/checkpoint.md)).

You get two kinds of table:

- A value table holds one value per key.
- A map table holds entries per key.  Each entry has a map key and a value.

### A keyed stream, or RocksDB
<a href="#a-keyed-stream-or-rocksdb"></a>
X2 supports keyed state fully without RocksDB.  Declare a keyed index on a
stream, and write each key's value to it as a keyed message.  The cluster
indexes every record by its key, and the newest record of a key is the key's
value.  A program reads a key back with a key read, and a restarted program
reads the stream's key range, so it has no checkpoint to build or restore
([kvstream.md](/txt/x2/kvstream.md)).  The cluster's own configuration is kept
this way, on `/sys/cmd`.

`lib_rocksdb` is for sharding.  Say the fraud scorer below follows ten million
cards, and eight copies of it each read the transactions of one eighth of the
cards.  Each copy derives its shard of the state from its input, and keeps the
shard in a RocksDB on its own node.  It reads and writes the shard at the speed
of the local disk, and the cluster sees only the copy's checkpoints.  A ninth
copy adds a ninth shard and a ninth disk, so the state scales linearly with the
number of copies.

### A worked example
<a href="#a-worked-example"></a>
A fraud scorer reads card transactions from `/public/txn` and writes one score
per transaction to `/public/score`.  For each card it keeps an aggregate (count,
total amount, last time seen) in a value table, `agg`.  It keeps the card's
transactions in a map table, `txns`.  A transaction's score looks at
both: an amount far above the card's mean, or a burst of transactions in a few
seconds, scores high.

Create the input, the output, and the state stream, then run the program as a
native-api userproc:

```bash
path /public/txn -create
path /public/score -create
path /userproc/fraud/state -create -p
userproc fraud -t:native-api -maxrestart:3 -create \
    -cmd:'fraudscore -in:/public/txn -out:/public/score -cut:/cut/fraud -snap:/userproc/fraud/state -ckpt_every:1000'
```

`-cut` names the cut entry each restart resumes from, and the first checkpoint
creates it.  `-snap` is the stream the snapshots go to, and it is this process's
alone: the gateway refuses a second process that names it.  `-ckpt_every` has the
program take a checkpoint every 1000 inputs, and an `x2.SnapReqMsg` written into
its input asks for one at that input.  `-maxrestart` re-forks the program after a crash
([userproc.md](/txt/x2/userproc.md)).  The live store is a directory on the
node named after the state stream, here `temp/rocksdb/userproc/fraud/state`.

### The API
<a href="#the-api"></a>
`lib_rocksdb` has no list, reducing or aggregating state.  To keep a list, the
program puts each element in a map table, with `EncodeMapkeyU64` of a number
as its map key.  To reduce, the program calls `Get`, combines the old value
with the new input, and calls `Put`.

| call                                      | description |
| ----------------------------------------- | ----------- |
| `CkptOpen(dir, cache_mb)`                 | open the store empty and put it into checkpoints |
| `Open(dir, cache_mb)`                     | open the store and keep its data, with no checkpoint |
| `Close()`                                 | close the store, or delete it when `dispose` is set |
| `TableAdd(name, kind)`                    | declare a table of a kind, and return it |
| `Get(table, key, val)`                    | read a key's value; false when it has none |
| `Put(table, key, val)`                    | set a key's value |
| `Del(table, key)`                         | delete a key's value, or all its map entries |
| `MapPut(table, key, mapkey, val)`         | set the value of a map entry |
| `MapGet(table, key, mapkey, val)`         | read a map entry; false when it does not exist |
| `MapDel(table, key, mapkey)`              | delete a map entry |
| `Map_curs(table, key, dir, lower, limit)` | walk a key's map entries up or down |
| `EncodeMapkeyU64(val)`                    | make a map key from a number |

- `CkptOpen`: call it after `lib_x2cli::CkptInit`.  It opens the store empty,
  because a checkpoint holds the state.  It sets the snapshot and restore hooks,
  so the program sets only its input hook.  `dir` defaults to
  `temp/rocksdb/<state>`, the state stream's path without its leading `/`, so
  `/s/a/b` gives `temp/rocksdb/s/a/b`.  `cache_mb` sizes the block cache, 64 MB
  by default.  The program's exit deletes the store and its directory.  Keep
  all of the program's state in tables: a value held only in memory is lost at
  a restart.
- `Open`: use it in a program that takes no checkpoint and keeps its store on
  disk across runs.  `Close`, or the program's exit, closes the store.  When the
  program sets `lib_rocksdb::_db.dispose`, the store is deleted instead.
- `TableAdd`: call it once per table, before the first input.  `kind` is
  `lib_rocksdb_Kind_value` or `lib_rocksdb_Kind_map`.  The name finds the
  table's data, so the order of the calls does not matter.
- Value calls: `Get`, `Put` and `Del` act on the one value of a key.
- `Del`: it works on a table of any kind.  On a map table it deletes all
  entries of the key in one range delete, so its cost does not grow with the
  number of entries.
- Map calls: a map key is any bytes.  The entries of a key sort in byte order
  of their map keys.  `MapPut` replaces the value of an entry that exists.
- `Map_curs`: `dir` is `lib_rocksdb_Dir_up`, which starts at the smallest map
  key, or `lib_rocksdb_Dir_down`, which starts at the largest.  The cursor
  reads no entry below `lower`.  `limit` is the most entries the cursor gives,
  and 0 is no limit.  A walk down with `limit` N reads the N largest map
  keys.  The cursor sees the map as it was at the start, so the program can
  write to the map during the walk.
- `EncodeMapkeyU64`: it writes the number as eight big-endian bytes, so the map
  keys sort as the numbers do.  To keep entries in input order, use the
  partition position of the input message,
  `lib_x2cli::_db.c_ckpt->part_seq.value`.  It is unique only inside one
  partition, so for inputs from several partitions, or two entries per input,
  make the map keys yourself.

### A sketch of the program
<a href="#a-sketch-of-the-program"></a>
```c++
// h_ckpt_input hook: score one transaction, then add it to the card's state.
// Take a checkpoint after every ckpt_every inputs.
static void TxnCb(fraudscore::FDb &db, ams::MsgHeader &msg) {
    ams::FraudTxn *txn = ams::FraudTxn_Castdown(msg);
    if (txn) {
        algo::strptr card = CardKey(*txn);
        ams::FraudAgg agg;
        if (lib_rocksdb::Get(*db.agg, card, db.val)) {
            agg = *(ams::FraudAgg*)db.val.ary_elems;
        }
        fraudscore::Score score;
        ScoreAgg(score, agg, *txn);
        // the card's newest 20 transactions, newest first
        ind_beg(lib_rocksdb::Map_curs, entry, *db.txns, card, lib_rocksdb_Dir_down, "", 20) {
            ScoreRecent(score, *txn, *(ams::FraudTxn*)entry.val.elems);
        }ind_end;
        EmitScore(*txn, score);
        AggAdd(agg, *txn);
        lib_rocksdb::Put(*db.agg, card, algo::memptr((u8*)&agg, ssizeof(agg)));
        u64 pos = lib_x2cli::_db.c_ckpt->part_seq.value;
        lib_rocksdb::MapPut(*db.txns, card, lib_rocksdb::EncodeMapkeyU64(pos), lib_ams::MsgBytes(msg));
    }
    db.n_in++;
    u32 every = db.cmdline.ckpt_every;
    if (every > 0 && db.n_in % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// h_auth_ok hook: resume from the cut, which restores the store first.
static void AuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Declare the streams and the tables, open the store, and run as a
// checkpointing reader.
void fraudscore::Main() {
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "fraudscore";
    lib_x2cli::CkptInit(_db.cmdline.cut, _db.cmdline.snap);
    _db.c_out = &lib_x2cli::CkptAddOutput(_db.cmdline.out);
    lib_x2cli::CkptAddInput(_db.cmdline.in);
    _db.agg = &lib_rocksdb::TableAdd("agg", lib_rocksdb_Kind_value);
    _db.txns = &lib_rocksdb::TableAdd("txns", lib_rocksdb_Kind_map);
    lib_rocksdb::CkptOpen();
    lib_x2cli::h_ckpt_input_Set2(_db, TxnCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(_db.cmdline.proc);
    fraudscore::MainLoop();
}
```

`ams::FraudTxn` and `ams::FraudAgg` are the program's own messages.
`fraudscore::Score` is the program's own struct.  `EmitScore` builds the score
message and calls `lib_x2cli::CkptEmit` on `_db.c_out`.  The `txns` map keeps
every transaction of a card.  To keep only the newest ones, the program deletes
old entries with `MapDel`.  `ctxledger` does this for its `-lastn` option.
`samp_state` is a complete program with a value table and a map table.  Start
from it.

### Checkpoint and restore
<a href="#checkpoint-and-restore"></a>
A checkpoint copies the whole store between two input records, and `lib_x2cli`
records the cut, which names this snapshot and the input position it accounts
for.  The copy's RocksDB files then go out on the state stream while the program
reads input.  The take stops input for milliseconds to a second.  The upload
runs at up to `snap_mbps` of `lib_x2cli::_db.c_ckpt`, 100 MB/s by default, so a
20 GB store uploads in about 200 s.  `samp_state` takes the rate as
`-snap_mbps`.

A restarted program opens an empty store, and its resume restores the snapshot
the cut names before the first input record, even on the node that wrote it.  A
crash or a stop during an upload leaves that snapshot unfinished, and the
restart restores the last finished one.  The restore checks each table's kind against the snapshot's,
and refuses a mismatch.  It takes about as long as the gateway needs to send the
snapshot: under a second for a 1.6 GB store on one host.

### Running twins
<a href="#running-twins"></a>
Twins are two copies of one program that read the same input, co-append one
output under distinct replica tags and share one cut entry.  Give each twin a
state stream of its own:

```bash
path /userproc/fraud-a/state -create
path /userproc/fraud-b/state -create
userproc fraud-a -t:native-api -maxrestart:3 -create \
    -cmd:'fraudscore ... -cut:/cut/fraud -snap:/userproc/fraud-a/state -replica:A'
userproc fraud-b -t:native-api -maxrestart:3 -create \
    -cmd:'fraudscore ... -cut:/cut/fraud -snap:/userproc/fraud-b/state -replica:B'
```

The program sets `lib_x2cli::_db.c_ckpt->replica` from its `-replica`, as
`samp_state` does.  The cut names the state stream of the twin that took the
last checkpoint.  A twin that restarts restores from that stream, whichever
twin wrote it, and goes on writing its own.  A twin that names the other's
state stream is refused and exits with `lib_x2cli.ckpt_stream_held`.

### Caveats
<a href="#caveats"></a>
- A checkpoint asked for during an upload is skipped, so set a checkpoint
  interval longer than the upload.
- During an upload the disk keeps the files that the store compacted away
  after the take, up to twice the store's size.
- The state stream's partition needs a budget of about two stores: the cut's
  snapshot and the upload.  Retention frees older snapshots once the cut moves.
  A snapshot over the budget stays, and the partition raises `ret_hold`.
- The store locks its directory, so two programs never share one, and opening
  it empty removes only the store's own subdirectory.  A shadow of
  a reader declares the reader's state stream, so on the reader's node it needs
  a `dir` of its own.  `samp_state` takes one as `-statedir`.
- A table added since the snapshot starts empty.  A table dropped from the
  declaration stays in the store, unread, and declaring it again brings its
  data back.
- To change the layout of a table's values, give the table a new name and start
  a new run with a new `-cut`.  The new table starts empty, and the run reads
  the input from the beginning to fill it.
- A key is at most 255 bytes.
