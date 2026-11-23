## x2rest - X2 REST interface


### Endpoints outside the table
<a href="#endpoints-outside-the-table"></a>

Three URLs the gateway serves are not `x2db.apimethod` rows, because none of them
runs a command whose answer is a set of records.

`GET /metrics` returns every metric of the cluster in Prometheus exposition
format, and it is the URL a scraper is pointed at.  The `prometheus`
command produces the same text, and the endpoint keeps its conventional path so a
scrape configuration written against any other exporter works unchanged.

`GET /config` and `GET /config/<key>` return the cluster's key-value store as plain
text, one entry per line.  A bare `/config` returns every entry; a suffix
selects by key.

`/api/v1/stream/<name>` addresses a stream by its path.  A `POST` publishes its
body as one record.  A `GET` reads a range of records and returns one JSON
object per line, with the record's position, key and value:

```bash
curl -s 'http://<gateway>:<httpport>/api/v1/stream/public/anon?beg=1&end=3'
{"seq":1,"key":"","value":"banana"}
{"seq":2,"key":"","value":"cherry"}
```

`beg` defaults to the first record and `end` to the end of the stream.  Both are
positions, `end` is exclusive, and an `end` past the stream's end reads to the end
as it stands when the request arrives, so the answer is always finite.  A GET
takes read on the stream, and a POST takes write.  A key or value that is not
valid UTF-8 has each bad byte replaced with U+FFFD, so every line parses and a
binary value reaches the client altered.

A command endpoint runs its command once per request, with each URL query
parameter as an option.  A GET may only read, so the gateway answers 405 to a GET
whose parameters name an option that changes the cluster, such as `update`.  An
edit travels as a command from x2cli or x2ui.

A request may also upgrade to HTTP/2 over cleartext, which is an upgrade of the
connection rather than an endpoint of its own.

### API Methods
<a href="#api-methods"></a>
Only an endpoint listed in `x2db.apimethod` is exposed.  Each one runs the command named beside it, and that command's page carries its parameters, its response fields and a curl line.

