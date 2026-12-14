## Moving a Kafka app to X2
<a href="#moving-a-kafka-app-to-x2"></a>

A Kafka app talks to X2 without a code change.  An X2 gateway answers the Kafka
protocol, so the app points `bootstrap.servers` at a gateway and keeps the rest
of its config.  This guide takes an app across: you give it the same topics,
check its config against what the gateway supports, and confirm that its
consumer groups work.  It uses kcat against a local X2 started as
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.

### Pointing the app at a gateway
<a href="#pointing-the-app-at-a-gateway"></a>

Every data gateway speaks Kafka on a port of its own; a node's control gateway,
where there is one, does not.  A local X2 prints its first gateway's Kafka
address:

```
$ KAFKA=$(x2cfg -gw:kafka-0)
$ echo $KAFKA
127.0.0.1:16005
```

Use that as `bootstrap.servers`.  Any gateway serves any topic, so a cluster's
list of gateways works the way a list of brokers does.

### Making the topics
<a href="#making-the-topics"></a>

A Kafka topic is a path under `/topic`.  A topic with one partition is a stream
at `/topic/<name>`.  A topic with several partitions is a directory of streams,
one per partition, at that path or linked from it.  Make the directory with as
many partitions as the topic has in Kafka, and link the topic to it:

```
$ x2cli <<'EOF'
path /public/orders -create -npart:3
path /topic/orders -create -linkto:/public/orders
EOF
$ kcat -b $KAFKA -L -t orders
Metadata for orders (from broker 1: 127.0.0.1:16005/1):
 1 brokers:
  broker 1 at 127.0.0.1:16005 (controller)
 1 topics:
  topic "orders" with 3 partitions:
    partition 0, leader 1, replicas: 1, isrs: 1
    partition 1, leader 1, replicas: 1, isrs: 1
    partition 2, leader 1, replicas: 1, isrs: 1
```

A client reads and writes a linked topic under the rules of the link's target,
so fence a team's topics where their streams live
([Securing a cluster](/txt/x2sdk/guides/security.md#a-team-s-directory)).
The partition count is read once, when the link is made.  A producer can also
ask for a topic to be created on first use, and that topic gets one partition,
so make a topic yourself when its partition count matters.

### Producing and consuming
<a href="#producing-and-consuming"></a>

Produce and consume as you would against Kafka.  Keys pick the partition, and a
consumer group commits its offsets:

```
$ printf 'acme:order-1\nglobex:order-2\nacme:order-3\n' | kcat -b $KAFKA -t orders -P -K:
$ kcat -b $KAFKA -G billing orders -o beginning -e -f '%k %s p%p o%o\n'
acme order-1 p2 o0
acme order-3 p2 o1
globex order-2 p1 o0
```

Both `acme` orders went to one partition, in the order they were produced.  The
group `billing` is now a directory under `/group`, and its committed offsets are
a cut, X2's record of a reader's place in each stream
([consumer offsets](/txt/x2/protocols.md#consumer-offsets)):

```
$ x2cli <<< "ls /group"
from       flags  path            target  owner  comment
x2mon-0-0  dr     /group/billing          root
```

### Checking the app's config
<a href="#checking-the-app-s-config"></a>

Most producer and consumer settings work unchanged: keys, serializers, consumer
groups, `auto.offset.reset`, record headers, the idempotent producer and every
`acks` level.  A few need a look.

- Transactions are not supported.  A producer with `transactional.id` set fails
  at `initTransactions` with "Transactional Id authorization failed".  A producer
  with `enable.idempotence` alone works.
- Compressed batches are accepted in gzip, snappy, lz4 and zstd.  The stream
  stores a batch that with its records' keys fits `maxpayload` as the producer
  sent it, a Kafka consumer fetches it so, and every other reader gets the
  records decompressed.  It stores a larger batch one record per Kafka record,
  decompressed.  librdkafka's `batch.size` is 1000000 bytes by default, so a
  cluster that keeps its producers' compression sets `maxpayload` above it, as
  the samples whose name ends in p do.
- SASL works with PLAIN, SCRAM-SHA-256 and SCRAM-SHA-512.
- `acks=1` is answered once the cluster has put the batch in order on one node.
  `acks=all` waits until a second node holds it, so losing one node loses
  nothing that `acks=all` confirmed.

[The Kafka section of supported protocols](/txt/x2/protocols.md#kafka) lists
every supported request and its versions, and every exception.

### Moving the data
<a href="#moving-the-data"></a>

The topics start empty on X2.  Records already in Kafka stay there, and a
consumer group's offsets do not carry over: a group that is new to X2 starts at
`auto.offset.reset`.  Plan the switch the way you would plan a move to a new
Kafka cluster.

Coming soon: Kafka Connect.

### What the app gains
<a href="#what-the-app-gains"></a>

Once the app's data is on X2, other programs can use it without going through
Kafka.  The partitions are ordinary streams, so `x2read` reads them, and so do
NATS, MQTT and the X2 client libraries:

```
$ x2read -q '/public/orders/part-2@0..'
acme:order-1
acme:order-3
```

The read follows the stream, so stop it with Ctrl-C.  The X2 API also offers
what Kafka does not, such as reading a key's history by key and checkpointing a
reader's state with its position.  [How X2 thinks](/txt/x2/how-x2-thinks.md)
covers the model, and the [chat tutorials](/txt/x2sdk/getting-started.md)
start a program on the X2 API.
