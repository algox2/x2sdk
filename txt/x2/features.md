## X2 features
<a href="#x2-features"></a>
A feature is a capability that a user can name, ask for and check without
knowing the command behind it.  An operation is a feature that the user
performs, such as moving a partition's appender to another node.  A guarantee
is a feature that the user relies on, such as a settled message surviving the
loss of a node.

A command option is an interface to a feature.  `part -update -prefer:home`
reaches the feature "move a partition's appender at runtime", and most features
have several interfaces: an x2cli command, a REST endpoint, a Kafka API or a
JetStream API.  The first two sections list the interfaces: the protocols, with
the stock tools tested against each, and the client languages.  Each section
after them lists one domain's features, with the interface in parentheses, and
links the documents that describe them.
[x2cmd](/txt/protocol/x2cmd/README.md) documents every command, and
[protocols.md](/txt/x2/protocols.md) states what each protocol supports.

### Protocols
<a href="#protocols"></a>
[protocols.md](/txt/x2/protocols.md), [nats-compat.md](/txt/x2/nats-compat.md)

Every gateway of a topology serves the protocols that the topology's `gwproto`
enables, and by default that is all of them.  Every protocol reads and writes
the same streams.  A record that a Kafka producer writes reads back over NATS, MQTT
or the native protocol.  Each item below names the stock tools that the tests
run against a gateway.

- Kafka: produce and fetch, multi-partition topics, topic auto-creation, the idempotent producer, acks 0, 1 and -1, ListOffsets by time, LogAppendTime and CreateTime (the default), SASL PLAIN and SCRAM; any gateway serves any topic.  Tested with kcat, ClickHouse's Kafka engine and Apache Kafka's `kafka-console-producer`, `kafka-console-consumer`, `kafka-topics` and `kafka-consumer-groups`.
- Kafka consumer groups under the classic protocol and KIP-848, with each group's progress kept as a cut.  Tested with kcat groups and `kafka-consumer-groups`.
- Core NATS: publish and subscribe, `*` and `>` wildcards, headers, request and reply across gateways, queue groups; the gateway answers each refusal with nats-server's error text.  Tested with the `nats` CLI (`nats pub`, `nats sub`, `nats req`).
- JetStream streams with limits, interest or workqueue retention; purge, sealed, deny_purge, mirror and sources.  Tested with `nats stream add`.
- JetStream consumers: durable and ephemeral, pull and push, the ack verbs, backoff, pause, queue push.
- JetStream publish: Nats-Msg-Id dedup, expected-sequence checks, TTL, rollup and atomic batch; STREAM.MSG.GET and DIRECT.GET.  Tested with `nats bench js pub` and `nats bench js consume`.
- The NATS KV store and Object Store on JetStream.
- MQTT 3.1.1 and 5: QoS 0, 1 and 2, wildcards, v5 user properties, TLS and mTLS.  Tested with `mosquitto_pub` and `mosquitto_sub`.
- Redis RESP: GET, SET and DEL on the user's keyed stream (`user -kvstream`), else `/public/imdb`, PUBLISH and SUBSCRIBE, TLS and mTLS.  Tested with `redis-cli`.
- Postgres logical replication to a stock subscriber, which follows a stream with `CREATE SUBSCRIPTION`.  Tested with `psql` and a stock Postgres server.
- Change data capture from Postgres into a stream (`x2cdc`).  Tested with `psql` writing to a stock Postgres server.
- The native protocol, which carries every feature on this page; the SDKs below speak it.
- A REST API under `/api/v1`, Prometheus metrics at `/metrics`, and WebSocket as a transport for the other protocols, NATS over `wss` among them.