| Endpoint                      | Command                                             | Response                                  | Comment |
| ----------------------------- | --------------------------------------------------- | ----------------------------------------- | ------- |
| `GET /api/v1/acl`             | [x2cmd.acl](/txt/protocol/x2cmd/acl.md)             | `x2rest.Acl`                              | Show and change who may read, write and create under each path |
| `GET /api/v1/alarm`           | [x2cmd.alarm](/txt/protocol/x2cmd/alarm.md)         | [x2db.Alarm](/txt/ssimdb/x2db/README.md)  | Show the fault conditions observed on the cluster's objects |
| `GET /api/v1/appmsg`          | [x2cmd.appmsg](/txt/protocol/x2cmd/appmsg.md)       | [x2db.Appmsg](/txt/ssimdb/x2db/README.md) | Give an app's openacr layout a type number of the cluster |
| `POST /api/v1/appmsg`         | [x2cmd.appmsg](/txt/protocol/x2cmd/appmsg.md)       | [x2db.Appmsg](/txt/ssimdb/x2db/README.md) | Give an app's openacr layout a type number of the cluster |
| `GET /api/v1/broker`          | [x2cmd.broker](/txt/protocol/x2cmd/broker.md)       | `x2rest.Broker`                           | List the gateway ports a Kafka client discovers |
| `GET /api/v1/cluster`         | [x2cmd.cluster](/txt/protocol/x2cmd/cluster.md)     | `x2rest.Cluster`                          | Show the cluster's identity, nickname and build signatures |
| `GET /api/v1/cmt`             | [x2cmd.cmt](/txt/protocol/x2cmd/cmt.md)             | `x2rest.Cmt`                              | Report what the committers store, serve and answer |
| `GET /api/v1/cmt/cursor`      | [x2cmd.cmt](/txt/protocol/x2cmd/cmt.md)             | `x2rest.Cmtcursor`                        | Report what the committers store, serve and answer |
| `GET /api/v1/cmt/hold`        | [x2cmd.cmt](/txt/protocol/x2cmd/cmt.md)             | `x2rest.Hold`                             | Report what the committers store, serve and answer |
| `GET /api/v1/cmt/kvstat`      | [x2cmd.cmt](/txt/protocol/x2cmd/cmt.md)             | `x2rest.Kvstat`                           | Report what the committers store, serve and answer |
| `GET /api/v1/cmt/lststat`     | [x2cmd.cmt](/txt/protocol/x2cmd/cmt.md)             | `x2rest.Lststat`                          | Report what the committers store, serve and answer |
| `GET /api/v1/cmt/part`        | [x2cmd.cmt](/txt/protocol/x2cmd/cmt.md)             | `x2rest.Commit`                           | Report what the committers store, serve and answer |
| `GET /api/v1/conn`            | [x2cmd.conn](/txt/protocol/x2cmd/conn.md)           | `x2rest.Conn`                             | List the sockets clients hold on the gateways, and their traffic |
| `GET /api/v1/conn/stats`      | [x2cmd.conn](/txt/protocol/x2cmd/conn.md)           | `x2rest.Connstat`                         | List the sockets clients hold on the gateways, and their traffic |
| `GET /api/v1/core`            | [x2cmd.core](/txt/protocol/x2cmd/core.md)           | `x2rest.Core`                             | List every node's CPU cores and the state of each |
| `GET /api/v1/cut`             | [x2cmd.cut](/txt/protocol/x2cmd/cut.md)             | `x2rest.Hold`                             | Show saved stream positions |
| `GET /api/v1/disk`            | [x2cmd.disk](/txt/protocol/x2cmd/disk.md)           | `x2rest.Disk`                             | List every node's block devices and what each holds |
| `GET /api/v1/grp`             | [x2cmd.grp](/txt/protocol/x2cmd/grp.md)             | `x2rest.Grp`                              | List the multicast and shared-memory rings, and their traffic |
| `GET /api/v1/grp/member`      | [x2cmd.grp](/txt/protocol/x2cmd/grp.md)             | `x2rest.Grpmember`                        | List the multicast and shared-memory rings, and their traffic |
| `GET /api/v1/gw`              | [x2cmd.gw](/txt/protocol/x2cmd/gw.md)               | `x2rest.Gw`                               | Report the client traffic the gateways carry |
| `GET /api/v1/gw/cgrp`         | [x2cmd.gw](/txt/protocol/x2cmd/gw.md)               | `x2rest.Cgrp`                             | Report the client traffic the gateways carry |
| `GET /api/v1/gw/fetch`        | [x2cmd.gw](/txt/protocol/x2cmd/gw.md)               | `x2rest.Fetch`                            | Report the client traffic the gateways carry |
| `GET /api/v1/gw/jsconsumer`   | [x2cmd.gw](/txt/protocol/x2cmd/gw.md)               | `x2rest.Jsconsumer`                       | Report the client traffic the gateways carry |
| `GET /api/v1/gw/produce`      | [x2cmd.gw](/txt/protocol/x2cmd/gw.md)               | `x2rest.Produce`                          | Report the client traffic the gateways carry |
| `GET /api/v1/gw/subscription` | [x2cmd.gw](/txt/protocol/x2cmd/gw.md)               | `x2rest.Subscription`                     | Report the client traffic the gateways carry |
| `GET /api/v1/gwport`          | [x2cmd.gwport](/txt/protocol/x2cmd/gwport.md)       | `x2rest.Gwport`                           | List the ports each gateway listens on, and their protocols |
| `GET /api/v1/help`            | [x2cmd.help](/txt/protocol/x2cmd/help.md)           | `x2rest.Help`                             | Available commands |
| `GET /api/v1/index`           | [x2cmd.index](/txt/protocol/x2cmd/index.md)         | `x2rest.Index`                            | Declare and list lookups of a stream's records by a value |
| `POST /api/v1/index`          | [x2cmd.index](/txt/protocol/x2cmd/index.md)         |                                           | Declare and list lookups of a stream's records by a value |
| `GET /api/v1/intf`            | [x2cmd.intf](/txt/protocol/x2cmd/intf.md)           | `x2rest.Nodeintf`                         | Show every node's network devices and their fabric attachment |
| `GET /api/v1/intf/mc`         | [x2cmd.intf](/txt/protocol/x2cmd/intf.md)           | `x2rest.Intfmc`                           | Show every node's network devices and their fabric attachment |
| `GET /api/v1/intf/rxq`        | [x2cmd.intf](/txt/protocol/x2cmd/intf.md)           | `x2rest.Rxq`                              | Show every node's network devices and their fabric attachment |
| `GET /api/v1/intf/uc`         | [x2cmd.intf](/txt/protocol/x2cmd/intf.md)           | `x2rest.Intfuc`                           | Show every node's network devices and their fabric attachment |
| `POST /api/v1/jsstream`       | [x2cmd.jsstream](/txt/protocol/x2cmd/jsstream.md)   | `x2rest.Jsstream`                         | Purge or delete a JetStream stream, as the NATS API would |
| `GET /api/v1/ls`              | [x2cmd.ls](/txt/protocol/x2cmd/ls.md)               | `x2rest.Pathname`                         | Directory entries |
| `GET /api/v1/metric`          | [x2cmd.metric](/txt/protocol/x2cmd/metric.md)       | `x2rest.Metric`                           | Show the counters and gauges every process publishes |
| `GET /api/v1/msgschema`       | [x2cmd.msgschema](/txt/protocol/x2cmd/msgschema.md) |                                           | Message layout tables of this gateway's build |
| `GET /api/v1/node`            | [x2cmd.node](/txt/protocol/x2cmd/node.md)           | `x2rest.Node`                             | Show the machines the cluster runs on, and take one out of service |
| `GET /api/v1/part`            | [x2cmd.part](/txt/protocol/x2cmd/part.md)           | `x2rest.Part`                             | Show each unit of ordering and storage: its appender and state |
| `POST /api/v1/path`           | [x2cmd.path](/txt/protocol/x2cmd/path.md)           |                                           | Create, remove and annotate entries in the cluster's tree |
| `GET /api/v1/perf`            | [x2cmd.perf](/txt/protocol/x2cmd/perf.md)           | `x2rest.Perf`                             | Show the rate and backlog at each processing stage |
| `GET /api/v1/proc`            | [x2cmd.proc](/txt/protocol/x2cmd/proc.md)           | `x2rest.Proc`                             | Show every process the cluster runs, and start, stop or kill one |
| `GET /api/v1/pub`             | [x2cmd.pub](/txt/protocol/x2cmd/pub.md)             | `x2rest.Pub`                              | List the writes not yet committed by enough committers |
| `GET /api/v1/role`            | [x2cmd.role](/txt/protocol/x2cmd/role.md)           | `x2rest.Role`                             | List and create the principals other principals belong to |
| `GET /api/v1/runlevel`        | [x2cmd.runlevel](/txt/protocol/x2cmd/runlevel.md)   | `x2rest.Runlevel`                         | Show and set the level of service the cluster is driven to |
| `POST /api/v1/runlevel`       | [x2cmd.runlevel](/txt/protocol/x2cmd/runlevel.md)   | `x2rest.Runlevel`                         | Show and set the level of service the cluster is driven to |
| `GET /api/v1/session`         | [x2cmd.session](/txt/protocol/x2cmd/session.md)     | `x2rest.Session`                          | Show who a socket authenticated as, and the state behind it |
| `GET /api/v1/shm`             | [x2cmd.shm](/txt/protocol/x2cmd/shm.md)             | `x2rest.Shm`                              | Show the rings processes on one node exchange messages through |
| `GET /api/v1/storage`         | [x2cmd.storage](/txt/protocol/x2cmd/storage.md)     | `x2rest.Storage`                          | Show the places committers write to, and drain one |
| `GET /api/v1/stream`          | [x2cmd.stream](/txt/protocol/x2cmd/stream.md)       | `x2rest.Stream`                           | List the message logs: their size, partition and members |
| `POST /api/v1/stream`         |                                                     |                                           | List the message logs: their size, partition and members |
| `GET /api/v1/table`           | [x2cmd.table](/txt/protocol/x2cmd/table.md)         | `x2rest.Table`                            | Count the records a process holds in memory, by kind |
| `GET /api/v1/token`           | [x2cmd.token](/txt/protocol/x2cmd/token.md)         | `x2rest.Token`                            | List, mint and revoke the bearer credentials programs sign in with |
| `GET /api/v1/topo`            | [x2cmd.topo](/txt/protocol/x2cmd/topo.md)           | `x2rest.Topoattr`                         | Show the cluster's configuration, and change what may change live |
| `GET /api/v1/trace`           | [x2cmd.trace](/txt/protocol/x2cmd/trace.md)         | `x2rest.Trace`                            | Turn a process's diagnostic categories on and off, and list them |
| `PUT /api/v1/trace`           | [x2cmd.trace](/txt/protocol/x2cmd/trace.md)         | `x2rest.Trace`                            | Turn a process's diagnostic categories on and off, and list them |
| `GET /api/v1/txn`             | [x2cmd.txn](/txt/protocol/x2cmd/txn.md)             | `x2rest.Txn`                              | Report each node's message cache: protected band, delivery, refill |
| `GET /api/v1/txn/board`       | [x2cmd.txn](/txt/protocol/x2cmd/txn.md)             | `x2rest.Txnboard`                         | Report each node's message cache: protected band, delivery, refill |
| `GET /api/v1/txn/cursor`      | [x2cmd.txn](/txt/protocol/x2cmd/txn.md)             | `x2rest.Txncursor`                        | Report each node's message cache: protected band, delivery, refill |
| `GET /api/v1/txn/dedup`       | [x2cmd.txn](/txt/protocol/x2cmd/txn.md)             | `x2rest.Txndedup`                         | Report each node's message cache: protected band, delivery, refill |
| `GET /api/v1/txn/ledger`      | [x2cmd.txn](/txt/protocol/x2cmd/txn.md)             | `x2rest.Txnledger`                        | Report each node's message cache: protected band, delivery, refill |
| `GET /api/v1/txn/serve`       | [x2cmd.txn](/txt/protocol/x2cmd/txn.md)             | `x2rest.Txnserve`                         | Report each node's message cache: protected band, delivery, refill |
| `GET /api/v1/txn/streamcache` | [x2cmd.txn](/txt/protocol/x2cmd/txn.md)             | `x2rest.Txnstream`                        | Report each node's message cache: protected band, delivery, refill |
| `GET /api/v1/uiconfig`        | [x2cmd.uiconfig](/txt/protocol/x2cmd/uiconfig.md)   |                                           | Return the clusters and ports the web interface starts from |
| `GET /api/v1/uiwidget`        | [x2cmd.uiwidget](/txt/protocol/x2cmd/uiwidget.md)   |                                           | Return the views a widget can take, their flags, and the widgets x2ui ships |
| `GET /api/v1/user`            | [x2cmd.user](/txt/protocol/x2cmd/user.md)           | `x2rest.User`                             | List, create and change the principals that sign in |
| `GET /api/v1/userproc`        | [x2cmd.userproc](/txt/protocol/x2cmd/userproc.md)   | `x2rest.Userproc`                         | Run a program on a user's behalf, and keep it running |
