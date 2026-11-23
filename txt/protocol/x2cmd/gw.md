## gw - Report the client traffic the gateways carry


### Syntax
<a href="#syntax"></a>
```usage
gw: Report the client traffic the gateways carry
Usage: gw
    OPTION         TYPE  DFLT  COMMENT
    -n                         Show numeric output (default: human-readable)
    -ssim                      Print raw ssim tuples instead of a table
    -help                      Display help and exit; alias -h
    -u                         Use unreliable channel (debugging)
    -count                     Show line count
    -v                         Verbose output
    -produce                   (select) Show produce requests
    -fetch                     (select) Show fetch requests
    -subscription              (select) Show the MQTT and NATS subscriptions
    -cgrp                      (select) Show Kafka consumer groups this gateway coordinates, one row per member
    -jsconsumer                (select) Show JetStream consumers with their delivery and ack counts
```

### Description
<a href="#description"></a>

`gw` reports what the gateway is doing.  The gateway is where clients attach, so
its counters are the cluster's view of client traffic rather than of internal
flow.

`-produce` lists the publish requests in flight and `-fetch` the reads, each with
the stream it names, how far it has got, and the connection whose session made
it.  A connection id carries the port it came in on, so `conn:%kafka%` picks one
protocol's requests.  A request that stays in either listing is one that is not
completing, and the stream it names is where to look next.

`-subscription` lists the MQTT and NATS subscriptions, one row each with the
connection that holds it, its filter, the queue group it named, the streams it
matched and the records it delivered.  `-cgrp` lists the Kafka consumer groups
this gateway coordinates, one row per member carrying the group's state and
generation, and one row for a group with no member.  `-jsconsumer` lists the
JetStream consumers with what CONSUMER.INFO reports: the last delivery and the
ack floor as JetStream sequences, and the pending, ack pending, waiting and
redelivered counts.  A subscription row is listed to its session's owner and to
a caller holding read on `/sys/cap/conn`; a group or consumer row to a caller who
may see its directory or its stream.

Some fetches are the gateway's own.  They sit on a session keyed by the
gateway's proc id and `@gw`, which holds no connection.  The session count
includes it.  The gateway reads each transit stream `/sys/nats/transit/<node>`
and `/sys/nats/queue` for its whole life.  It also reads each stream that a
queue group has a taker of here, while the takers last.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `gw`.

### REST endpoint
<a href="#rest-endpoint"></a>
`gw` is answered by every process matching `x2gw-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field        | Type   | Default | Comment |
| ------------ | ------ | ------- | ------- |
| produce      | `bool` |         | (select) Show produce requests |
| fetch        | `bool` |         | (select) Show fetch requests |
| subscription | `bool` |         | (select) Show the MQTT and NATS subscriptions |
| cgrp         | `bool` |         | (select) Show Kafka consumer groups this gateway coordinates, one row per member |
| jsconsumer   | `bool` |         | (select) Show JetStream consumers with their delivery and ack counts |

#### GET /api/v1/gw
<a href="#get-api-v1-gw"></a>

Report the client traffic the gateways carry

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/gw
```

**Response** (`x2rest.Gw`):

| Field      | Type     | Default | Comment |
| ---------- | -------- | ------- | ------- |
| from       | `string` |         | source process |
| n_conn     | `u64`    |         | open connections |
| n_session  | `u64`    |         | active sessions |
| n_fetch    | `u64`    |         | in-flight fetch requests |
| n_produce  | `u64`    |         | in-flight produce requests |
| read_msg   | `u64`    |         | messages read from clients (rollup) |
| write_msg  | `u64`    |         | messages written to clients (rollup) |
| read_byte  | `u64`    |         | bytes read from clients (rollup) |
| write_byte | `u64`    |         | bytes written to clients (rollup) |

#### GET /api/v1/gw/cgrp
<a href="#get-api-v1-gw-cgrp"></a>

