## X2 Supported Protocols
<a href="#x2-supported-protocols"></a>
X2GW supports multiple client protocols. This document describes the supported features and limitations for each.

### Authentication
<a href="#authentication"></a>

How clients prove identity, by protocol. The gateway checks a username and password against `x2db.userpass`, a bearer token against `x2db.token`, and an OIDC issuer's JWT against the issuer's keys (`x2db.oidc`, the `oidc` command). The native protocol and HTTP present a bearer alone, a token or a JWT. NATS presents either: a CONNECT that carries `auth_token` is checked as a bearer, and one that carries `user` and `pass` as a password. Kafka presents a password or, over OAUTHBEARER, a bearer. MQTT, RESP and Postgres present a password, because their clients cannot present a bearer. The native protocol accepts the OAUTHBEARER mechanism alone.

`✓` = supported, `—` = not supported, `n/a` = not applicable to this protocol.

| Method                                            |            Kafka            |   NATS    |   MQTT    |     RESP     |       Postgres       |        X2 native        |           HTTP            |
| ------------------------------------------------- | :-------------------------: | :-------: | :-------: | :----------: | :------------------: | :---------------------: | :-----------------------: |
| Anonymous (no auth → `anon` principal)            |              ✓              |     ✓     |     ✓     |      ✓       |          —           |            ✓            |             ✓             |
| User + password (`x2db.userpass`, a `crypt` hash) |        ✓ SASL PLAIN         | ✓ CONNECT | ✓ CONNECT | ✓ HELLO/AUTH | ✓ cleartext password |            —            |             —             |
| Bearer token (`x2db.token`)                       |     ✓ SASL OAUTHBEARER      | ✓ CONNECT |     —     |      —       |          —           | ✓ UGAuthMsg OAUTHBEARER | ✓ `Authorization: Bearer` |
| TLS certificate (mTLS)                            | ✓ (over SASL_SSL, untested) |     ✓     |     ✓     |      ✓       |          —           |      ✓ (untested)       |             ✓             |
| SCRAM-SHA-256 / SHA-512 (`x2db.scramcred`)        |            ✓ (2)            |     —     |     —     |      —       |          —           |            —            |             —             |
| GSSAPI / Kerberos                                 |              —              |     —     |     —     |      —       |          —           |            —            |             —             |
| NKEY challenge                                    |             n/a             |     —     |    n/a    |     n/a      |         n/a          |           n/a           |            n/a            |
| JWT (signed, an OIDC issuer's, `x2db.oidc`)       |     ✓ SASL OAUTHBEARER      | ✓ CONNECT |     —     |      —       |          —           | ✓ UGAuthMsg OAUTHBEARER | ✓ `Authorization: Bearer` |
| Bcrypted token                                    |             n/a             |     —     |    n/a    |     n/a      |         n/a          |           n/a           |            n/a            |
| Extended auth (CONNECT/AUTH/CONNACK)              |             n/a             |    n/a    |     —     |     n/a      |         n/a          |           n/a           |            n/a            |

(2) SCRAM proves the password without sending it.  The gateway keeps no password to derive from, so the SCRAM keys are their own rows, `x2db.scramcred`, which the gateway derives from a token's secret when it mints the token (the token id is the username), and `x2cli passwd` computes on the client beside the `crypt` hash and the `user -update -scram` command publishes; the Kafka credential APIs (AlterUserScramCredentials, DescribeUserScramCredentials) stay unadvertised, since credentials are configured through x2 and not through a Kafka admin client.

**Failure policy:** any auth failure (bad mechanism / bad payload / bad credentials) drops the connection — no anonymous fallback, no retry on the same conn. Prevents brute-force.

**Token management:**

A token works until it is revoked or its TTL runs out, and its perm may narrow the verbs its user holds (`token -create -perm:r -ttl:<seconds>`). Tokens are an ssim table (`x2db.token`, foreign-key `user → x2db.User`).

| Verb   | x2cli cmd                  | Effect |
| ------ | -------------------------- | ------ |
| Create | `token -create -user:<u>`  | mints a random token for the user |
| List   | `token [<id>] [-user:<u>]` | lists the tokens, read-only |
| Revoke | `token <T> -del`           | deletes the token |

A token takes effect on every gateway once the cluster records it. Root may operate on any user; a non-root principal is limited to its own.

**ACLs** (resource access after authentication) are per-protocol:
- Topics (Kafka), streams (NATS / MQTT / X2 native), keys + channels (RESP) — supported.
- ACL commands (RESP): unsupported.

### Kafka
<a href="#kafka"></a>
X2GW supports native Kafka protocol.

Stock Kafka clients run against it unchanged.  The x2tests drive kcat, the
Java command line tools, the Kafka Streams word count demo, a Kafka Connect
file sink, which they create, read through and delete, ClickHouse's Kafka
engine, which reads each record at its producer time, and Confluent Schema
Registry with its Avro console clients (see Schema Registry below).  A Flink SQL job
through the Kafka connector and the upsert-kafka sink has been run by hand.
Kafka transactions are supported: a transactional producer
commits and aborts, a second `initTransactions` on the same id fences the
first, and a `read_committed` consumer reads no record of an open or aborted
transaction (the limits are under Kafka below).  This is
what ksqlDB needs, which writes every statement to its command topic in a
transaction.  ksqlDB 7.9 has been run by hand: streams, tables, push and pull
queries, and a server restart that replays the command topic.  Its internal
topics need `ksql.internal.topic.replicas` at the topology's `ncmt` and
`ksql.internal.topic.min.insync.replicas` at the value DescribeConfigs reports,
2 on a cluster of two or more nodes.  A transaction also commits a
consumer group's offsets (`sendOffsetsToTransaction`, through
AddOffsetsToTxn and TxnOffsetCommit): they take effect at its commit and are
dropped at its abort, and OffsetFetch with `require_stable` answers
UNSTABLE_OFFSET_COMMIT for a partition while one is pending.  Kafka Streams at
`exactly_once_v2` counts each record once when a member is killed under load
(x2test kafka.func, step streams_eos).

- Stream names shall comply with the x2 naming scheme.
- Multi-partition topics are supported: a topic at `/topic/<name>` is a
  stream (one partition) or a link to a directory, in which case the
  directory's `part-<N>` child streams are the topic's partitions.  The
  directory is scanned once, when the topic's path or link is created; the
  partition count is not re-derived afterwards (repartitioning is an
  explicit operation).
- Automatic topic creation is supported when the client requests it
  (`allow_auto_topic_creation`).  An auto-created topic has a single
  partition; a name that already exists as a `/topic` path or link is never
  auto-created.  The Metadata answer that starts the create names the topic
  LEADER_NOT_AVAILABLE, as a Kafka broker does, and the client retries until
  the topic is there.  A client without the create bit on the topic's path
  gets TOPIC_AUTHORIZATION_FAILED, and no create starts.  The consumer of
  librdkafka 2.3, which kcat uses, never asks Metadata to auto-create,
  whatever `allow.auto.create.topics` says.
- Record headers are carried: a produced record's headers are stored with
  the message and returned to a consumer, and they are the same headers a
  NATS or MQTT v5 client sees, since every protocol stores headers in one
  canonical form on the record.
- Any gateway serves any topic: the partition leader that Metadata reports is
  a broker on the node that appends the partition, and topic ids are derived
  deterministically, so fetch-by-topic-id works across gateways.
  Fetch names the same leader in its current_leader.  The leader epoch is 0
  everywhere: no counter of leader changes is kept, and a client learns of a
  move from NOT_LEADER_OR_FOLLOWER and a metadata refresh.
- A broker's rack is the zone of its node, or the node's name on a node of no
  zone.  A partition's replicas are the leader, a broker on each node holding a
  committer of it, and a broker in each zone none of those covers; the ISR lists
  the same brokers.  A fetch from a consumer that names a rack other than the
  gateway's zone answers no records and the replica in that rack as its
  preferred read replica, and the consumer fetches there, from its own zone, at
  either isolation level.
- Fetch honors min_bytes and max_wait_ms: the response goes out once the
  ready partitions hold min_bytes of records or a partition is in error, and
  otherwise when max_wait_ms runs out, with whatever has arrived.
- ListOffsets answers latest with the stream's eof and earliest with its
  retained floor, the lowest position the partition still holds;
  a fetch below that floor is OFFSET_OUT_OF_RANGE.  A position by timestamp
  is the first offset sequenced at or after that time, with the record's own
  sequencing time beside it, or -1 when every record is sequenced before it.  The
  timestamp a fetched record carries on a `LogAppendTime` topic is the same
  sequencing time, so a time read off a record and asked back names that
  record.  A `CreateTime` topic answers a fetch with its producers' times, and
  a lookup by time with the first offset whose producer time is at or after it,
  with that producer time.  The lookup bisects the partition on producer times,
  as a lookup on any other topic bisects it on sequencing times, so it is exact
  while producer times rise with the offset.  A record whose producer time is
  out of order, from a mirror, a backfill, a retry of an old batch, a producer
  with a wrong clock, or a publish over another protocol, which carries its
  arrival time, can send the lookup past records at or after the time, where
  Kafka's time index finds the first of them.  A record whose key the client
  may not read is passed over; one an aborted transaction wrote is found, as
  Kafka finds it, and a fetch from its offset passes over it.  A
  `read_committed` lookup answers -1 for an offset at or past the last stable
  offset.  The greatest timestamp is the last record on
  every topic, with timestamp -1.  A fetch at or past eof waits for records.
- The idempotent producer is supported: the partition's leader remembers
  each producer's sequences and its last five batches, so a batch
  the producer resends after a lost response is answered with its original
  offset and stored once.  A batch out of sequence is refused
  OUT_OF_ORDER_SEQUENCE_NUMBER and a batch from a fenced epoch
  INVALID_PRODUCER_EPOCH, and the client recovers as it does against a broker
  that lost its state.  InitProducerId mints a fresh producer id on every
  request.
- acks=1 is answered when the partition has appended the batch.  At that
  point one node holds the record.  acks=-1 is answered once a second node
  holds the batch, so the loss of any one node leaves the record readable.
  On a cluster of one node the two are answered alike.  An acks=-1 batch that
  no second node holds within the request's timeout_ms is answered
  REQUEST_TIMED_OUT, though the batch was appended, and an idempotent
  producer's resend is answered with the offset it got.  acks=0 is answered
  with nothing, and an error on such a produce closes the connection, as a broker
  does.  An acks outside -1..1 is refused INVALID_REQUIRED_ACKS.  A request
  whose client disconnects before the gateway dispatches it is dropped, so
  an acks=0 producer that closes its connection the moment it has sent can
  lose the batch it sent last; one that keeps the connection open loses
  nothing.
- A batch takes one position per record it holds; the response carries the
  first, so record offsets are base offset plus delta.  The stream stores a
  batch as one record, the bytes the producer sent with its records' keys
  beside them, when that fits the payload allowance, it holds at most 65535
  records, and its records expand within 16 times the allowance, a
  decompression bound.  It stores any other batch one record per Kafka record.
  A reader outside Kafka gets a stored batch's records as x2 records within the
  allowance, over consecutive positions.  A batch with one record that alone
  passes the allowance is refused MESSAGE_TOO_LARGE, as Kafka refuses a batch
  past max.message.bytes.
- On a `LogAppendTime` topic the response carries the time the cluster
  sequenced the batch in `log_append_time_ms`.  A producer reports that time
  as each record's timestamp, and a consumer reads the same time off the
  fetched batch.  A `CreateTime` topic answers -1, and the producer keeps the times it
  gave the records.
