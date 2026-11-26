## samp_exch: an exchange with a redundant matcher
<a href="#samp_exch-an-exchange-with-a-redundant-matcher"></a>
An exchange takes orders from many users, matches them into trades, and
publishes every trade on a tape.  It owes all users one order of arrival.  The
tape must keep moving when a matcher dies, although the book dies with the
matcher.  The usual remedy is a standby that rebuilds the book from the order
log while the tape waits.

samp_exch builds that exchange from X2 parts.  Its own source is about 400 lines
of C++, to which the matcher adds about 350.  The exchange takes `-npart`
partitions, and each owns some of the symbols.  The cluster puts the users'
orders for a partition's symbols into that partition's log, in one order.  Two matchers read
each log and write the same tape.  The cluster keeps one copy of each record, so
when one matcher dies the other is already writing.  One templated userproc runs
every matcher, and one cut holds the progress of all of them.  The options are in the tool references of
[samp_exch](/txt/exe/samp_exch/README.md) and
[samp_meng](/txt/exe/samp_meng/README.md), the matcher.

### Running it
<a href="#running-it"></a>
`-start` brings up its own cluster.  Its matchers are userprocs, which in the
Docker image need a seccomp profile that allows them
([README](/txt/x2sdk/guides/local.md#userprocs-in-docker)).  Enter two orders that
cross, and read the trade:

```bash
samp_exch -start
samp_exch -addorder:1,SYM0,100@10.0
samp_exch -addorder:2,SYM0,-100@10.0
x2read -r /public/exch/trade/0@0..eof -format:ssim -q -gw:first
samp_exch -stop
```

### -start reserves the order and tape partitions
<a href="#-start-reserves-the-order-and-tape-partitions"></a>
`Start` launches `x2sup -temp` with the topology options `npart` and
`isolpart`.  With the default `-npart:1` they are `npart:4,isolpart:2|3`: four
partitions, with partitions 2 and 3 kept out of automatic stream placement.
Nothing lands on a reserved partition except a stream that names it
([idempotency.md](/txt/x2/idempotency.md#isolating-a-partition-for-fan-in)).
Order partition K is partition 2+K and holds the order entry for its symbols.
The partition after the last of them holds every tape.

The rest of `-start` is two scripts of `x2cli` verbs.  The first creates the
streams:

```c++
inline-command: src_ed -where:name:samp_exch.StreamScript -text
// The script that creates the exchange's streams, for each order partition K:
//
//   /public/exch/in/<K>/u<u> - order entry, nusers streams embedded in the
//                              partition, which sequences them into one order
//   /public/exch/order/<K>   - a link to the partition, the matcher's input
//   /public/exch/tape/<K>    - the partition's trade tape, on the tape partition
//   /public/exch/trade/<K>   - its trades only
//   /public/exch/refdata/<K> - its symbol and user definitions
//
// and once for the exchange:
//
//   /cut/exch               - the cut over every order link, from their start
//   /public/exch/procevent  - the lifecycle of every process the exchange runs
//
// Order entry fans in because the partition gives many writers one sequence, and a
// partition's two matchers must see one sequence to compute the same tape.  Nothing else is
// written to an order partition, since a matcher reads the whole partition and its own
// snapshot or tape would come back as input.  The template's state streams land on the
// partitions automatic placement deals, which leaves the order partitions out.
static tempstr StreamScript() {
    tempstr ret;
    ret << "path /public/exch/order /public/exch/tape /public/exch/trade /public/exch/refdata -create -t:dir -p\n";
    for (u32 k = 0; k < u32_Max(samp_exch::_db.cmdline.npart, 1u); k++) {
        ret << "path /public/exch/in/" << k << " -create -t:dir -p\n";
        ret << "path /public/exch/order/" << k << " -create -linkto:/sys/txn/part-" << OrderPart(k) << "\n";
        ret << "path /public/exch/tape/" << k << " -create -parent:/sys/txn/part-" << TapePart() << "\n";
        ret << "path /public/exch/trade/" << k << " /public/exch/refdata/" << k << " -create\n";
        for (u32 u = 0; u < samp_exch::_db.cmdline.nusers; u++) {
            ret << "path /public/exch/in/" << k << "/u" << u << " -create -parent:/sys/txn/part-" << OrderPart(k) << "\n";
        }
    }
    ret << "path /public/exch/procevent -create\n";
    ret << "path /cut/exch -create -linkto:/public/exch/order/%@eof\n";
    return ret;
}
```

### Order entry fans in through a partition
<a href="#order-entry-fans-in-through-a-partition"></a>
A symbol belongs to the order partition its name hashes to (`SymbolPart`).  Each
user bucket of a partition writes its own stream, `/public/exch/in/<K>/u<u>`,
created with `-parent:` naming the partition.  A client opens its stream
`append`, so after a reconnect it resumes from its own stream's end and needs no
state of its own.

A partition puts every stream embedded in it in one order.  So order partition K
holds every order for its symbols in one order of arrival.  Its matchers read `/public/exch/order/<K>`, a link to the partition.  What they see is
one log of every writer's orders.

The reference data enters the same way.  `Seed` writes each partition's symbols
and all eleven users to `/public/exch/in/<K>/u0`.  So a matcher that resumes from
the start of its log reads the symbols before the first order.

### The matcher reads the log with a checkpoint
<a href="#the-matcher-reads-the-log-with-a-checkpoint"></a>
Each matcher is a `samp_meng` run as a native-api userproc.  One create runs
every one of them: `meng` is a template over the cut `/cut/exch`, which names the
order links, and the cluster runs a pair of children on each
([userproc.md](/txt/x2/userproc.md#running-one-child-per-stream-of-a-cut)).  The
command line names no input, no cut and no snapshot, since the cluster tells each
child which partition is its own and where its book lives.  The `%` in the output
becomes the child's position, so the pair on partition K writes tape K:

```c++
inline-command: src_ed -where:name:samp_exch.MengVerb -text
// The verb creating the matchers: the template meng over /cut/exch, which runs a pair on each
// order partition of the cut, hot-hot or hot-warm as -ha says.  The cut names each
// partition, so the platform tells each child its partition and where its state lives.  The
// `%` in the output becomes the child's position in the cut, so the pair on partition K
// writes tape K.  Hot-hot twins append the same records under their own replica tags and
// positional dedup keeps one copy.  A hot-warm twin waits until the other's hold on the
// state stream ends, then takes over from the snapshot.  The mode must be native-api, since
// only a native client can be a member of a cut.  -lb:home starts twin A on the node that
// appends its partition.
static tempstr MengVerb() {
    tempstr exec;
    exec << "samp_meng"
         << " -out:/public/exch/tape/%"
         << " -ckpt_every:10";
    tempstr ret;
    ret << "userproc meng -create -t:native-api -session:exch -cut:/cut/exch -ha:" << samp_exch::_db.cmdline.ha << " -lb:home"
        << " -cmd:" << algo::strptr_ToSsim(exec) << "\n";
    return ret;
}
```

samp_meng is built like [samp_agg](/txt/x2sdk/samples/samp_agg.md).  Its state is the
book: the symbols, the users and every resting order.  It stamps each order with
the sequencing time of the record that carried it, read from the record, so it
never reads the wall clock.

### Two matchers write one tape
<a href="#two-matchers-write-one-tape"></a>
The tapes live on the tape partition, which holds no other stream.  `-ha:hothot` makes each pair: `meng-<K>-A` and
`meng-<K>-B` open `/public/exch/tape/<K>` `append`, each under its own replica
tag.  Each publishes the record it computed for output position
K with K as its sequence number.  The cluster keeps the first copy of each
position and drops the second
([idempotency.md](/txt/x2/idempotency.md#hot-hot-dedup-concurrent-appenders-on-one-stream)).

That makes three demands of the design:

- Both matchers must compute the same bytes for position K.  So a matcher is a
  function of its input alone, which is why it takes its clock from the record.
- Both must see one input order.  The fan-in partition gives them that.
- Each must be a full X2 client.  A shm bridge publishes with no sequence
  number, so two bridged matchers would write every record twice.

The template gives the twins different replica tags, since a second open under
one tag takes the stream over.  Twin A reads at acklevel 1, ahead of the
cluster's promise, and twin B at the promise.

The cluster keeps a copy by position and never compares contents.  So two
matchers that disagree leave a tape of the right length, and no record of the
disagreement.  The twins also share one state stream,
`/userproc/meng-<K>/state`, deduplicated the same way, so the books do not show
it either.  The pair's book is the snapshot on that stream:

```bash
x2read -r /userproc/meng-0/state@0..12 -format:ssim -hdr:0 -q
```

The `samp_exch.Hothot` comptest reads that snapshot, requires one copy of each
record on the tape, and a survivor that keeps trading after the other matcher is
killed.  The `userproc_app.outage` x2test (step mengkill) compares what two matchers emit, on matchers given
separate output streams for the purpose.  `samp_exch.Npart` runs four partitions
and stops and starts the template, and every book resumes from `/cut/exch`.
[idempotency.md](/txt/x2/idempotency.md#what-is-tested-and-by-which-test) sets
the hot-hot tests side by side.

### Two filters copy typed records off the tape
<a href="#two-filters-copy-typed-records-off-the-tape"></a>
`trade_filter<K>` and `refdata_filter<K>` are `samp_cat` userprocs.  Each reads
tape K and copies the records that its `-inc` pattern selects to a stream of its
own.  The pattern tests each record's printed text.  The filter copies the
record itself:

```c++
inline-command: src_ed -where:name:samp_exch.FilterVerb -text
// One verb creating filter NAME as a userproc under session exch, reading trade tape IN and
// copying the records INC selects to OUT.  samp_cat decides on a record's printed text and
// copies the record itself, so OUT carries typed messages.  The regx is bash-quoted because a
// userproc's command line goes through a shell.
static tempstr FilterVerb(strptr name, strptr in, strptr out, strptr inc) {
    tempstr exec;
    exec << "samp_cat -in:" << in << "@0.. -out:" << out
         << " -inc:" << algo::strptr_ToBash(inc);
    tempstr ret;
    ret << "userproc " << algo::strptr_ToSsimWord(name) << " -create -t:native-api -session:exch"
        << " -cmd:" << algo::strptr_ToSsim(exec) << "\n";
    return ret;
}
```

So `/public/exch/trade/<K>` carries the same typed `ams.SampMengOrderTradeMsg`
that the matcher wrote.  A consumer dispatches on the type.

### A named session and its notification stream
<a href="#a-named-session-and-its-notification-stream"></a>
The second script creates a named session, the matcher template and the filters
that ride it:

```c++
inline-command: src_ed -where:name:samp_exch.ProcScript -text
// The script that creates the exchange's session and the userprocs riding it: the matcher
// template and two filters per trade tape.  The order is forced: a spawn naming a missing
// session is refused, and a spawn copies the notification destination onto the proc's row, so
// a channel set after a spawn never reaches it.
static tempstr ProcScript() {
    tempstr ret;
    ret << "session exch -create\n";
    ret << "session exch -update -notifystream:/public/exch/procevent\n";
    ret << MengVerb();
    for (u32 k = 0; k < u32_Max(samp_exch::_db.cmdline.npart, 1u); k++) {
        tempstr tape;
        tape << "/public/exch/tape/" << k;
        ret << FilterVerb(tempstr() << "trade_filter" << k, tape, tempstr() << "/public/exch/trade/" << k, "ams.SampMengOrderTradeMsg");
        ret << FilterVerb(tempstr() << "refdata_filter" << k, tape, tempstr() << "/public/exch/refdata/" << k, "(ams.SampMengNewSymbolMsg|ams.SampMengNewUserMsg)");
    }
    return ret;
}
```

No connection owns a named session, so only an explicit end reaches it.
`samp_exch -stop` sends `session exch -del`.  The supervisor then kills every
process whose `-session` named it, on whatever node it runs
([userproc.md](/txt/x2/userproc.md#grouping-services-in-a-named-session)).

`-notifystream` makes every process of the session report its lifecycle to
`/public/exch/procevent`, as an `x2.ProcStateMsg`.  Watching the exchange then
takes read permission on one stream, and none on `/sys/cmd`
([userproc.md](/txt/x2/userproc.md#notifications)).  The session gets its stream
before any process is created, because a spawn copies the stream onto the
process's own row.

### One node or several
<a href="#one-node-or-several"></a>
The exchange takes its node count from the topology that `-env` names, `dev3`
by default, and `-env:dev1` starts the same exchange on one node with no other
change.  On three nodes the partitions spread over the nodes, and each partition's
order log, tape and matchers go with it.  `-lb:home` starts twin A on the node
that holds its order log's partition, and twin B on another node.  The exchange leaves one free partition per node, plus one for the
metric history, so every node has a partition for automatic placement
(`FreePartN`).  The `samp_exch.Multinode` comptest asserts that a cross still
produces one trade on two nodes.

### The X2 features it uses
<a href="#the-x2-features-it-uses"></a>
| feature                          | in samp_exch                   | read about it in |
| -------------------------------- | ------------------------------ | ---------------- |
| reserved partitions              | `isolpart:2\|3`                | [idempotency.md](/txt/x2/idempotency.md#isolating-a-partition-for-fan-in) |
| a stream on a named partition    | `path -create -parent:`        | [idempotency.md](/txt/x2/idempotency.md#a-stream-on-a-specific-partition) |
| fan-in of many writers           | `/public/exch/in/u<k>`         | [idempotency.md](/txt/x2/idempotency.md#isolating-a-partition-for-fan-in) |
| append open                      | the order entry and the tape   | [idempotency.md](/txt/x2/idempotency.md#append-open) |
| checkpoint with a book snapshot  | `/userproc/meng-<K>/state`     | [checkpoint.md](/txt/x2/checkpoint.md) |
| hot-hot pair on one output       | `meng-<K>-A`, `meng-<K>-B`     | [idempotency.md](/txt/x2/idempotency.md#the-hot-hot-producer-contract) |
| one userproc per stream of a cut | `userproc meng -cut:/cut/exch` | [userproc.md](/txt/x2/userproc.md#running-one-child-per-stream-of-a-cut) |
| typed copy of selected records   | `samp_cat -inc`                | [samp_cat](/txt/exe/samp_cat/README.md) |
| named session                    | `session exch`                 | [userproc.md](/txt/x2/userproc.md#grouping-services-in-a-named-session) |
| session notification stream      | `-notifystream`                | [userproc.md](/txt/x2/userproc.md#notifications) |
| one application on several nodes | `-env:dev2`                    | [samp_exch](/txt/exe/samp_exch/README.md) |

### Making it yours
<a href="#making-it-yours"></a>
- Match something else.  The book and its messages belong to samp_meng, and
  the exchange around it never looks inside them.
- Add partitions.  `-npart` sets how many, and each one gets its own log, tape
  and pair of matchers.
- Add order entry.  `-nusers` sets the number of fan-in streams per partition.
  A user's orders go to stream `u<user % nusers>` of the symbol's partition.
- Add a consumer.  Another `samp_cat` with its own `-inc` gives any record type
  a stream of its own.
- Keep the demands of the hot-hot pair in any process that you run twice: a clock
  taken from the record, one input order, and a native-api client.