Report the client traffic the gateways carry

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/gw/cgrp
```

**Response** (`x2rest.Cgrp`):

| Field         | Type     | Default | Comment |
| ------------- | -------- | ------- | ------- |
| from          | `string` |         | source process |
| cgrp          | `string` |         | group id |
| state         | `string` |         | Stable, PreparingRebalance, CompletingRebalance or Empty |
| generation    | `i32`    |         | generation id, bumped by every rebalance |
| protocol_type | `string` |         | the protocol type the members joined with, normally consumer |
| member        | `string` |         | member id; empty on the one row of a group with no member |
| client_id     | `string` |         | the client id the member joined with |
| client_host   | `string` |         | the host the member joined from |
| conn          | `string` |         | the member's connection |
| leader        | `bool`   |         | Y on the member that assigns partitions |

#### GET /api/v1/gw/fetch
<a href="#get-api-v1-gw-fetch"></a>

Report the client traffic the gateways carry

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/gw/fetch
```

**Response** (`x2rest.Fetch`):

| Field       | Type     | Default | Comment |
| ----------- | -------- | ------- | ------- |
| from        | `string` |         | source process |
| stream      | `string` |         | stream path |
| id          | `string` |         | stream id |
| req         | `string` |         | request id |
| beg         | `string` |         | begin sequence |
| end         | `string` |         | end sequence |
| n_send      | `u64`    |         |  |
| n_resume    | `u64`    |         |  |
| n_fetch_msg | `u64`    |         | records buffered for outflow (zs_fetch_msg) |
| conn        | `string` |         | the connection whose session holds the fetch; empty for the gateway's own |

#### GET /api/v1/gw/jsconsumer
<a href="#get-api-v1-gw-jsconsumer"></a>

Report the client traffic the gateways carry

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/gw/jsconsumer
```

**Response** (`x2rest.Jsconsumer`):

| Field         | Type     | Default | Comment |
| ------------- | -------- | ------- | ------- |
| from          | `string` |         | source process |
| jsconsumer    | `string` |         | consumer key, <stream>.<name> |
| jsstream      | `string` |         | the stream the consumer reads |
| delivered     | `u64`    |         | JetStream sequence of the last delivery; 0 before the first |
| consumer_seq  | `u64`    |         | deliveries made |
| ack_floor     | `u64`    |         | JetStream sequence below which every record is acked |
| n_pending     | `u64`    |         | records in the stream not yet delivered |
| n_ack_pending | `u64`    |         | deliveries awaiting an ack |
| n_waiting     | `u64`    |         | pull requests waiting for records |
| n_redeliver   | `u64`    |         | outstanding deliveries made more than once |

#### GET /api/v1/gw/produce
<a href="#get-api-v1-gw-produce"></a>

Report the client traffic the gateways carry

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/gw/produce
```

**Response** (`x2rest.Produce`):

| Field             | Type     | Default | Comment |
| ----------------- | -------- | ------- | ------- |
| from              | `string` |         | source process |
| request_id        | `string` |         | request id |
| origin_request_id | `string` |         | origin request id |
| stream_id         | `string` |         | stream id |
| tgt_stream        | `string` |         | target stream name |
| data              | `string` |         | data size |
| sent              | `string` |         | sent Y/N |
| tstamp            | `string` |         | timestamp |
| msg               | `string` |         | message preview |
| conn              | `string` |         | the connection whose session queued the produce |
| state             | `string` |         | produce state: queued, sent, expired, or a query's |

#### GET /api/v1/gw/subscription
<a href="#get-api-v1-gw-subscription"></a>

Report the client traffic the gateways carry

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/gw/subscription
```

**Response** (`x2rest.Subscription`):

| Field        | Type     | Default | Comment |
| ------------ | -------- | ------- | ------- |
| from         | `string` |         | source process |
| conn         | `string` |         | the connection that subscribed |
| session      | `string` |         | the session the subscription belongs to |
| topic_filter | `string` |         | the filter in stream-name space: an MQTT topic filter, or a NATS subject rewritten |
| qos          | `u32`    |         | MQTT: granted QoS; 0 for NATS |
| qgroup       | `string` |         | NATS: the queue group named, empty when none |
| n_fetch      | `u64`    |         | fetches the subscription holds, one per stream; 0 for a queue-group member, whose group holds them |
| n_deliver    | `u64`    |         | NATS: records written to the client |
| n_denied     | `u64`    |         | streams the filter reached that the session may not read |
