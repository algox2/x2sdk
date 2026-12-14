## Reading a key-value stream
<a href="#reading-a-key-value-stream"></a>
A stream whose records name their own key is a key-value store, and X2 keeps
every record of each key in a keyed index, the newest one as the key's value.
The index can be read back whole, which is what makes a snapshot possible: one
query for the live rows, with no checkpoint to build and none to restore.  This
page is how a client uses it -- the snapshot, the subscription, the prefix, who
may read what, the one wait a writer owes a reader, and the order a key read
carries.

The cluster's own configuration is such a stream.  Every table X2 holds is a
record on `/sys/cmd`, so everything below applies to `x2db.x2node`, `x2db.path`
and the rest exactly as it applies to a stream an operator creates.
[index.md](/txt/x2/index.md) covers the index itself and what it costs;
[acl.md](/txt/x2/acl.md) covers the permission model this page uses.

### Declaring one
<a href="#declaring-one"></a>
A keyed index is declared on an existing stream, with no payload type and no
field:

```
path /public/kv -create
index /public/kv:kv -create
```

Records written to `/public/kv` from then on are indexed by key: an update
makes the newer record the key's value, and a delete unbinds the key.  A
stream with no keyed index stores its keyed records unindexed, and the gateway
refuses a key read or a snapshot of it.

A directory takes the keyed index too, for every stream below it, those there
now and those created later, so the partitions of a Kafka topic or the sender
streams of an OTLP route are keyed with one command, and a key address on the
directory reads each stream in it:

```
index /public/orders:kv -create -history
x2read '/public/orders[o-17]@'
```

A key ends as a delete ends it once the `expires` of its `x2.KeyedMsg` passes,
as Redis `SET` with `EX` sets: a read answers it as absent, and the cleaner frees
it once its record has retired and its expiry has passed, where it keeps every
other live key's value (index.md).

### The snapshot
<a href="#the-snapshot"></a>
Read the stream's whole key range and you get the current value of every key,
once:

```bash
x2read '/public/kv[]..'
x2read '/sys/cmd[]..'        # every row of every table the cluster holds
```

Each served record is the stream's record whole, header included.  A deleted
key is absent.

The rows come in key order, which is the byte order of the keys, so `user/10`
comes before `user/9` and `a` comes before `a/b`.  A record that holds several
messages comes out once for each key it is still the newest record of, cut to
that key's message.  Bound the range to read part of it: `/public/kv[a]..[m]`
reads the keys from `a` up to but not including `m`, `/public/kv[a]..` reads
from `a` to the last key, and `/public/kv[orders:%]` reads every key that starts
with `orders:`.