### Client languages
<a href="#client-languages"></a>
[x2sdk/README.md](/txt/x2sdk/README.md#languages), [userland tools](/txt/x2sdk/README.md#userland-tools), [x2ui.md](/txt/x2/x2ui.md)

Each language's client is an x2cli library, which holds the protocol logic and
does no IO, and an event loop that runs it.  Every language gets the message
types generated from one schema, so every language reads and writes the same
records.  A conformance comptest runs each client beside the C++ client on one
cluster and checks that both print the same events.

- Every language (C++, TypeScript, Go, Python, Rust and Java): connect with a token, fail over along a gateway list, reconnect and reopen every stream and read, read a range and follow a stream's end, and publish on a lane.
- C++ (`lib_x2cli`) is the full client, and every tool and sample uses it.  It adds named-user and root login, TLS, gateway policy (first, random, lb, home), append publish with exactly-once resubmission, key and key-range reads, checkpoints with cut, snapshot and resume, keyed state in RocksDB, a shadow run against stored output, userprocs over shared memory, metric publish, payload schemas with Avro, and cluster commands.
- Python has two clients.  `pyx2` loads the C++ client into CPython 3.10 or later, so it has the C++ features except key reads, RocksDB state, shadow runs, metrics and cluster commands.  `py/x2` is pure Python over TCP, on its own loop or on asyncio, and installs from one wheel.
- TypeScript has two clients.  `ts/lib_x2cli` connects over WebSocket, `wss` or TCP, runs key-range reads and cluster commands, and drives x2ui and `ts/x2cli`; it also runs in the browser.  `napix2`, the package `@algox2/x2`, loads the C++ client into Node 14.8 or later: lane and append publish with acks, reads and follows, checkpoints with cut, snapshot and resume, gateway policy, cluster commands, the metric subscription, and userprocs over shared memory.
- Go (`go/x2`) and Rust (`rs/x2`) also run as userprocs over shared memory and read through the gateway there.  Rust's loop runs blocking or on tokio.
- Java (`java/x2`) has the common features.
- The x2ui web interface.
- The command-line tools x2cli, x2read, x2write, x2sync, x2cdc, x2s3, x2bench and x2lat.

### Namespace and streams
<a href="#namespace-and-streams"></a>
[path.md](/txt/x2/path.md), [checkpoint.md](/txt/x2/checkpoint.md)

- A hierarchical namespace of directories and streams (`path -create`, `path -del`, `ls`, `cd`, `-p`).
- A soft link to a path (`path -create -t:link -linkto:<path>`).
- A link to one message (`-linkto:<path>@<seq>`).
- A link to a pattern, which names a group of streams.
- A cut: a saved set of stream positions under `/cut` (`cut`).
- A directory of N partition streams, which a Kafka topic uses as its partitions (`path -create -npart`).
- A comment on any entry, shown by `ls` (`path -comment`).
- A keyed stream, whose records are indexed by key (`path -create -keyed`), or every stream below a directory (`index <dir>:kv -create`), with key expiry (`x2.KeyedMsg.expires`, Redis `SET EX`).
- Time markers on an idle stream, or on every stream under a directory (`path -update -markerms`).
- A stream keeps its stream id across restarts.
- A listing of streams with their members, lag and parent partition (`stream`).

### Publish and read
<a href="#publish-and-read"></a>
[x2read](/txt/exe/x2read/README.md), [x2 protocol](/txt/protocol/x2/README.md)

- A client publishes to any stream through any gateway.
- A client reads any range by its address, `<stream>@<seq>`.
- A read past eof waits for new messages, which makes it a subscription.
- A pattern read covers many streams (`x2read 'xyz-%@0..eof'`).
- A merged total order across streams, the same for every reader (`x2read -inorder`).
- An acklevel on each read: the number of nodes that must hold a message before its delivery (`-acklevel`).
- A subscription to record headers alone (`-hdronly`).
- Record headers carried across Kafka, NATS and MQTT in one canonical form.
- Two timestamps per record: the producer's event time and the cluster's sequencing time.
- Automatic packing of messages into records (`topo -autobatch`), and frags for a large record (`topo -fragbytes`).
- Gateway flow control for a slow subscriber.
- Reader backpressure on publishers within a lag band, and reader priority (`userproc -backpressure -prio`).
- A watch on a path for eof, member, row or metric changes (`x2read -watch`).

### Exactly-once and writers
<a href="#exactly-once-and-writers"></a>
[idempotency.md](/txt/x2/idempotency.md), [gw.md](/txt/x2/gw.md#standby-append-a-writer-that-takes-over)

- Open modes for a writer: lane for many writers, append for one producer that numbers its records, held and standby (`x2write -mode:lane|append|held|standby`).
- An append replica tag: a writer with the same tag preempts the previous one, and writers with distinct tags append side by side (`x2write -replica:A|B|C`).
- Hot-hot replicas: two replicas append one stream, and the stream stores each record once.
- Held append: one writer holds the stream, and every other open is refused until the hold ends (`-mode:held`, `stream -unhold`).
- Warm standby: a standby open waits behind the holder and returns when the holder closes, its session ends or its gateway goes offline.  The standby then appends from the eof the holder left, and the cluster refuses every later write of the old holder (`-mode:standby`).
- Sequenced publish under the eof rule.
- A key window that removes duplicates for a client that names no position.
- Dedup that holds when a partition moves to another node.

### Partitions and placement
<a href="#partitions-and-placement"></a>
[part](/txt/protocol/x2cmd/part.md)

- User streams interleaved into partitions; a stream picks its partition at creation, balanced across a set (`path -create -parent`).
- Create a partition on a chosen node or on the node homing the fewest (`part -create -home`).
- Move a partition's appender at runtime (`part -update -prefer:<node>|lb|home -target`).
- Add a committer to a partition, or the one the partition's placement ranks first: on a node, then in a zone, holding no copy, then storing the fewest bytes (`part -addcmt:<proc>|any`).
- Remove a committer for good, also while it is dead (`part -delcmt`).
- Show each serving copy of a partition and its lag (`part -showcopy`).
- A hint that moves a client to another gateway past a publish rate gap (`topo -gwmoverate`).

### Replication and durability
<a href="#replication-and-durability"></a>
[data-safety.md](/txt/x2/data-safety.md)

- Replication across nodes before a reader at a higher acklevel sees a message.
- A message is settled once the nodes that the cluster requires hold it, and a settled message survives the loss of a node.
- One address for a message, whether the cluster serves it from memory or from disk.

### Retention and storage
<a href="#retention-and-storage"></a>
[checkpoint.md](/txt/x2/checkpoint.md), [storage](/txt/protocol/x2cmd/storage.md), [x2s3](/txt/exe/x2s3/README.md)

- Retention per partition by size and by age (`part -update -retmb -retsec`), with a cluster default (`topo -update -retmb -retsec`).
- A cut holds retention below its positions (`part -hold`, `cut`), and root breaks a held append (`stream -unhold`).
- A cap on the disk that a lagging node may hold beyond the retention budget (`topo -cmtfloormb`).
- A storage volume set online, drained to readonly or released offline (`storage -update -state`).
- Export to S3 (`x2s3`), and reads of the S3 archive (`x2s3read`).

### Indexes and key-value
<a href="#indexes-and-key-value"></a>
[index.md](/txt/x2/index.md), [kvstream.md](/txt/x2/kvstream.md)

- Three built-in index types: dense, sparse and multires (`index -create -indextype`).
- Index keys taken from message fields (`index -field:<ctype>/<field>`).
- An index over the first N bytes of each key (`index -keylen`).
- The history of every key, readable at `<path>[<key>]@<range>` (`index -history`).
- Keys at scale: ten thousand streams, each with a hundred thousand keys that keep their history, so every key reads back as a stream of its own.
- Defragmentation of an index (`index -defrag`).
- Counters for key queries (`cmt -kvstat`).
- A key-value stream read as a snapshot followed by its updates.

### Metrics and time series
<a href="#metrics-and-time-series"></a>
[index.md](/txt/x2/index.md#a-multires-index), [alarm.md](/txt/x2/alarm.md)

- A metric time series stored at several resolutions, each built from the one below (`index -indextype:multires -period -nbar`).
- Retention per resolution for any span: a day of 30-second bars beside a year of 8-hour bars, and `-max_age:0` keeps every block.
- Bars that keep the min, max, end value, sum and change count, so a coarse bar keeps the peaks of the bars under it.
- A windowed read of one metric at any resolution (`x2read '<path>:30s[<metric>]@-4..'`).
- The cluster's own metric history in `/sys/metric`, keyed `<node>/<metric>`, with a flush on read (the topology's `metrichist:Y`, `x2read -flush`).
- A live subscription to metrics from every node (`x2read -watch:metric -rate -boost`).
- Prometheus exposition at `/metrics` (`prometheus`).
- Limits: the input is `x2.MetricBlockMsg` blocks of one-second bars, and a resolution keeps the settings it was declared with.

### Cluster membership and lifecycle
<a href="#cluster-membership-and-lifecycle"></a>
[node](/txt/protocol/x2cmd/node.md), [proc](/txt/protocol/x2cmd/proc.md), [runlevel](/txt/protocol/x2cmd/runlevel.md)

- Admit a node at runtime (`node -create -rows -commit`), or clone a node onto a host (`node -clone`).
- Take a node out of service: online, stopping or offline (`node -update -state`).  An admitted node stays in the topology.
- A node's voter mark (`node -update -voter`).
- Cluster runlevels: shutdown, readonly, singleuser, multiuser and service (`runlevel -update -target`).
- Start, stop and kill a process (`proc`); a module's death takes its node down.
- Live changes to the topology's tunables: heartbeats, delays, caps, retention and Kafka timers (`topo -update`).
- Every decision lands on `/sys/cmd`, the log of every cluster event, which a client reads like any stream.
- The cluster's identity: its fsid, nickname and build signatures (`cluster`).
- Start, stop, clean start and status of a whole environment (`x2ctl`).

### Users, authentication and access control
<a href="#users-authentication-and-access-control"></a>
[security.md](/txt/x2/security.md), [auth.md](/txt/x2/auth.md), [acl.md](/txt/x2/acl.md)

- Create and update a user, with its home directory (`user -create -update -homedir`), and its RESP keyed stream (`-kvstream`).
- Enable and disable a user at runtime (`user -update -enable:Y|N`).
- Caps per user on streams, open streams, sessions, userprocs and shm (`user -maxstream -maxopen -maxsession -maxuserproc -maxshmmb`).
- Roles and role membership (`role -create`, `user -addrole -delrole`).
- A password hashed at the terminal; the cluster stores the hash (`passwd`).
- SCRAM-SHA-256 and SCRAM-SHA-512 credentials (`user -update -scram`), and one per token, so a Kafka client logs in with a token id and secret.
- Bearer tokens: mint, list and revoke (`token`).
- Anonymous access as the `anon` principal.
- Path ACLs for read, write and create, inherited down the tree, with an owner and a sticky bit (`acl -addperm -delperm -owner -sticky`).
- The effective access of a user on a path, by principal (`acl -eval -user`).
- Caps per cluster on users, open streams and connections per gateway (`topo -maxuser -maxopen -maxconn`).
- TLS on every protocol port, mTLS, and a unix socket listener.

### Userprocs
<a href="#userprocs"></a>
[userproc.md](/txt/x2/userproc.md), [confinement.md](/txt/x2/confinement.md), [checkpoint.md](/txt/x2/checkpoint.md), [data-safety.md](/txt/x2/data-safety.md#reading-ahead-of-replication-inside-a-partition)

- Run a program for a user and keep it running, with restarts, a memory limit, an input and an output stream, and a choice of bridge (`userproc -create -cmd -in -out -maxrestart -memlimitmb -t`).
- Speculative execution for any deterministic userproc, with no loss of data: the program reads its input below the cluster's acklevel, and a twin at the promised acklevel appends the same records under a second replica tag.  A failover cancels the output together with the input it came from, and the output stream continues without a gap.
- One child per position of a cut, with hot-hot or hot-warm twins, placed on its input's home node (`userproc -cut -ha -lb:home`).
- A checkpoint of a userproc, and a resume from it.
- Confinement of a userproc, including a podman jail the user brings (`userproc -confine`, `user -confine`).

### Schemas
<a href="#schemas"></a>
[msgschema.md](/txt/x2/msgschema.md)

- Payload schemas on `/sys/schema`, Avro records, and a read of one field of each message (`msgschema`, `x2read -schema -field`).

### Operations and observability
<a href="#operations-and-observability"></a>
[alarm.md](/txt/x2/alarm.md), [x2cmd](/txt/protocol/x2cmd/README.md)

- Alarms, metrics, rates and backlogs per processing stage, trace categories, and views of connections and sessions (`alarm`, `metric`, `perf`, `trace`, `conn`, `session`).
- Fault injection at IO call sites (`fault`).