- Transactions: InitProducerId with a transactional id, AddPartitionsToTxn
  (v0-3) and EndTxn (v0-4) are served by the coordinator the id hashes to.  A
  login uses an id when the ACL grants it `w` on `/txn/<id>`, as Kafka asks
  WRITE on the TransactionalId on every transactional produce; an anonymous
  login uses none.  The id's state is one record on `/var/kafkatxn/<id>`, a
  stream only root reads and only the gateway writes, each write requiring
  the next position, so of two coordinators the first wins.  A transaction
  writes it twice: its first AddPartitionsToTxn or AddOffsetsToTxn opens it,
  and EndTxn writes the outcome; a later call writes only when it adds a
  partition or group.  A transaction's records land at their final offsets.
  EndTxn then writes a marker of the outcome to each partition and answers
  once they landed; a coordinator that takes over writes them again.  Any
  gateway reads the markers from the partitions, so a `read_committed` fetch
  from any gateway, after any restart, stops where the first transaction
  still open began, skips aborted records, and ListOffsets latest at that
  level answers the same offset.  A `read_uncommitted` consumer reads aborted
  records, as Kafka shows them to that level.  A transaction still open
  `transaction.timeout.ms` after it opened is aborted by its coordinator and
  its producer fenced.  An id idle for 7 days is deleted.  EndTxn answers a
  retry of the outcome that landed with success, and any other EndTxn with no
  transaction open with INVALID_TXN_STATE.  Limits: the metadata string of a
  transactional offset is not kept; a batch a fenced producer's request
  delivered after its abort is hidden; a transactional batch to a partition
  its coordinator never added (a client that skips AddPartitionsToTxn, or a
  late batch of a finished transaction, or a batch whose producer id and
  epoch are not the id's) holds `read_committed` readers for
  at most 2 × the longest transaction timeout, as in Kafka 3.9 with
  `transaction.partition.verification.enable=false` (KIP-890 part 1 has the
  broker ask the coordinator); and a compact topic's newest-record read at
  `read_committed` hides an aborted newest record without reaching the one
  before it.
- Key-value streams are supported.

**Security Protocols**

| Protocol       | Status |
| -------------- | ------ |
| PLAINTEXT      | supported |
| SASL_PLAINTEXT | supported |
| SASL_SSL       | supported but untested |
| SSL            | supported (with mTLS option) |

**SASL Mechanisms**

| Mechanism               | Status |
| ----------------------- | ------ |
| PLAIN                   | supported (username + password from `x2db.userpass`) |
| SCRAM-SHA-256           | supported (keys from `x2db.scramcred`, set by `x2cli passwd` or a token's mint) |
| SCRAM-SHA-512           | supported (keys from `x2db.scramcred`, set by `x2cli passwd` or a token's mint) |
| GSSAPI (Kerberos, LDAP) | unsupported |
| OAUTHBEARER (OAUTH2)    | supported (an X2 token, or an OIDC issuer's JWT; see the `oidc` command) |

The Kafka handshake advertises PLAIN, OAUTHBEARER, SCRAM-SHA-256 and SCRAM-SHA-512, and answers UNSUPPORTED_SASL_MECHANISM to a request for any other. A PLAIN authenticate request is checked against `x2db.userpass` the way the MQTT, NATS, RESP and Postgres front ends check their own credential fields; a SCRAM exchange is checked against `x2db.scramcred`.

ACL applies for topics. `kcat` cli tool - compliant (PLAIN+userpass).

#### Schema Registry
<a href="#schema-registry"></a>

X2 serves no Schema Registry API.  A Kafka client with a registry serializer
(Avro, Protobuf, JSON Schema) runs against X2 with a community registry beside
it: the serializer asks the registry over HTTP for a schema id and writes a zero
byte and the 4-byte id in front of each value, and X2 stores and returns those
bytes as they arrive.  ClickHouse's `AvroConfluent` format, Kafka Connect's
`AvroConverter` and confluent-kafka-python's `AvroSerializer` read the same prefix.

Confluent Schema Registry 8.4 runs as a client of the Kafka port: x2test
kafka.func starts it, writes Avro records through its serializer, reads them
back, restarts the registry and reads them again.  The registry keeps its
schemas in the compacted topic `_schemas`, which it creates at its first start
with one partition, and elects its leader in the group `schema-registry`.
Karapace keeps the same `_schemas` topic, and Apicurio Registry its own journal
topics; neither has run against X2.  ainst package `confluent` installs the
registry under `/opt/confluent`.

The registry's properties name the Kafka port and the registry's login:

```
listeners=http://<private address>:8081
kafkastore.bootstrap.servers=SASL_PLAINTEXT://<gateway>:<port>
kafkastore.security.protocol=SASL_PLAINTEXT
kafkastore.sasl.mechanism=PLAIN
kafkastore.sasl.jaas.config=org.apache.kafka.common.security.plain.PlainLoginModule required username="<user>" password="<password>";
```

The registry's user needs `c` on `/topic` to create `_schemas` (or an operator
creates it first, compacted, with one partition), `rw` on `/topic/_schemas`, and
`r` on `/group/schema-registry`.  A serializer's user needs only the grants of
its own topics, since it reaches the registry over HTTP.

WARNING: the registry writes every subject change to X2 as its own user, so X2's
ACL and audit see the registry, never the HTTP client.  Bind the listener to an
address only trusted clients reach, or require a client certificate
(`listeners=https://…`, `ssl.client.authentication=REQUIRED`).  A certificate
admits a client to every subject.

- X2 places a topic's copies itself and answers the topology's `ncmt` for any
  `kafkastore.topic.replication.factor`.
- A compacted topic refuses a record with no key; the registry keys every record.

#### Kafka API Support
<a href="#kafka-api-support"></a>

The supported APIs and their version ranges are the `x2ver` column of
`kapidb.kapi` (`ver` is the version range the Kafka protocol
defines); an API with an empty `x2ver` is not advertised.  An ApiVersions
request above the advertised range, such as the OpenTelemetry Collector's v5,
gets the version 0 answer with UNSUPPORTED_VERSION and the full list, as a
Kafka broker gives, and the client asks again at a version listed.

The facade serves what a data application does at runtime: produce, fetch,
consumer groups with their offsets, and the topics such an application
creates, describes and deletes as it runs.  Cluster management, metrics and
telemetry are x2's own, so their Kafka APIs stay unadvertised, and a key is
added when a client the facade serves is seen to send it, never to match
another broker's list.  Unadvertised today: the controller-internal (KRaft)
set, since x2 is a broker facade and not a cluster member; client telemetry
and client quotas; partition reassignment; and, on the
data side, CreatePartitions, DeleteRecords and the config alterations.

A request outside `x2ver`, for an unadvertised API or a version the gateway
does not serve, gets that API's response with UNSUPPORTED_VERSION (35) in its
top-level `error_code`, and the connection stays open.  An ApiVersions request
of a newer version gets the v0 answer with the served ranges, as a Kafka broker
gives it, so a newer client goes on at a version both sides know.  The gateway
closes the connection, as a Kafka broker does, on a request it has no such
answer for: an API Kafka's schema lacks, a version outside the codec's `ver`, a
response with no top-level `error_code` at that version (CreatePartitions,
DeleteRecords, the config alterations), or a body
that does not decode.  It logs
`kafka.decode_error` with the key and version.  The advertised set:

```ssim
inline-command: acr kapidb.kapi.x2ver:[0-9]% -report:N
kapidb.kapi  kapi:AddOffsetsToTxn          id:25  ver:0-4   flexver:3-1000   x2ver:0-3   cli:N  comment:""
kapidb.kapi  kapi:AddPartitionsToTxn       id:24  ver:0-5   flexver:3-1000   x2ver:0-3   cli:N  comment:""
kapidb.kapi  kapi:ApiVersions              id:18  ver:0-4   flexver:3-1000   x2ver:0-4   cli:Y  comment:""
kapidb.kapi  kapi:ConsumerGroupDescribe    id:69  ver:0-1   flexver:0-1000   x2ver:0-1   cli:N  comment:""
kapidb.kapi  kapi:ConsumerGroupHeartbeat   id:68  ver:0-1   flexver:0-1000   x2ver:0-1   cli:N  comment:""
kapidb.kapi  kapi:CreateAcls               id:30  ver:1-3   flexver:2-1000   x2ver:1-3   cli:N  comment:""
kapidb.kapi  kapi:CreateTopics             id:19  ver:2-7   flexver:5-1000   x2ver:2-7   cli:N  comment:""
kapidb.kapi  kapi:DeleteAcls               id:31  ver:1-3   flexver:2-1000   x2ver:1-3   cli:N  comment:""
kapidb.kapi  kapi:DeleteGroups             id:42  ver:0-2   flexver:2-1000   x2ver:0-2   cli:N  comment:""
kapidb.kapi  kapi:DeleteTopics             id:20  ver:1-6   flexver:4-1000   x2ver:1-6   cli:N  comment:""
kapidb.kapi  kapi:DescribeAcls             id:29  ver:1-3   flexver:2-1000   x2ver:1-3   cli:N  comment:""
kapidb.kapi  kapi:DescribeCluster          id:60  ver:0-2   flexver:0-1000   x2ver:0-2   cli:N  comment:""
kapidb.kapi  kapi:DescribeConfigs          id:32  ver:1-4   flexver:4-1000   x2ver:1-3   cli:N  comment:""
kapidb.kapi  kapi:DescribeGroups           id:15  ver:0-6   flexver:5-1000   x2ver:0-6   cli:N  comment:""
kapidb.kapi  kapi:DescribeLogDirs          id:35  ver:1-4   flexver:2-1000   x2ver:1-4   cli:N  comment:""
kapidb.kapi  kapi:DescribeTopicPartitions  id:75  ver:0     flexver:0-1000   x2ver:0     cli:N  comment:""
kapidb.kapi  kapi:EndTxn                   id:26  ver:0-5   flexver:3-1000   x2ver:0-4   cli:N  comment:""
kapidb.kapi  kapi:Fetch                    id:1   ver:4-17  flexver:12-1000  x2ver:4-17  cli:N  comment:""
kapidb.kapi  kapi:FindCoordinator          id:10  ver:0-6   flexver:3-1000   x2ver:0-6   cli:N  comment:""
kapidb.kapi  kapi:Heartbeat                id:12  ver:0-4   flexver:4-1000   x2ver:0-4   cli:N  comment:""
kapidb.kapi  kapi:InitProducerId           id:22  ver:0-6   flexver:2-1000   x2ver:0-6   cli:N  comment:""
kapidb.kapi  kapi:JoinGroup                id:11  ver:2-9   flexver:6-1000   x2ver:2-9   cli:N  comment:""
kapidb.kapi  kapi:LeaveGroup               id:13  ver:0-5   flexver:4-1000   x2ver:0-5   cli:N  comment:""
kapidb.kapi  kapi:ListGroups               id:16  ver:0-5   flexver:3-1000   x2ver:0-5   cli:N  comment:""
kapidb.kapi  kapi:ListOffsets              id:2   ver:1-10  flexver:6-1000   x2ver:1-10  cli:N  comment:""
kapidb.kapi  kapi:Metadata                 id:3   ver:0-13  flexver:9-1000   x2ver:0-13  cli:Y  comment:""

kapidb.kapi  kapi:OffsetCommit          id:8   ver:2-9   flexver:8-1000  x2ver:2-9   cli:N  comment:""
kapidb.kapi  kapi:OffsetDelete          id:47  ver:0     flexver:""      x2ver:0     cli:N  comment:""
kapidb.kapi  kapi:OffsetFetch           id:9   ver:1-9   flexver:6-1000  x2ver:1-9   cli:N  comment:""
kapidb.kapi  kapi:OffsetForLeaderEpoch  id:23  ver:2-4   flexver:4-1000  x2ver:2-4   cli:N  comment:""
kapidb.kapi  kapi:Produce               id:0   ver:3-12  flexver:9-1000  x2ver:3-12  cli:Y  comment:""
kapidb.kapi  kapi:SaslAuthenticate      id:36  ver:0-2   flexver:2-1000  x2ver:0-2   cli:N  comment:""
kapidb.kapi  kapi:SaslHandshake         id:17  ver:0-1   flexver:""      x2ver:0-1   cli:N  comment:""
kapidb.kapi  kapi:SyncGroup             id:14  ver:0-5   flexver:4-1000  x2ver:0-5   cli:N  comment:""
kapidb.kapi  kapi:TxnOffsetCommit       id:28  ver:0-5   flexver:3-1000  x2ver:0-3   cli:N  comment:""
```

Per-request notes:

**Metadata** - topic and broker discovery.  The brokers listed are the
gateways currently up; ACL applies to topics.  The cluster id is the
filesystem id, the one DescribeCluster reports.  The leader of a partition is a
broker on the node that appends it, so a producer that follows the leader
writes where the partition lives; `part <partition> -update -prefer:<node>`
moves the appender, and the leader follows.

**DescribeTopicPartitions** - the newer client's topic metadata: the rows
Metadata reports for a topic and its partitions, in name order, paginated by
`response_partition_limit` and a resume cursor.  A request naming no topic
describes every topic the requester may read.  It never creates a topic; an
unknown name answers its error, and a cursor naming a topic the request does
not list is INVALID_REQUEST.

**OffsetForLeaderEpoch** - where a leader epoch ends.  An x2 partition lives
its whole life in leader epoch 0, since no counter of leader changes is kept,
so epoch 0 ends at the stream's end
offset and any other epoch answers the undefined pair (-1, -1) with no error.
A client whose current leader epoch is above 0 is told UNKNOWN_LEADER_EPOCH.

**ListOffsets**
- Explicit timestamp - the first offset sequenced at or after the time, with
  that record's sequencing time; -1 when every record is sequenced before it.
  On a `CreateTime` topic, the first offset whose producer time is at or after
  the time, with that producer time
- Greatest timestamp - the last record, with timestamp -1
- Earliest - the retained floor
- Latest - the stream's eof

A partition that OffsetForLeaderEpoch or ListOffsets repeats, a group that
OffsetFetch, DescribeGroups, ConsumerGroupDescribe or DeleteGroups repeats, a
topic that DeleteTopics repeats, and a resource that DescribeConfigs repeats,
answers INVALID_REQUEST at the repeat, so one request asks the cluster at most
once per partition, group, topic or resource.  The first entry is answered;
a Kafka broker refuses every entry of a duplicate ListOffsets partition.

**Produce**
- Record batches in the v2 format (magic 2); batch CRC is verified
- One batch per partition, as Kafka requires from Produce v3 on; a partition
  carrying more is refused INVALID_RECORD
- Record offset deltas count 0, 1, 2 in record order, as every producer writes
  them; a batch that numbers its records otherwise is refused INVALID_RECORD,
  since a consumer reads the batch as sent
- Compression - gzip, snappy (raw or xerial-framed), lz4 and zstd batches
  are stored and fetched as sent; every reader outside Kafka gets the
  records decompressed.  A batch naming a codec value the protocol
  has not defined is refused per partition with
  UNSUPPORTED_COMPRESSION_TYPE, which tells the producer to switch codecs.
  librdkafka before 2.10 enables gzip, snappy and lz4 only when the broker
  advertises Produce v0, so against X2 (Produce 3+, the same range Apache
  Kafka 4.0 advertises) those clients log "Broker does not support
  compression type" and send uncompressed -- everything still works, the
  wire just carries plain batches.  Java clients and librdkafka 2.10+
  compress normally.
- Number of acknowledgments:
  - `0` (no response) - supported, the request is answered by nothing, as Kafka's is
  - `1` (leader) - supported, response is sent when the partition has appended the batch
  - `-1` (full ISR) - supported, response is sent once a second node holds the batch

**Fetch**
- Max_wait_ms - supported (long-poll consume)
- max_bytes and per-partition max_bytes - supported: an answer stops before
  the record that would pass either bound, and the records left wait for the
  next fetch; a compact topic's records left are read again by the next
  fetch.  The first record of an answer goes whatever its size, as Kafka
  sends a batch above max_bytes, so a consumer can always move past it
- Min_bytes - supported: the request waits until the ready partitions hold
  that many record bytes, or max_wait_ms passes, or a partition is in error;
  a min_bytes of 0 is answered at once
- log_start_offset - the retained floor, what ListOffsets earliest answers;
  a fetch below it is OFFSET_OUT_OF_RANGE
- each x2 record goes out as a batch of its own, as a broker returns each
  produced batch, so one response carries as many batches as the records it
  answers.  A record that the response cuts short continues as a batch of its
  own in the next response, at the same time.  On a `LogAppendTime` topic each
  batch is flagged LogAppendTime and carries the time the cluster sequenced the
  record, which a Kafka client gives every record of the batch.  On a
  `CreateTime` topic each record carries the timestamp its producer gave it
- a compact topic (`cleanup.policy=compact`) answers each key's newest record
  at the offset it was written and nothing at a superseded one, so the batch's
  offsets have gaps; a deleted key answers its tombstone, a record with a null
  value, until retention retires it.  The view is compacted as soon as a record
  lands, so a key written twice in one batch answers once, at its newest
  offset, where Kafka would answer both until its cleaner ran.  A produce of a
  keyless record to such a topic is refused INVALID_RECORD
- incremental fetch sessions (KIP-227) - one per connection, ending with it.
  A full request (epoch 0 or -1) is served whatever session id it names, and
  epoch 0 opens a session.  An incremental request on another connection is
  FETCH_SESSION_ID_NOT_FOUND, and the client starts over with a full fetch.
  A partition in error stays in the session and answers its error until it
  clears; one of a missing topic or partition ends the session
- offsets rise but are not dense: an offset is the record's stream position,
  and a position that carries no record the consumer reads leaves a hole.  A
  time marker (`path -update -markerms`) takes a position and answers no record,
  only the batch's last offset; a compact topic answers nothing at a superseded
  key; a record the reader may not see leaves a hole at its position;
  retention moves log_start_offset.  A transaction marker takes a position as
  well and answers no record; a `read_committed` fetch also passes over the
  records of an aborted transaction.  On a `delete` topic a marker extends
  the batch's last offset, so a consumer that reads every record of the partition
  checks for loss by checking that each batch's base offset is the previous
  batch's last offset (base offset plus last_offset_delta) plus one, never that
  record offsets run one by one.  A consumer that a key rule hides records from,
  and every consumer of a compact topic, sees gaps that are no loss, and offsets
  tell it none

**Consumer groups** - FindCoordinator, JoinGroup, SyncGroup, Heartbeat,
LeaveGroup, ListGroups, and DescribeGroups implement group membership and
rebalancing under the classic protocol; OffsetCommit and OffsetFetch keep a
group's positions on its cut (see [Consumer Offsets](#consumer-offsets)).
ListGroups honors its state and type filters, and names each group's type.
A static member (`group.instance.id`) keeps its place across a restart: its new
process joins with no MEMBER_ID_REQUIRED round, takes the member of its instance
under a new member id, and is answered at once with the group's generation and
the assignment it held, so a Stable group does not rebalance.  A request under
the old member id is FENCED_INSTANCE_ID.  A static member that sends no request
for its session timeout leaves, and the group rebalances once.  A member's
session timeout must be positive, and at most the topology's `maxhbtimeout`
when one is set; JoinGroup refuses anything else INVALID_SESSION_TIMEOUT.  The
timeout runs from the JoinGroup that mints the member, so a client answered
MEMBER_ID_REQUIRED that never returns is removed at its own deadline.

**The consumer protocol** (KIP-848) - ConsumerGroupHeartbeat and
ConsumerGroupDescribe.  A client configured `group.protocol=consumer` sends one
heartbeat every few seconds carrying its subscription and the partitions it
owns, and the coordinator assigns partitions: it computes a target for the whole
group with the `uniform` or `range` assignor and hands each member its share as
the previous owner reports giving it up, so two members never own one partition
at once and no member waits at a barrier.  The `uniform` assignor is sticky, as
Kafka's: a member keeps the partitions it holds up to its share, so a join or a
leave moves only the partitions the change takes.  The group keeps an epoch, bumped at
each change to the member set, a subscription or the target; a heartbeat at
the member's own epoch or the one before it is accepted, and any other epoch is
FENCED_MEMBER_EPOCH, after which the client joins again with epoch 0.  OffsetCommit from such a member names its member epoch, and a
stale one is STALE_MEMBER_EPOCH.  The heartbeat interval and the session timeout
are the topology's, `kafkahbms` (5 s) and `kafkasessionms` (45 s, clamped to
`maxhbtimeout`, the interval bounded to a third of the clamped session), as they
are a broker's, and `topo -update` refuses an interval at or past the session
timeout; a member silent past the session timeout is
removed, and one that has not given up a revoked partition within its rebalance
timeout is fenced.  A static member that leaves with epoch -2 keeps its
partitions until its session timeout, and a new member of its instance takes its
epoch and assignment; a join of the instance while its member has not left is
UNRELEASED_INSTANCE_ID.  Any connection of the principal that made a member acts on it, as
in Kafka, so an anonymous member is reachable from any anonymous connection; isolation
needs a login.

A group migrates between the protocols online, as Kafka's does.  The first
consumer-protocol member to join a classic group of the `consumer` protocol type
makes it a consumer-protocol group; each classic member keeps the partitions of
its last assignment, and its heartbeat answers REBALANCE_IN_PROGRESS until a
JoinGroup and SyncGroup give it its target, with its member epoch as the
generation.  When the last consumer-protocol member leaves, the group is a
classic group again and its members rejoin.  A heartbeat to a classic group that
cannot migrate (another protocol type, or a member whose metadata is no consumer
subscription or exceeds a member's bounds) is GROUP_ID_NOT_FOUND, a JoinGroup to a
consumer-protocol group whose metadata is no consumer subscription is
INCONSISTENT_GROUP_PROTOCOL, and DescribeGroups describes classic groups and
ConsumerGroupDescribe the other kind.

A member may subscribe by regular expression (`SubscribedTopicRegex`), matched
against each whole topic name as Kafka matches it, and a topic created later
joins the member's targets within a second.  The gateway matches the part of
RE2J that its own matcher reads alike, and refuses any other pattern
INVALID_REGULAR_EXPRESSION, so no pattern matches other topics than Kafka would.
The subset:

- a letter, a digit, `_` or `-` for itself; `.` for any character; a backslash
  before punctuation for that character (`\.`);
- a class `[...]` of letters, digits, `_`, escaped punctuation and ranges of two
  letters or digits in order, with an optional leading `^`;
- groups `(...)` and alternation `|` with no empty branch;
- one `*`, `+` or `?` after an atom;
- `^` as the first character and `$` as the last.

Outside it: counted repetition `{n,m}`, `(?` groups and flags such as `(?i)`,
escapes before a letter or digit (`\d`, `\w`, `\Q`), POSIX classes, lazy and
possessive quantifiers, and `-` or `.` unescaped inside a class.  A regex that
matches a topic the member may not read gives it none of that topic's
partitions, as Kafka filters such a topic.

**Topic administration** - CreateTopics and DeleteTopics.  A topic may declare at
most `maxpart` partitions (a topology setting, 1000 by default, 0 for no
cap, which also bounds `path -create -npart`), and no more than the topology has room for as streams; CreateTopics
refuses a larger count INVALID_PARTITIONS and creates nothing.  A config the
topic declares is honored or refused, with one exception below.  A topic sets
three configs.  `cleanup.policy` is `compact`, `delete`, or the pair
`compact,delete` in either order.  The word is recorded on the topic and read
back by DescribeConfigs, which is what Kafka Connect checks on its internal
topics before it starts.  x2 stores the pair as `compact`, keeps each key past
any age, and reads it back as `compact`.
`message.timestamp.type` is `CreateTime` or `LogAppendTime`, and defaults to
the topology's `createtime`: `CreateTime`, as Kafka's default is, unless an
operator sets it to N with `topo -update -createtime:N`.  The default applies to
every topic created without the config, auto-created topics and `path -create`
of a `/topic` entry included, a `/topic` link to a `/public` stream or
directory among them, and a topic keeps its type for life.  `path -create`
takes `-topiccfg` on a link too, and repeating the create of a link made
before links carried their configs gives it the default ones.  A
`LogAppendTime` topic answers each record with the time
the cluster sequenced it.  A `CreateTime` topic keeps the timestamp its
producer gave each record and answers with that, which is what Kafka Streams
windows on and why it declares `CreateTime` on its internal topics.
`message.timestamp.after.max.ms` is any span of zero or more, 3600000 by
default as on Kafka: a `CreateTime` batch with a record further ahead of the
gateway's clock is refused INVALID_TIMESTAMP, since its time would stand as the
greatest and break the order a lookup by time bisects on.  A record far
behind is taken, as Kafka's unbounded `message.timestamp.before.max.ms` takes
it.  A compact topic's partitions are keyed
streams: the cluster indexes each record by key, keeps every key's newest record
past retention, and a Fetch reads those (see Fetch above).
`min.compaction.lag.ms` is any lag of zero or more, and a topic with a lag is
read whole, without compaction on read.  `retention.ms` accepts any age of
`-1` or more.  It bounds how long a broker may keep a record and promises no
reader that a record stays.  x2 drops records by the age budget of the
partition that holds them (`x2db.part.retsec`), and DescribeConfigs reports
that budget.  Kafka Streams declares `retention.ms` on every repartition
topic, `compact,delete` with `retention.ms` on the changelog of a windowed
store, and `compact` with `min.compaction.lag.ms` on the changelog of a
versioned store.  Every other
config x2 serves derives from the topology, so a declared value is honored when
it equals the derived one and refused INVALID_CONFIG otherwise, with a message
naming the topology attribute that sets it.  A config name x2 does not serve is
refused the same way.
`segment.bytes` and `segment.ms` are the exception: a create accepts any
`segment.bytes` and a `segment.ms` of 1 or more, and DescribeConfigs reports the
topology's.  A store closes its segment when it reaches `cmtsegmb`, or under an
age budget at the first record an eighth of the budget after the segment began,
so on a partition that keeps receiving records a record outlives `retention.ms`
by about an eighth of it.  Neither value changes
anything a client reads; Kafka Streams declares `segment.bytes` on every
repartition topic, and OpenCue's Cuebot declares both on its monitoring topics.  A topic's entries belong to the principal that
created them, and DeleteTopics removes a topic for that principal: the topic's
name and the partition streams created with it go, the records stay until
retention takes them, and the name is free for a new topic.  A topic another
principal made is refused TOPIC_AUTHORIZATION_FAILED with the reason, a topic
that is not there UNKNOWN_TOPIC_OR_PARTITION, an unknown id UNKNOWN_TOPIC_ID.

**ACL administration** - CreateAcls, DescribeAcls and DeleteAcls read and write
x2's own ACL rules (x2db.acl), so `kafka-acls.sh`, Terraform `kafka_acl` and Strimzi
manage topic and group access within the mapping below.  A binding is one signed letter
of one principal's rule.  A topic's rule sits where the topic resolves: `/topic/<t>`, or
the target of a `/topic/<t>` link, whose administrator is the one who may change it.

| Kafka binding                                     | x2 rule |
| ------------------------------------------------- | ------- |
| `User:<name>`, `User:*`                           | principal `<name>`, `all` |
| ALLOW, DENY                                       | `+`, `-` |
| TOPIC `<t>`, TOPIC `*`                            | the path `<t>` resolves to, `/topic` |
| READ, DESCRIBE, DESCRIBE_CONFIGS on a topic       | `r` |
| WRITE on a topic                                  | `w` |
| CREATE on TOPIC `*` or on CLUSTER `kafka-cluster` | `c` on `/topic` |
| GROUP `<g>`, GROUP `*`: READ, DESCRIBE            | `r` on `/group/<g>`, `/group` |

- A request that Kafka authorizes with DESCRIBE on a topic (Metadata, DescribeTopicPartitions,
  ListOffsets, OffsetForLeaderEpoch, OffsetFetch) takes `r` or `w`, as Kafka gives DESCRIBE
  with READ or WRITE, so a producer granted `w` alone produces and its Fetch, which takes `r`,
  answers TOPIC_AUTHORIZATION_FAILED.  A DENY READ writes `-r`, which leaves DESCRIBE to a
  principal that holds `w`; DENY WRITE too to hide the topic from it.
- x2 serves the Kafka ACL API for TOPIC, GROUP and CLUSTER only; a transactional id's
  rights are granted with x2 `acl` on `/txn/<id>` (`w`), never through CreateAcls.
- A binding changes only its own letter of the rule (`acl -addbits`, `-delbits`), so
  two bindings of one principal on one topic both hold.  A letter has one verdict: an
  ALLOW beside a DENY of the same letter is refused; delete the other binding first.
- DescribeAcls lists `+r` as READ, DESCRIBE and, on a topic, DESCRIBE_CONFIGS, `-r` on a topic
  as READ and DESCRIBE_CONFIGS, and `c` on
  `/topic` as both TOPIC `*` CREATE and CLUSTER CREATE; deleting one of them clears the
  letter, and the others with it.
- The caller must administer the path, as `acl` asks (root or the path's owner), or
  the binding answers CLUSTER_AUTHORIZATION_FAILED.  DescribeAcls lists the rules on
  the paths the caller sees.
- A group's directory appears at its first commit; a GROUP binding made before then
  makes the directory, which needs administration of `/group` (root).
- Refused INVALID_REQUEST with the reason: a PREFIXED pattern, a host other than `*`,
  a principal other than `User:`, a DENY DESCRIBE on a topic, ALTER, ALTER_CONFIGS, DELETE, ALL, CREATE on one
  topic, IDEMPOTENT_WRITE (WRITE on the topic covers an idempotent producer), other
  cluster operations, TRANSACTIONAL_ID, DELEGATION_TOKEN and USER
  resources, and a topic that does not exist (create the topic first); a caller who may
  not see that topic's path hears CLUSTER_AUTHORIZATION_FAILED.
- Each group request but FindCoordinator and ListGroups needs `r` on the group's
  directory, or on `/group` before it exists, and answers GROUP_AUTHORIZATION_FAILED
  without it; ListGroups leaves such a group out, and FindCoordinator answers for any
  group.

**Introspection** - DescribeConfigs, DescribeCluster, and DescribeLogDirs.
DescribeConfigs reports a topic's configs as x2 holds them, each read-only,
with the `documentation` field naming where the value comes from:

| config                           | value                                          | from |
| -------------------------------- | ---------------------------------------------- | ---- |
| `cleanup.policy`                 | `compact` or `delete`                          | declared at CreateTopics |
| `retention.bytes`                | `retmb` in bytes, `-1` when 0                  | `x2db.topo.retmb` |
| `retention.ms`                   | `retsec` in ms, `-1` when no age limit         | `x2db.part.retsec`, else `x2db.topo.retsec`, the smallest over the topic |
| `segment.bytes`                  | `cmtsegmb` in bytes (MiB)                      | `x2db.topo.cmtsegmb` |
| `segment.ms`                     | `retention.ms` / 8, Long.MAX with no age limit | the store's age budget |
| `min.insync.replicas`            | `2`, `1` on a one-node cluster                 | the nodes holding a record before `acks=all` answers |
| `max.message.bytes`              | the record allowance the produce path applies  | `x2db.topo.maxpayload` less the header reserve |
| `compression.type`               | `producer`                                     | the stream stores each batch in the codec its producer sent |
| `message.timestamp.type`         | `LogAppendTime` or `CreateTime`                | declared at CreateTopics, else `x2db.topo.createtime` |
| `min.compaction.lag.ms`          | the declared lag, `0` when none                | declared at CreateTopics |
| `message.timestamp.after.max.ms` | the declared span, `3600000` when none         | declared at CreateTopics |
| `unclean.leader.election.enable` | `false`                                        | a record commits on `ncmt` replicas, and no replica behind it takes over |

A request naming keys is narrowed to the keys x2 serves; one naming none lists
them all.  A broker resource answers `default.replication.factor`, the `ncmt` a
topic created without a replication factor gets; other resources answer an
empty set.  AlterConfigs and
IncrementalAlterConfigs stay unadvertised: the declared configs are fixed at
creation and the rest derives from the topology, so there is nothing a config
write could change.

**SaslHandshake** - supported.  Advertises PLAIN, SCRAM-SHA-256 and SCRAM-SHA-512, remembers the client's choice on the connection, and answers UNSUPPORTED_SASL_MECHANISM to a request for any other.

**SaslAuthenticate** - supported.  PLAIN decodes the payload and checks the password against `x2db.userpass` in one round.  SCRAM-SHA-256 and SCRAM-SHA-512 run RFC 5802's two rounds on the connection: client-first is answered with the salt and iteration count of the user's `x2db.scramcred` row, or for a user with none a salt that stays the same for that name, so the answer says nothing of whether a credential is set, and client-final is verified against the stored key and answered with the server signature.  A failed proof is SASL_AUTHENTICATION_FAILED and the connection is drained.

**SCRAM credential administration** - not advertised.  A credential is set with `x2cli passwd`, which computes the keys at the terminal and sends `user <u> -update -scram:...`, or minted with a token (`token -create`); the Kafka AlterUserScramCredentials and DescribeUserScramCredentials APIs are refused as every unadvertised API is.

#### Consumer Offsets
<a href="#consumer-offsets"></a>
A consumer group is a cut, its entry `/group/<group.id>/cut`, and its committed
positions are the cut's map: one KV record keyed `offset` on the group state
stream `/group/<group.id>/state`, holding a component per partition stream.  `OffsetCommit`
merges the committed positions into that map and writes it back; `OffsetFetch`
answers from it.  The leader epoch and metadata string a commit carries ride
the same publish as a second keyed message, `offset-meta`, one entry per
partition that carries either, and `OffsetFetch` answers them with the
position; `OffsetDelete` forgets them with it.  A commit with no member id and a
generation of -1 is a standalone consumer's (`kafka-consumer-groups
--reset-offsets`): it commits into a group with no live member, making the
group when there is none, and a group with live members refuses it
UNKNOWN_MEMBER_ID.  FindCoordinator names one gateway for each group, and a
request to any other gateway is answered NOT_COORDINATOR.  A cut holds retention
below its positions, as [checkpoint.md](/txt/x2/checkpoint.md) describes.

Four things differ from Kafka:

- A group id is one path component free of `/`, `%`, `@` and `:`, at most 255
  characters.  A new group's id also holds no control byte, blank, quote,
  backslash, bracket or `#`, so it reads back as itself in an x2 command line;
  a group whose directory exists keeps its id.  Anything else is refused
  INVALID_GROUP_ID.
- A group's committed positions travel as one record, so a commit from a group
  whose positions outgrow the record allowance, some 150 partitions, is refused
  OFFSET_METADATA_TOO_LARGE.
- A group whose members all leave keeps its offsets, and its cut keeps holding
  the history it had not read, until an operator frees it.  Kafka drops a
  group's offsets when `offsets.retention.minutes` expires.
- A group's dynamic members live in its coordinator's memory.  When the up
  brokers change and the group's coordinator moves, they join the new
  coordinator afresh and the group rebalances once; its static members carry
  over with their assignments.  Kafka keeps dynamic members in
  `__consumer_offsets` too.

---

### NATS
<a href="#nats"></a>
X2GW speaks Core NATS as nats-server 2.12 does on the wire, within the scope
below.  A subject is an x2 stream name with the dots turned into slashes, so
`a.b.c` publishes to `/a/b/c`; a stream has to exist before a subject can be
published to, since x2 creates streams and does not imply them.

| Feature                              | Status |
| ------------------------------------ | ------ |
| publish/subscribe                    | supported |
| subject wildcards `*` and `>` in SUB | supported; a wildcard reaches a stream created after the SUB.  A token `+` or `#`, literal in NATS, acts as the same wildcards here |
| message headers (HPUB/HMSG)          | supported; the user's headers are stored with the record, on a plain stream and a JetStream stream alike, and delivered as HMSG to a subscriber that accepts headers and as MSG to one that does not |
| verbose mode (+OK)                   | supported |
| pedantic mode (subject checks)       | supported |
| request/reply                        | supported between clients on any gateways: a request to a subject with no stream reaches the matching subscriptions on every gateway, literal or wildcard, and its reply to the `_INBOX.` subject travels back the same way; the reply subject rides the message, so the responder reads where to answer from the MSG it receives, in the requester's inbox namespace `_INBOX.<tag>.<id>`, which it answers as is; a principal's `_INBOX` subscriptions and `>` receive its own replies alone, on any gateway; a request nothing matches on a gateway with no peers draws the 503 status under `no_responders` |
| queue groups                         | supported: a message reaches one queue subscription of each group, on any gateway, and the subscriptions of a gateway take turns in round-robin order; a gateway with peers joins the delivery three seconds after it starts, and one that leaves drops out within three seconds |
| auto-unsubscribe (UNSUB max_msgs)    | supported |
| echo:false                           | supported for interest delivery (a subject with no stream, and the Core copy of a transformed JetStream publish), plain and queue, local and across gateways; a subscription that reads a stream receives every record, its publisher's included |
| JetStream API                        | streams, durable and ephemeral consumers, pull and push, KV, the object store and direct get: see [JetStream](#jetstream) below |

A header block on the wire is the protocol's, not the data's.  HPUB is
accepted and its block is read for the reserved `Nats-*` names, which on a
JetStream stream are arguments of the publish command; on a plain stream the
block is kept whole, reserved names included, as nats-server forwards a core
block unread.  The pairs kept are stored on the record beside the body and
the reply subject, and come back in HMSG to a NATS subscriber that accepts
headers, as record headers to a Kafka reader and as user properties to an
MQTT one; a NATS subscriber that does not accept headers receives the body
alone.

#### JetStream
<a href="#jetstream"></a>

INFO says `jetstream:true`.  A JetStream stream is a directory under
`/nats/stream` named after it, capturing one or more subject masks, with one x2
stream per subject published into it; each stored record carries its own
subject.  JetStream's sequence numbers are the positions on the partition that
holds those streams, plus one, so the sequence has gaps where the partition
holds other streams' records, as a deleted message leaves a gap on nats-server.
Every gateway serves every stream.

| Operation                                             | Status                                      | Notes |
| ----------------------------------------------------- | ------------------------------------------- | ----- |
| `$JS.API.INFO`                                        | supported                                   | account figures; `limits` reports `max_consumers` and `max_ack_pending` (Restrictions and Limitations); the API level is 2, the level a 2.12 client reads atomic batch off; a stream config asking `allow_msg_counter` or `allow_msg_schedules`, features the gateway does not have, is refused rather than served in part |
| `STREAM.CREATE`                                       | supported                                   | one or more subject masks, `limits`, `interest` or `workqueue` retention; a repeated create with the same configuration answers with the stream, a different one with 10058, a pattern overlapping another stream's with 10065; the anchor entry `/nats/stream/<NAME>` is made by `path -create`, so the maker owns it and a maker without `+c` on `/nats/stream` is refused with 10049, as is one without `+r` on a governed path a mask can match or on a mirror's or a source's origin; a delete removes the entry, so the name made again gets a fresh one; an entry that stands with no stream (made by `path -create`) is taken by its administrator alone; `mirror` and `sources` are served (Restrictions and Limitations); answered once the cluster has recorded the stream |
| `STREAM.UPDATE`                                       | supported                                   | limits and the subject masks may change, the retention policy may not (10052); a mask overlapping another stream is refused with 10065, one that can match a governed path the maker may not read with 10069, as are a mirror's or a source's origin the maker may not read and a maker without `+w` on the stream's path; a change to the mirror, or a mirror added, is refused with 10055, and dropping the mirror (promotion) as not implemented; Core subscriptions are re-matched |
| `STREAM.INFO`, `NAMES`, `LIST`                        | supported                                   | state counts the stream's own records under its limits; the first sequence is its oldest record kept, the last the partition's last; bytes are the subject streams' stored sizes in the share of their records a reader sees, exact for records of one size; the sequences between the first and the last that hold no record of the stream count as deleted: another stream's records, and the markers that open and close a subject stream, so a new stream's first message takes the sequence after its subject stream's opening marker, sequence 2 on a partition nothing else has written to; the record times are the creation time; the cluster names the process appending the partition as leader and each process that stores it as a replica |
| `STREAM.PURGE`                                        | supported                                   | moves the floor to `seq` or past the end, and answers `purged` with the messages it removed; a purge past the end leaves the stream at 0 messages on every gateway, whatever the partition's other streams append meanwhile; `filter` purges the matching subjects and `keep` leaves that many of their newest records, on a mirror as on any stream; `filter` with `seq` and `keep` without `filter` are refused with 10003, and a purger without `+w` on the stream's path, with 10110; the records stay in the x2 stream for retention to free |
| `STREAM.DELETE`                                       | supported                                   | removes the anchor entry and every entry below it with `path -del -r` as the remover, so the records go with the subject streams, then the row; when the office's answer times out, the answer is an error and the row goes once the office removes the anchor; the remover is judged as `path -del` judges the stream's entry, `+c` on `/nats/stream` and, where the directory is sticky, the entry's owner, and refused with 10050; a stream a mirror reads is refused with 10050, naming the mirror; a stream created again under the name gets a fresh entry |
| atomic batch publish                                  | supported                                   | a stream created with `allow_atomic` takes a batch of messages that share a `Nats-Batch-Id` (at most 64 characters) and carry a contiguous `Nats-Batch-Sequence` from 1; the last, marked `Nats-Batch-Commit: 1` (stored) or `eob` (not), commits the batch, and its ack alone answers the commit, naming the `batch` and the `count`; a non-commit message that named a reply hears an empty ack; a batch on a stream without `allow_atomic` is refused 10174, a gap or repeat 10176, a repeated msg-id 10201, a size past 1000 10199, and an idle batch is abandoned after ten seconds.  A batch spanning several subject streams is stored in one pass but is not one atomic append, since x2 has no append across streams; the advertised server version is 2.12 |
| publish to a captured subject                         | supported                                   | stored as `x2.NatsRecord`, carrying the subject, the reply subject, the Nats-Msg-Id, the body and the canonical headers; with a reply-to, the ack `{"stream","seq"}` follows the record's sequencing; a write refused by the store answers the ack with a JetStream error |
| subjects of one stream                                | capped                                      | a stream holds at most `jsmaxchild` subject streams on each gateway (a topology attribute, 100000 by default; `topo -update -jsmaxchild:<n>` raises it live); a publish to a new subject past the cap is refused `JSStreamStoreFailedF` where nats-server stores it, so a KV bucket or object store past the cap takes no new key |
| `Nats-Expected-Stream`, `Nats-Expected-Last-Sequence` | supported                                   | the cluster checks the stream and the last sequence as it stores the record; a mismatch answers the ack with 10060 or 10071.  On a stream that shares its partition, last_seq and the check follow the partition tail, so an append to another stream fails a publish conditioned on the earlier value, where nats-server accepts it |
| `Nats-Msg-Id`                                         | supported                                   | kept on the record; a retry within `duplicate_window`, through any gateway, is not stored and is acked with the original seq and `duplicate:true` |
| other reserved `Nats-*` headers                       | refused                                     | the reserved names are a closed list, `x2db.natshdr`; one this gateway does not serve, or a `Nats-*` name not in the list, answers the ack with 10003 and stores nothing |
| Core NATS SUB over a captured subject                 | supported                                   | a subscription whose pattern overlaps a stream's reads the stream and receives its records under their rebuilt subjects, with the reply subject each was published with, MSG or HMSG; a stream created after the SUB is reached too |
| `CONSUMER.CREATE`, `DURABLE.CREATE`                   | supported                                   | a durable or ephemeral consumer, pull or push (a `deliver_subject` makes it push); an ephemeral consumer is named by the API subject's token, or by the gateway when the client names it nowhere, and is deleted once it has stood `inactive_threshold` (five seconds when none) with no receiver; a repeated create with the same configuration answers with the consumer; under action `create` a different one is refused with 10148, and otherwise the create updates the consumer in place, as `CONSUMER.UPDATE` does: `ack_wait`, `max_deliver`, `backoff`, `max_ack_pending`, the filter, `headers_only`, `inactive_threshold` and the pull caps change, and a change to any other field is refused with 10012 and nats-server's reason, such as `deliver policy can not be updated`; `deliver_policy` all/new/last/last_per_subject/by_start_sequence/by_start_time, `ack_policy` explicit/all/none, `filter_subject` or `filter_subjects` (several masks that may not overlap; both fields together are refused with 10136, several masks under a filter in the API subject with 10137, overlapping masks with 10138), `ack_wait`, `max_deliver` (zero or below is no limit, read back as -1), `backoff` (each delivery attempt waits its entry, the last entry repeats, and the first entry is the `ack_wait`; a negative entry is refused with 10184, more entries than `max_deliver` with 10116, and more than 100 entries with a bad request, since every delivery reads its wait from the list), `max_batch`, `max_expires` and `max_bytes` (a pull consumer's caps on each request; a `max_expires` under 1ms is refused with 10115), `headers_only` (each record's headers and a `Nats-Msg-Size`, no body); a push consumer carries a `deliver_subject` (delivering to it) and may set `deliver_group` (a queue push consumer), `idle_heartbeat` and `flow_control`, which is accepted and never exercised (no flow control request is sent); a wildcard deliver subject, an unserved policy, and every consumer option under [Restrictions and Limitations](#restrictions-and-limitations) is refused with a clear "not implemented", an idle heartbeat on a pull consumer with 10088, one under 100ms with 10083; on an interest or workqueue stream the maker needs `+w` on the stream's path besides `+r`; on a workqueue stream a pull consumer that acks nothing is refused with 10084, one that does not ack explicitly with 10098, a second unfiltered consumer with 10099, a filter another consumer reaches with 10100, and a policy other than `all` with 10101 |
| `CONSUMER.INFO`, `NAMES`, `LIST`, `DELETE`            | supported                                   | INFO reports the delivered and ack-floor positions, the outstanding, redelivered, waiting and pending counts; DELETE removes the consumer, its cut entry and the entry's link; CREATE and DELETE need `+r` on the stream's path and refuse with 10012 and 10039 |
| `CONSUMER.MSG.NEXT`                                   | supported                                   | a pull for `batch` records to the reply-to, each delivered as MSG (or HMSG with stored headers) whose reply subject is `$JS.ACK.<stream>.<consumer>.<delivered>.<seq>.<consumer seq>.<time>.<pending>`; `expires` ends the wait with the 408 status, `no_wait` drains what is there and ends with 404, and `idle_heartbeat` sends the Idle Heartbeat status to the reply-to each time that long passes with no delivery; a request over one of the consumer's caps is refused with the 409 status naming the cap (`Exceeded MaxRequestBatch of 2`); a request's own `max_bytes` counts each record's subject, ack reply, headers and body, and ends the request once the bytes are spent, or with `409 Message Size Exceeds MaxBytes` when the next record does not fit, which the next request then receives |
| `$JS.ACK` verbs                                       | supported                                   | `+ACK` (or an empty body) acknowledges a delivery and moves the floor, `-NAK` redelivers it now, or once its JSON `delay` passes (capped at a day), `+TERM` (with or without a reason) gives it up without redelivery, `+WPI` restarts the delivery's wait; a delivery unacked past its wait, `ack_wait` or its `backoff` entry, is redelivered |
| the consumer's position                               | a cut entry `/cut/nats/<stream>/<consumer>` | the resume floor, written there once a second, and at once while a double ack (AckSync) waits, within the gateway's budget of 1000 early cuts a second, so it survives a gateway restart; redelivery after a restart is at-least-once, as JetStream is |
| `STREAM.MSG.GET`                                      | supported                                   | by `seq`, or by `last_by_subj` (the newest record of one subject): the stored message with its subject, header block and body; or by `next_by_subj` (the first record at or after `seq` of a subject or a pattern, found by reading the partition forward from `seq`); a sequence the stream does not hold, or a subject with no record, answers 10037 |
| push consumer (`deliver_subject`)                     | supported                                   | the gateway pushes each record to every subscriber on the deliver subject, and to one queue subscription of each queue group on it, as MSG or HMSG with the `$JS.ACK` reply, tracking acks like a pull; a subscriber must hold read on the stream or it is refused and dropped, and a subscriber whose buffer is full misses the record and keeps its connection; with `idle_heartbeat` set, an Idle Heartbeat status goes to the deliver subject after that long with no delivery, to the same subscribers a record reaches (one per queue group, a denied subscriber refused); a `flow_control` is accepted and no flow control request is ever sent, a wildcard deliver subject is refused with 10079, a malformed one with a bad request, and one the stream itself captures with 10081; a `deliver_group` makes it a queue push consumer, delivering each record to one member of that queue group on the deliver subject so the members share the stream, and a plain subscriber to that subject is not served |
| `DIRECT.GET`                                          | supported                                   | `DIRECT.GET.<stream>.<subject>`, or `DIRECT.GET.<stream>` with `last_by_subj`, `next_by_subj` or `seq`: the record as a raw message under `Nats-Stream`, `Nats-Subject`, `Nats-Sequence` and `Nats-Time-Stamp`; the 404 status when there is none, 408 for a request naming none of them |
| KV                                                    | supported                                   | the `nats kv` and nats.go key-value stores as they are built on JetStream: a bucket is the stream `KV_<bucket>`, a key a subject stream in it, a revision the JetStream sequence; `create` and `update` are decided once for the cluster, so two gateways racing on one key agree on the winner; `--history` and `--ttl` hide the records they exclude, and a purge of a key hides its earlier records; a key may contain `/`, which its subject stream's path carries as a dot in the level |
| Object Store                                          | supported                                   | the `nats object` store as built on JetStream: a bucket is the stream `OBJ_<bucket>`, an object its chunks and one meta record; add, put, get, ls and removing the bucket |
| `sealed`, `deny_purge`                                | supported                                   | an update may set either and never clear it, and a create may not seal (10052); a sealed stream refuses publish and purge with 10109, and `deny_purge` refuses a purge with 10110 |
| `CONSUMER.PAUSE`                                      | supported                                   | `pause_until` holds every delivery of the consumer until that time, and an empty body or a past time resumes it; a create may name `pause_until` too, and INFO reports `paused` and `pause_remaining` while the pause holds |
| `STREAM.MSG.DELETE`                                   | refused                                     | 10057: a stream frees records only below a floor, so one record in the middle cannot be removed; a purge to a sequence removes everything below it |

**Publish headers.**  The reserved `Nats-*` names are a closed list,
`x2db.natshdr`.  A `Nats-*` name outside the list, or a reserved one this
gateway does not serve, refuses the publish with 10003 and stores nothing.  A
name that does not start with `Nats-` is a user header, stored on the record and
delivered.

| Header                                                                                                                                                                                                            | Handling |
| ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | -------- |
| `Nats-Msg-Id`                                                                                                                                                                                                     | stored on the record as its msgid; a retry within `duplicate_window`, through any gateway, is acked as a duplicate and not stored |
| `Nats-TTL`                                                                                                                                                                                                        | applied as the record's expiry, after which every JetStream reader passes over the record; a count of seconds or a Go duration such as `1h30m`, `never` for none; a malformed value or one under 1s is refused with 10165, then a stream without `allow_msg_ttl` refuses it with 10166 |
| `Nats-Expected-Stream`                                                                                                                                                                                            | enforced: a publish that would land in another stream is refused (10060) |
| `Nats-Expected-Last-Sequence`                                                                                                                                                                                     | enforced as the record is stored: the publish is stored when the stream's last sequence is the one expected at that moment, or refused (10071), so two publishes with one expectation never both pass; on the first message of an atomic batch it conditions the batch, and on a later one it fails the batch (10164) |
| `Nats-Expected-Last-Subject-Sequence`                                                                                                                                                                             | enforced as the record is stored: the publish is stored after the newest record of its subject, or refused (10071) when that record's sequence is not the one expected, 0 meaning no record |
| `Nats-Rollup: sub`                                                                                                                                                                                                | on a stream with `allow_rollup_hdrs`: stored as the subject's newest record, and the subject's earlier records are hidden from every reader; `all` is refused (10003), any other value with 10111, and a rollup on a stream without the option with 10111 |
| `Nats-Expected-Last-Msg-Id`, `Nats-Expected-Last-Subject-Sequence-Subject`, `Nats-Required-Api-Level`                                                                                                             | recognized but not served: refused (10003) |
| `Nats-Batch-Commit`, `Nats-Batch-Id`, `Nats-Batch-Sequence`, `Nats-Counter-Sources`, `Nats-Incr`, `Nats-Schedule`, `Nats-Schedule-Rollup`, `Nats-Schedule-TTL`, `Nats-Schedule-Target`, `Nats-Schedule-Time-Zone` | the feature is not served: refused (10003) |
| a name not starting with `Nats-`                                                                                                                                                                                  | stored as a user header and delivered |

The remaining reserved names are outbound only: the gateway sets them on a
delivery, a direct-get, or a pull status, and reads none of them inbound --
`Nats-Sequence`, `Nats-Stream`, `Nats-Subject`, `Nats-Time-Stamp`,
`Nats-Last-Sequence`, `Nats-Marker-Reason`, `Nats-Msg-Size`, `Nats-Num-Pending`,
`Nats-UpTo-Sequence`, `Nats-Stream-Source`, `Nats-Stream-Identity`,
`Nats-Response-Type`, `Nats-Schedule-Next`, `Nats-Schedule-Source`,
`Nats-Scheduler`, `Nats-Pending-Messages`, `Nats-Pending-Bytes`,
`Nats-Consumer-Stalled`, `Nats-Last-Consumer`, `Nats-Last-Stream`,
`Nats-Pin-Id`.

**Subject ACL.**  A subject is the dotted spelling of a path.  When the path
has an ancestor entry in the path tree, the rows on the path and its ancestors
decide the subject as they decide a stream there for every other front end:
`+r` admits the SUB, `+w` the PUB, and a JetStream stream's delivery of a
record is judged on the record's subject besides.  A stream standing at the
path holds the subject's records, shared with Kafka, RESP and MQTT; a subject
with no stream is delivered by interest and stored nowhere.  A subject with no
such ancestor is open to every client.  [acl.md](/txt/x2/acl.md#nats-subjects)
says how to grant.

A publish to a subject with no stream reaches the matching subscriptions on
every gateway, so a subscriber's gateway does not matter.  Interest is judged
only for the 503 status, on a gateway with no peers, from what is subscribed
there.  A JetStream sequence is a position on the stream's partition, so the last
sequence moves with every record that the partition takes.  A stream that shares
its partition with a busy stream refuses a `Nats-Expected-Last-Sequence`
publish whenever the other stream wrote in between.  That differs from
nats-server, which compares with the last sequence the stream itself assigned,
so only the stream's own publishes move it.  A publish that carries both
`Nats-Expected-Last-Sequence` and `Nats-Expected-Last-Subject-Sequence` has the
key and the stream's last sequence judged in two separate steps, so two such
publishes on one key can both pass the second check.  The `Nats-Msg-Id`
duplicate window holds across gateways and across a move of the partition to
another node, and it is judged ahead of the `discard: new` limits, as on
nats-server.  A window may not exceed the stream's `max_age`, and a window left
unset is two minutes or `max_age`, whichever is shorter, as on nats-server.
An ephemeral consumer is deleted by the gateway that created or served it, so
one whose client died across that gateway's restart stays until an operator
deletes it.  A stream's `max_age` hides the records past it from every reader
but is not counted by STREAM.INFO, whose count reads no record times.

**Connect Modes**

| Mode                  | Status |
| --------------------- | ------ |
| Unsecured TCP         | supported |
| TLS-secured           | supported |
| Automatic mode select | unsupported |
| WebSocket             | supported |
| WebSocket TLS-secured | supported |

**Authentication/Authorization** — see [the consolidated table](#authentication). NKEY challenge, the NATS user JWT of decentralized auth, and bcrypted token are unsupported; an OIDC issuer's JWT logs in as `auth_token`.

Third-party tools:
- `nats` cli tool - compliant (publish/subscribe commands, with headers)
- `nats.ws` js npm - compliant (publish/subscribe api only, via WebSocket)

#### NATS Protocol Messages
<a href="#nats-protocol-messages"></a>

| Message | Status    | Notes |
| ------- | --------- | ----- |
| INFO    | supported | server_id and server_name are the gateway's proc id; max_payload is the largest body a client may send, the topology's payload allowance less the 320-byte envelope reserve; headers:true, proto:1, jetstream:true |
| CONNECT | supported | user/pass or auth_token authentication; verbose, pedantic and headers honored, verbose and pedantic true when omitted as on nats-server; protocol outside 0..1 and no_responders without headers refused as nats-server refuses them; echo:false withholds a connection's own publishes from its interest deliveries |
| PUB     | supported | a refused publish gets its -ERR alone; a subject with no stream is delivered by interest, to the matching subscriptions on every gateway, and stored nowhere; a request (PUB with reply-to) to such a subject, on a gateway with no peers and nothing here matching, or for a JetStream operation the gateway does not have, answers a no_responders connection with the `NATS/1.0 503` status on its reply-to, `Nats-Subject` naming the subject; the reply-to is stored on the record and delivered with it, so a responder reads where to answer |
| HPUB    | supported | the user's headers are stored with the body as canonical pairs and delivered as HMSG to a subscriber that accepts headers; a header length above the total closes the connection without -ERR, as on nats-server |
| SUB     | supported | a durable subscription on the session; a repeated sid replaces the filter; it reaches the streams matching the subject, now and later, and the publishes with no stream by pattern; a literal subject that names a link reaches the link's target, follows the link when it is moved, and delivers under the subscribed subject, also to a queue subscription, while a wildcard matches the streams under its prefix and follows no link; refused with -ERR alone and no record when a literal subject is denied to the session or every matching stream is, accepted and delivering the permitted streams when a wildcard also covers denied ones; a queue subscription shares its group's one delivery per message |
| UNSUB   | supported | with max_msgs the subscription ends after that many deliveries |
| PING    | supported | never sent; answered with PONG |
| PONG    | supported |  |
| +OK     | supported | after CONNECT, PUB, HPUB, SUB, UNSUB when verbose |
| -ERR    | supported | nats-server's texts: `Authorization Violation`, `invalid client protocol`, `no responders requires headers support`, `Invalid Subject`, `Invalid Publish Subject`, `Unknown Protocol Operation`, `Maximum Payload Violation`, `Permissions Violation for ...` |

---

### MQTT
<a href="#mqtt"></a>
X2GW supports MQTT protocol standardized by OASIS.

| Feature                                              | Status |
| ---------------------------------------------------- | ------ |
| V5                                                   | supported |
| V3.1.1                                               | supported |
| Topic aliases                                        | unsupported |
| Last will message                                    | unsupported |
| Retained messages                                    | unsupported |
| Persistent session record, session idle interval     | supported |
| In-flight QoS 1/2 packet resend on reconnect         | unsupported |
| Subscription resumption on reconnect                 | unsupported: the CONNACK reports no session present |
| Wildcard reaches streams created after the subscribe | supported |
| V5 user properties                                   | carried: a publish's properties are stored as headers and returned to a v5 subscriber, and to a NATS or Kafka reader as that protocol's headers; a v3 subscriber gets none |
| Offline message queuing                              | unsupported |
| Resumption from a different gateway                  | unsupported |

A wildcard subscription also reaches a stream created after it.  A topic filter without a wildcard that names a link reads the link's target, moves when the link is moved, and delivers under the filter's own topic; a wildcard matches the streams under its prefix and follows no link.  A session keeps one delivery per stream and delivery topic, and subscriptions share a delivery only when they select the stream by the same topic, so each subscription receives a record under a topic its own filter matches, and a session subscribed to a link and to a wildcard over its target receives two copies, one under each topic.  A PUBLISH to a link's topic lands in the link's target.  A persistent session outlives its connection for the session-expiry interval, and delivery stops when the connection drops.  A session lives on one gateway, so a client that reconnects to a different gateway finds no session there.

Stream naming convention is different from X2; mapping is supported. Stream name patterns are also supported.

**Publish and Subscribe QoS**

| QoS                                      | Status |
| ---------------------------------------- | ------ |
| 0 "at most once" (PUBLISH)               | supported |
| 1 "at least once" (PUBLISH/PUBACK)       | supported |
| 2 "exactly once" (PUBLISH/PUBREC/PUBREL) | supported |

The gateway keeps no MQTT session state across a reconnect, and every CONNACK
says so with session-present 0.  A subscription's position goes with the
connection.  A subscription brought back would start at each stream's live end, and the messages published
while the client was away would never reach it.  So a CONNECT that names a
session the client left behind finds it emptied: its subscriptions, its unacked
QoS 1/2 deliveries and its pending publishes are gone, whatever CleanSession
says.  The client subscribes again, and session-present 0 tells it that what
was published in the gap did not reach it.  A client that needs the gap reads
the stream from a saved position through a protocol that keeps one, such as a
Kafka consumer group or a JetStream durable consumer.

**Connection Options**

| Option        | Status |
| ------------- | ------ |
| Unsecured TCP | supported |
| TLS-secured   | supported |

**Authentication/Authorization** — see [the consolidated table](#authentication). MQTT credentials travel in CONNECT; the extended CONNECT/AUTH/CONNACK exchange is unsupported.

Third-party tools: `mosquitto_sub`/`mosquitto_pub` cli tools - compliant.

#### MQTT Protocol Messages
<a href="#mqtt-protocol-messages"></a>

| Message                      | Status      | Notes |
| ---------------------------- | ----------- | ----- |
| CONNECT/CONNACK              | supported   | Client_id, user, password, clean_session |
| AUTH                         | unsupported |  |
| SUBSCRIBE/SUBACK             | supported   |  |
| UNSUBSCRIBE/UNSUBACK         | supported   |  |
| PUBLISH/PUBACK,PUBREC,PUBREL | supported   | both sides; PUBACKs and PUBRECs in PUBLISH order |
| PINGREQ/PINGRESP             | supported   |  |
| DISCONNECT                   | supported   |  |

**Sessions and client ids** — a connection must complete CONNECT before it
sends anything else, and any packet arriving ahead of one closes the
connection.  MQTT is offered over a plain socket only; naming it as a WebSocket
subprotocol reaches a gateway that refuses the CONNECT.  
A client id is the name a client reconnects to its session by, and a CONNECT
reaches only a session that the principal now connecting had opened.  It takes
that session over from any connection still holding it, which the gateway
disconnects.  When the id names a session belonging
to somebody else, the gateway answers as though no session existed and the
client is given a fresh one.  That is deliberate: MQTT offers no way to tell a
refusal from an absence, so refusing would tell the client that the name is
taken.  An unauthenticated client resumes nothing at all, because anon is what
every unauthenticated connection presents rather than an identity that can own
a session.  A client that sends no client id is told the name of the session it
received, and that name is not a resume key — only an id the client chose for
itself becomes one.

---

### Redis (RESP)
<a href="#redis-resp-"></a>
X2GW speaks the RESP protocol natively and answers a limited set of Redis
commands.  Like Redis in cluster mode, it offers only database 0, and that
database is the keyed stream of the connection's user: the path that
`user <name> -update -kvstream:<path>` sets, else `/public/imdb`.  An anonymous
connection and a user with no setting use `/public/imdb`.  A keyed stream is
what makes a keyed get and set possible over it, and access is checked on that
stream at each command.  Strings support get, set and del.  Pub/sub is supported, and a channel
name has to be a legal X2 stream name.  A change stream written to
`/public/imdb` is readable by key: every row is keyed by its table and primary
key, and `GET public.vehicle:3` answers with the row's tuple, or nil once the
row is deleted ([samp_geo](/txt/exe/samp_geo/README.md) writes one).

**Connect Options**

| Option        | Status |
| ------------- | ------ |
| Unsecured TCP | supported |
| TLS-secured   | supported |

**Authentication** — see [the consolidated table](#authentication). RESP credentials travel in `HELLO` / `AUTH`. ACL coverage: keys ✓, channels ✓, commands ✗.

Third-party tools: `redis-cli` - compliant.

A client may pipeline: the replies come back in the order the commands were
sent, whether the gateway knows a reply at once or waits for a write's ack or
a key read.  A message a subscription delivers goes out as it arrives, and may
pass a reply still owed.

#### Redis Commands
<a href="#redis-commands"></a>

| Command           | Status    | Notes |
| ----------------- | --------- | ----- |
| HELLO             | supported |  |
| COMMAND           | supported |  |
| ECHO              | supported |  |
| PING              | supported | PONG, or its one argument; a subscribed RESP2 connection gets the same, where Redis sends a pong array |
| PUBLISH           | supported |  |
| SUBSCRIBE         | supported | a durable subscription on the session; a channel subscribed before its stream exists delivers once the stream is created.  A channel that names a link reads the link's target, follows the link when it is moved, and delivers under the channel's own name; PUBLISH to it lands in the target.  A `+` or `#` level in the channel, literal in Redis, acts as an MQTT wildcard: `SUBSCRIBE /public/#` reaches every stream under /public, present and future |
| UNSUBSCRIBE       | supported | with or without channels; replies per channel with the remaining count |
| GET               | supported |  |
| SET               | supported | EX, PX, EXAT and PXAT set the key's expiry: a GET after it answers nil, and retention frees the key |
| (conditional SET) | supported | Accepted, and the key index does not act on it |
| DEL               | supported |  |
| AUTH              | supported |  |
| ACL WHOAMI        | supported |  |
| ACL USERS         | supported | Needs r on `/sys/cap/user`; another caller gets NOPERM |

---

### Postgres logical replication
<a href="#postgres-logical-replication"></a>
X2GW serves Postgres logical replication, so a Postgres database subscribes to
an X2 stream with a stock `CREATE SUBSCRIPTION` and applies it.  The stream is
in the format `x2cdc` writes, typically the change
stream of another Postgres database.  The database the subscriber names is the
stream's path:

```sql
create subscription x2 connection 'host=gw1 port=5432 user=alice password=foo dbname=/cdc/shop'
    publication x2cdc with (create_slot = false, slot_name = x2, copy_data = false);
```

The subscriber must hold the captured tables already, with the same names and
columns.  The gateway sends a transaction once x2cdc has written it whole, in
the stream's order, and the subscriber resumes where it left off after a
restart or an `alter subscription ... disable`.  The publication name is
accepted as given, since the stream is the only publication a database has.

**Connect Options**

| Option        | Status |
| ------------- | ------ |
| Unsecured TCP | supported |
| TLS-secured   | supported on the pg port itself: the client's SSL request switches the connection to TLS, as on a Postgres server.  A gateway with no server certificate refuses the request, and the client continues unencrypted unless its `sslmode` requires TLS |

**Authentication** — see [the consolidated table](#authentication).  The
subscriber sends a cleartext password, encrypted when the connection is TLS; a
wrong one ends the connection.
ACL coverage: the stream ✓.

Third-party tools: a Postgres 16 subscriber.

#### Postgres Commands
<a href="#postgres-commands"></a>

| Command                                    | Status      | Notes |
| ------------------------------------------ | ----------- | ----- |
| IDENTIFY_SYSTEM                            | supported   | the xlogpos is the stream's eof |
| START_REPLICATION ... LOGICAL              | supported   | pgoutput; an LSN is a stream position, the one just past a transaction's end |
| CREATE_REPLICATION_SLOT                    | supported   | answered, and no slot is kept |
| DROP_REPLICATION_SLOT                      | supported   | answered |
| the catalog queries of CREATE SUBSCRIPTION | supported   | the table list is the tables the stream's schema describes |
| `copy_data = true`                         | unsupported | the initial table copy runs SQL the gateway does not answer |
| any other SQL                              | unsupported | refused with SQLSTATE 0A000 |

---

### X2 Native Protocol
<a href="#x2-native-protocol"></a>
X2GW implements its own native protocol for accessing streams.

**Connect Options**

| Option        | Status |
| ------------- | ------ |
| Unsecured TCP | supported |
| TLS-secured   | supported |

**Authentication** — see [the consolidated table](#authentication). X2 native uses the `UGAuthMsg`/`GUAuthMsg` exchange with a mechanism field, and OAUTHBEARER is the one mechanism it accepts: a client presents a token (`x2cli -user <u>`, or `-token <T>` outright) or connects as anon, and the protocol carries no password -- see [auth.md](/txt/x2/auth.md).

Native CLI tools: `x2read`, `x2write`, `x2cli`

The messages of the native protocol, what answers each one, and how each one
fails are in [x2 protocol](/txt/protocol/x2/README.md).

---

### HTTP and WebSocket
<a href="#http-and-websocket"></a>
X2GW implements an HTTP server that answers the REST API under `/api/v1/`,
Prometheus metrics at `/metrics` and the cluster configuration under `/config`.
It serves no files, and a request for any other target answers 404.  The pages
under `www/` are example clients: open one from the checkout, and point it at
the gateway's HTTP port.
Both unsecured HTTP and TLS-secured HTTPS connections are supported.
TLS certificate (mTLS) authentication is supported.

Note that the whole HTTP message including body is sent at once, and must fit the buffer of 1 megabyte size.
Chunked transfer - unsupported. SSE - unsupported.

HTTP connection is upgradeable to WebSocket, which may be a transport layer of any of the supported application protocols. Application protocol is determined using the following methods:
- `Sec-WebSocket-Protocol` header
- `.well-known` URI
- default protocol (nats)

Encapsulation of application protocol in WebSocket frames: binary frames with payload not greater than 125 octets, WebSocket framing does not apply to application messages, payload shall be considered as octet stream - WebSocket frame may contain any part of application message, or several messages as well. Continuation frames are not used.

Potentially any protocol from `x2db.framing` table is available over WebSocket transport, but only NATS is tested.

#### OTLP
<a href="#otlp"></a>

x2gw takes OTLP trace, log and metric exports over OTLP/HTTP (`/v1/traces`, `/v1/logs`,
`/v1/metrics`, over HTTP/1.1 or h2) and OTLP/gRPC (the `Export` call of each signal), on the `otlp` (4318), `otlpgrpc` (4317) and
HTTP ports, and over TLS on the `otlps` port (4319), with a protobuf or JSON body, gzip or
identity, and a bearer token.  An operator's sink row names the stream of each principal, or a
directory holding a stream per signal.  x2gw inflates each export and splits it into
`x2.HeadersMsg` records around protobuf requests that each fit the record limit; a metric too large
for one splits by its data points, and an item (data point) too large for any is counted in
`partial_success`.  A Kafka, MQTT or NATS consumer of the stream reads each record's protobuf request
as the value and its header block as headers.  The answer comes once every record commits, and
follows the OTLP transport contract: a `google.rpc.Status` on each error the route answers,
Retry-After on 429 and 503.  [OTLP ingest](/txt/x2/otlp.md) describes it in full.

#### Prometheus remote_write
<a href="#prometheus-remote_write"></a>

x2gw takes Prometheus remote_write 1.0 at `POST /api/v1/write` on its HTTP ports and the OTLP
ports, with a bearer token, through the OTLP route's sign-in, sink rows and dedup window; a sink
row naming a directory sends it to the directory's stream `prometheus`.  x2gw inflates the
Snappy body and splits the `prometheus.WriteRequest` by series into `x2.HeadersMsg` records,
each a `WriteRequest` of at most the record limit; nothing converts to OTLP.  The answer comes
once every record commits: 204 with no body, a line of text on each refusal, 415 with Accept
or Accept-Encoding to the 2.0 message or an encoding other than snappy, and 503 with
Retry-After on every retryable refusal, 429's included, since Prometheus drops a batch answered
429 by default.  [Prometheus remote_write ingest](/txt/x2/remote_write.md) describes it in full.

### Gateway Flow Control
<a href="#gateway-flow-control"></a>
X2GW adapts to a slow subscriber on every protocol.  It stops reading new messages for a connection whose output buffer is nearly full, and it resumes once the client drains the buffer.  A slow subscriber therefore delays its own deliveries alone.

### Restrictions and Limitations
<a href="#restrictions-and-limitations"></a>
X2GW does not check or respect packet or message size limits for all protocols.

The JetStream front end holds every stream and consumer under the gateway's
ceilings (`x2gw.Jsceiling`), and a request past one is refused:

| Ceiling               | Value |
| --------------------- | ----- |
| unacked deliveries    | 20000 per consumer (`max_ack_pending`) |
| waiting pull requests | 4096 per consumer (409 Exceeded MaxWaiting) |
| subject masks         | 256 per stream or consumer filter |
| consumers             | 1000 per stream, or the stream's lower `max_consumers` |
| sources               | 64 per stream |
| subject streams       | `jsmaxchild` of the topology per stream |
| `duplicate_window`    | at most one day, and at most `max_age` |

`$JS.API.INFO` reports the consumer and unacked-delivery ceilings in `limits`.

A gateway judges the consumer and subject-stream ceilings against the rows it has
applied and the creates it sent within the last five seconds.  Creates sent at once
through several gateways, or answered by the office after five seconds, can pass
them.  The office judges every subject stream minted against its owner's
`maxstream` and the topology's `maxpath`, which bound the total.

The JetStream front end serves the consumer configuration listed under
`CONSUMER.CREATE` above.  The options below are recognized and refused at create
time with a "not implemented" bad request, so a client learns the gateway does
not honor them rather than receiving delivery that silently differs from what it
asked for:

| Consumer option           | What the gateway does instead |
| ------------------------- | ----------------------------- |
| `replay_policy: original` | records are delivered as fast as the reader takes them |
| `rate_limit_bps`          | delivery is not rate-limited |

A stream's `mirror` names its origin, and the mirror holds the origin's
messages at the origin's sequences.  A mirror has no
lag, and it reads the origin's subject streams, so the origin refuses
`STREAM.DELETE` while a mirror reads it (nats-server deletes the origin and
the mirror keeps its copy); delete the mirrors first.  Its own limits,
purges, consumers and retention apply to what it holds.  An origin's purge
does not reach the mirror.  A `Nats-Rollup` record does reach it, as on
nats-server.  `filter_subject`, `opt_start_seq` and `opt_start_time` are
served.  A mirror from a start time holds the origin's messages sequenced at or
after that time, and a mirror from a start sequence holds those at or after
that sequence.  Its counts, its subjects and its consumers' pending counts hold
them alone.  The create finds where the start falls on each subject of the
origin before it answers.  A start time ahead of every message holds what is
published after the create, as on nats-server.  When both are given,
`opt_start_seq` wins, as on nats-server.  A start sequence past the origin's
last sequence plus one counts the messages the origin stores below it after the
create, and delivers none of them.  A purge of a mirror counts
exactly in the same way.  A mirror takes no publish and captures no subject.

A stream's `sources` copy the messages of each origin into the stream's own
sequence, beside the messages published to its own subjects.  A copy carries
`Nats-Stream-Source`, naming the origin, the origin's sequence and the subject
the message had there, in nats-server's format.  `filter_subject`,
`subject_transforms`, `opt_start_seq` and `opt_start_time` are served.  One
gateway copies each source, and resumes after the newest copy when it starts
again.  When that gateway stops, another takes over about four seconds later.  A copy that a
`discard: new` limit refuses waits until the stream has room, and a sealed
stream takes no copy, as on nats-server.  A message whose
`subject_transforms` would move it under another ACL entry than the one that
governs its origin subject is not copied, as a publish so moved is refused
(10077).  STREAM.INFO reports a source's `lag`
and `active` from the gateway that copies it; another gateway reports 0 and
-1.

The create and the update answer nats-server's refusals for a mirror and a
source, with its codes.  These are refused as not implemented (10052): an
`external` origin, a mirror's `subject_transforms`, a mirror of a mirror, a
mirror's `max_age`, `max_bytes` and `max_msgs`, removing a mirror from a stream by update
(nats-server promotes the mirror).  A purge by `filter` with a `seq` is
refused as a bad request (10003), on a mirror as on any stream.  Around a gateway joining or stopping, two gateways
may both copy a source for up to three seconds, so the messages of that window
arrive twice.

A stream's `subject_transform` maps each subject it captures to the subject
the message is stored under, as in `{"src":"orders.*","dest":"o.{{wildcard(1)}}"}`.
Consumers, filters, the subjects listing, MSG.GET and the key-value store all
see the stored subject.  A Core subscriber to the published subject receives
the message as published.  A subject that `src` does not match is stored
unchanged.

A stream's `republish` delivers a copy of each message it stores to Core
subscribers of the subject that `dest` maps the stored subject to.  The copy
carries the message's headers plus `Nats-Stream`, `Nats-Subject`,
`Nats-Sequence`, `Nats-Time-Stamp` and `Nats-Last-Sequence`.  With
`headers_only` it carries no body and adds `Nats-Msg-Size`.  A subscriber
receives the copies of messages stored after it subscribed.

A mapping destination may use `{{wildcard(n)}}`, `$n` and
`{{partition(n,i...)}}`, whose bucket matches nats-server's.  The bucket
count runs from 0 to 2^31-1.  Both options keep the reader set the ACL gives
the stream:

- A copy reaches a subscriber that may read the stream and the subject the
  message was stored under, besides the copy's own subject.
- A subscriber that may not read the stream receives no copies, and its
  subscription stands for the Core messages its subject's grant allows.
- A copy goes only onto a subject that the principal who set the destination
  may publish to.
- A transform refuses a publish whose stored subject another ACL entry
  governs than the published one.
- A transforming stream's publish reaches a Core subscriber only when that
  subscriber may read the stream.

Five things differ from nats-server:

- A copy is delivered and never stored.  So a create or update is refused
  (10052) when the republish destination overlaps another stream's subjects,
  either way round.  The principal who sets the destination needs `+w` on its
  literal prefix.
- A subscriber's read starts slightly behind the stream's end, so a message
  stored just before the SUB can still arrive.
- The first copy of each subject after a subscriber's read starts carries
  `Nats-Last-Sequence: 0`, unless another reader on the gateway already read
  that subject's previous message.  After a purge filtered by subject, a
  rollup or a per-subject limit, a copy can name a message that is gone.
- A transform that moves a publish under another ACL entry is refused with
  10077 at publish time, where nats-server stores it.
- A destination that calls `SplitFromLeft`, `SplitFromRight`, `SliceFromLeft`,
  `SliceFromRight`, `Split`, `Left`, `Right` or `Random` is refused, 10156 for a
  transform and 10052 for a republish, naming the function.

An `interest` or `workqueue` stream removes a record once its consumers have
acked it, and STREAM.INFO, MSG.GET and DIRECT.GET stop finding it.  A consumer
made later never receives a record that every consumer before it had acked.  A
consumer's acks remove records for every reader, as a purge does, so making,
removing, pulling from or acking a consumer of such a stream takes `+w` on its
path besides `+r`; a pull without it hears a 409 status, and an ack without it
is ignored.  Six
things differ from nats-server:

- An ack above a consumer's ack floor is known only to the gateway that took
  it.  A restart of that gateway loses it, and the record is delivered again,
  which is at-least-once.  Another gateway hides the record once the floor
  passes it, within a second.
- A deleted workqueue consumer leaves only its ack floor.  The next consumer
  on its filter delivers again a record it acked above the floor.
- A consumer made on an `interest` stream needs no record published before
  it was made.  It receives such a record while an earlier consumer still
  needs it, and the record goes once they ack it, whether or not the new
  consumer has.
- STREAM.INFO answers only a caller that may read the stream.  It starts each
  consumer of the stream on the gateway asked and waits, up to five seconds,
  until each has read, so its message count leaves out the records the
  consumers acked up to their cut entry's floor, on a gateway that never
  served a consumer too.  Under `interest` the count is exact when the
  consumers share one filter and ack in order.
- An update may not change the retention policy.  nats-server lets a stream
  move between `limits` and `interest`.
- Two gateways that take overlapping workqueue consumer creates at the same
  moment accept both.
