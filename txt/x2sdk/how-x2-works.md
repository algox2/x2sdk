## How X2 works
<a href="#how-x2-works"></a>

These pages explain what X2 does for a client: how a record gets its place, how
a reader saves its own, what the platform guarantees, and what it asks of you
when a part of it fails.  Read [How X2 thinks](/txt/x2/how-x2-thinks.md) first.
It covers the ideas on one page.  Each page below goes deeper into one of
them.

### The model
<a href="#the-model"></a>

- [How X2 thinks](/txt/x2/how-x2-thinks.md): streams, paths and the cluster's
  own streams, on one page.
- [Architecture](/txt/x2/architecture.md): the parts of a cluster, a write from
  publish to reader, and what a client sees when a node fails.
- [Paths](/txt/x2/path.md): the one tree that names every stream, directory and
  link.
- [The gateway](/txt/x2/gw.md): how a client opens a stream and publishes.
- [Supported protocols](/txt/x2/protocols.md): what Kafka, MQTT, NATS, RESP,
  HTTP and Postgres clients can do against a gateway.
- [Payload message types and schemas](/txt/x2/msgschema.md): typed records and
  how a reader decodes them.
- [Indexes](/txt/x2/index.md) and
  [reading a key-value stream](/txt/x2/kvstream.md): read records by key.
- [Features](/txt/x2/features.md): the capabilities a user can name, with the
  command or protocol that reaches each one.

### Delivery and state
<a href="#delivery-and-state"></a>

- [Idempotency and exactly-once delivery](/txt/x2/idempotency.md).
- [Cut and checkpoint](/txt/x2/checkpoint.md): how a reader saves its place and
  its state.
- [Userprocs](/txt/x2/userproc.md): commands the cluster runs for you on its
  nodes.
- [Userproc confinement](/txt/x2/confinement.md): what a userproc can reach.
- [RocksDB state](/txt/x2/rocksdb-state.md): keep a reader's keyed state in a
  local RocksDB.

### Failure and security
<a href="#failure-and-security"></a>

- [Data safety](/txt/x2/data-safety.md): when X2 can lose data.
- [Alarms](/txt/x2/alarm.md) and [alarm codes](/txt/x2/alarm-code.md): what the
  cluster reports about itself, and what to check for each condition.
- [Security](/txt/x2/security.md): who can act on a cluster and where each
  credential is kept.
- [Authentication](/txt/x2/auth.md): how a client becomes a user.
- [Access control](/txt/x2/acl.md): what each user may do on each path.
- [Securing a cluster](/txt/x2sdk/guides/security.md): the steps that fence a
  cluster's directories and streams per user and role.

### Clients and this repository
<a href="#clients-and-this-repository"></a>

- [How X2 clients are built](/txt/x2sdk/README.md#apps-on-x2): the two parts
  of every client.
- [The client protocol](/txt/protocol/x2/README.md): every message a client and
  a gateway exchange.
- [The AGENTS.md of this repository](/txt/x2sdk/AGENTS.md): where each client
  lives and how to build it.