The reader asks for the range a page of 256 keys at a time.  Each page covers
every write that the gateway has seen acknowledged.  [Ordering a key
read](#ordering-a-key-read) says what a key read guarantees.

A reader that follows the stream after its snapshot takes the stream's eof
first, reads the snapshot, then reads the stream from that position:

```bash
x2read -r -q -watch:eof '/public/kv@..eof'   # E0, the eof_level it reports
x2read '/public/kv[]..'                      # every key's current record
x2read '/public/kv@<E0>..eof'                # every change since E0
```

E0 is the report's `eof_level`, the position the stream is held at, and not its
`eof`, which is the position the cluster has appended.  The snapshot may lack a
record appended past `eof_level`; starting the tail at `eof_level` replays it,
while starting at `eof` would step over it and the reader would hold neither the
row nor its change.

Every change at or after E0 is in the tail.  Each page of the snapshot reflects
the stream at or after E0, so the snapshot may already show some of those
changes.  Replaying one lands on the same state, because a replace carries the
whole row and a delete names the key.

### Subscribing
<a href="#subscribing"></a>
`@..` after a key address follows it: the newest record of every key it names,
then each newer record as it lands, in one request.

```bash
x2read '/public/kv[orders:%]@..'       # every key under orders:, then each change
x2read '/public/kv[orders:17]@..'      # one key
x2read -r '/sys/cmd[x2db.x2node:%]@..' # the node table's rows, then each change
```

The gateway reads the store from a position on and moves the position past what
it read, so no change falls between the rows as they stand and the changes after
them.  A key that changes twice between two reads arrives once, with its later
value, and a delete arrives as the key's tombstone.  The follow is judged at the
key address it names, and each record at its own key.

The cluster's tables are rows of `/sys/cmd`, keyed `<ssimfile>:<pkey>`, and are
read the same way.  A prefix is any leading part of that key, so an address
selects one table, a family of tables, a directory's paths, or everything:

```bash
x2read -r '/sys/cmd[x2db.path:/public/%]'      # the paths under /public, once
x2read -r '/sys/cmd[x2db.x2node:%]@..'         # the nodes, then every change to them
```

### Who may read what
<a href="#who-may-read-what"></a>
A key address is an ACL target in its own right.  The walk that decides a path
continues past the stream through the rules on its key addresses, shortest
prefix first, so a rule on a longer prefix overrides the one above it for the
keys it covers.  The rules the cluster ships read:

| Address                    | Rule              | Effect |
| -------------------------- | ----------------- | ------ |
| `/sys/cmd`                 | `all -r`, `ui +r` | the log is root's, and `ui`, the principal of x2ui's sign-in link, reads it |
| `/sys/cmd[]`               | `all +r`          | every table is readable |
| `/sys/cmd[x2db.token:]`    | `all -r`          | except those carrying a proof of identity |
| `/sys/cmd[x2db.session:]`  | `all -r`, `ui +r` | and those saying who is signed in |
| `/sys/cmd[x2db.conn:]`     | `all -r`, `ui +r` | or where a client is connected from |
| `/sys/cmd[x2db.userpass:]` | `all -r`          | or carrying a password hash |
| `/sys/cmd[x2db.mcppage:]`  | `all -r`          | or holding the pages an AI client composed |

So an ordinary user subscribes to the node table or the path table, is refused
the token table, and cannot read `/sys/cmd` itself, which root and `ui` can.
Set a rule with the same verb that sets any other, naming the address:

```bash
echo "acl '/public/kv[orders:]' -addperm:alice:+r" | x2cli -r
echo "acl /public/kv -addperm:alice:-r"            | x2cli -r
```

Alice then looks up the keys under `orders:` and nothing else. A key she may
not read answers as a key that is not there answers, so the key space itself
does not leak. What a key grant never reaches is a range: a read of positions
and a read of a key range, the snapshot among them, both serve keys the caller
did not name, so the gateway judges both at the stream.

One rule is not stated as an address, because it is a relation between two
tables. A row of `x2db.path` or `x2db.pathlink` is the tree's own entry — its key
names a path — so it reaches only a principal who may see that path. Alice
subscribed to `/sys/cmd[x2db.path:/home/]` receives her own home and the streams created
in it, and nothing of anyone else's, in the snapshot and in the changes alike.

### Waiting for a write to be committed
<a href="#waiting-for-a-write-to-be-committed"></a>
A record is answerable by key once the cluster has committed it.  A key read
waits for that on its own; a reader of the stream's records that has just
written and wants to read back waits for it too, and a bounded eof watch is
where the cluster states it:

```bash
x2read -r -q -watch:eof -acklevel:1 '/public/kv@..eof'
report.x2read_eof  stream:/public/kv  acklevel:1  eof:5  eof_level:5  part_eof:91330  part_eof_level:91330
```

`eof` is what the cluster has appended and `eof_level` is how far the stream
is held on `-acklevel` distinct nodes, so the two meeting at the position the
writer reached is the commit. Both figures arrive with a short delay, so test
that `eof_level` has passed the position written rather than that the two are
equal, which the state before the write also satisfies.

The alternative is to read the records until the expected value appears, and it
is worse than it looks: it waits for the same event through its consequence, so
a read that is early and a read that is wrong both answer with nothing, and the
wrong one answers with nothing until the caller gives up.

### Ordering a key read
<a href="#ordering-a-key-read"></a>
A key read returns the value of every write that the serving gateway has seen
acknowledged, or a newer one.  A writer that waits for a write's ack and then
reads the same key through the same gateway therefore gets the new value or a
newer one.

Two reads are not ordered against each other.  A later read, through the same
gateway or another, can return an older value than an earlier one when no
write was acknowledged between them.  A read through a gateway that has not
seen a write's ack can return the value from before the write.

### Costs
<a href="#costs"></a>
A keyed index costs storage in proportion to the live key set, plus, when it is
declared `-history`, one history entry per keyed record in the retention window.
A key that expires leaves the live key set when retention retires its record.
[index.md](/txt/x2/index.md#costs) has the detail.
