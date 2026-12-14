## Configuring x2ui for your environment
<a href="#configuring-x2ui-for-your-environment"></a>

x2ui is the browser console for an X2 cluster.  All of its configuration
is ssim data under `data/`, edited with `acr` and validated with
`acr -check`.  Two namespaces divide it by when a change takes effect:

- **`x2uidb`** (`data/x2uidb/`) — *runtime*: clusters, endpoints, web
  users.  The gateway loads these at startup and serves them to the SPA
  at `/api/v1/uiconfig`; a change takes effect on gateway restart.
- **`x2uicfg`** (`data/x2uicfg/`) — *build time*: the UI manifest —
  sidebar groups, pages, apps, widgets, field hints.  `amc` projects it
  into `ts/gen/x2uicfg_gen.ts`; a change takes effect after `amc` and an
  SPA rebuild.

Both namespaces, and the page's TypeScript sources, are in the full X2 tree
only.  The SDK ships the built page without them, so there `acr` ignores
their rows and the steps below that edit or rebuild them do not run.  In the
SDK, the `uiconfig` check and the protocol pages apply.

### `x2uidb` structure
<a href="#-x2uidb-structure"></a>

| Table           | One row per                          | Fields |
| --------------- | ------------------------------------ | ------ |
| `cluster`       | topology the console can reach       | `cluster` (an `x2db.topo` key), `wantconnect` (auto-connect), `description` |
| `clusterport`   | endpoint of a cluster                | `clusterport` = `<cluster>/<url>`: one `http://…/api/v1` and one `ws://…/.well-known/x2` row per gateway, same listener |
| `clustertunnel` | ssh tunnel to a non-routable cluster | `sshhost`, `localport`, `remotehost`, `remoteport` (declarative — run the `ssh -L` yourself) |

A cluster is a topology, and `x2topo` writes its `cluster` and
`clusterport` rows with the rest of the allocation.  The endpoints are the
topology's http gateways on the control network.  A topology without one
offers its gateways bound to every interface, named `localhost`, and failing
those its gateways on the client-facing network.  Regenerate the rows after a
change to the topology:

```bash
x2topo -topo:dev1 -rebuild -write
acr x2uidb.clusterport:dev1/%
```

A filesystem carries the cluster of its own topology, so a gateway serves that
one cluster and marks it `wantconnect:Y`.  Verify with
`curl -s http://<gw>:<port>/api/v1/uiconfig`.

### `x2uicfg` structure
<a href="#-x2uicfg-structure"></a>

| Table                      | Purpose |
| -------------------------- | ------- |
| `group` / `page`           | Built-in sidebar categories and their schema-derived pages |
| `app`                      | A pluggable dashboard: one sidebar entry routed to `/app/<app>` |
| `widget`                   | One dashboard tile of an app |
| `launchcmd` / `launchflag` | Commands the `launcher` widget may run: a form of allowlisted flags, or a command line the reader edits |

A custom metrics page is an `app` row plus a `widget` row per tile — no
TypeScript is written.

**`app`**: `app` (name), `label`, `icon`, `sortpos`, `hidden`.  `icon` is
any [Lucide](https://lucide.dev) icon name (`Gauge`, `HeartPulse`,
`CandlestickChart`, …) and appears in the sidebar.

**`widget`**: `widget` = `<app>/<name>`, `app`, `label`, plus a data
source (`cmd` + `query`) and a visualization (`view`):

- `cmd:metric  query:"metric?name=<pattern>"` — cluster metric table,
  `%` wildcards (`metric?name=%.cmt_lag`).
- A chart names no query at all: it carries one `x2uicfg.widgetmetric`
  row per metric it draws, and each row names a metric or an sql-style
  pattern, as the `metric` command reads `name`.  A row also carries the colour its series wears and the
  shape it is drawn in (`line`, `bar`, `stepped`, `spline`).
- `cmd:stream  query:</path>` — follow a stream into a stream view.
- Table commands (`alarm`, `conn`, `proc`, `txn`, `mem`,
  `cmt/storage`, `proc/rss`, …) — one row per object.

The `view` values, and what each pairs with:

| `view`       | Pairs with                                    | Renders |
| ------------ | --------------------------------------------- | ------- |
| `table`      | any table command                             | schema-derived columns |
| `chart`      | one `x2uicfg.widgetmetric` row per series     | time-series chart of every metric those rows match |
| `gauge`      | one `widgetmetric` row                        | a dial per match against the range they share, the twelve largest past twelve |
| `alarmtable` | `x2db.cmd:alarm`                              | alarm table with drill-down |
| `log`        | a running command                             | log tail |
| `orderbook`  | `x2db.cmd:stream`                             | live order log (exchange sample) |
| `benchrun`   | `x2db.cmd:stream` over `report.x2bench` lines | per-batch MB/s vs baseline |
| `workergrid` | same                                          | per-worker sparklines |
| `passstrip`  | same                                          | run MB/s with pass boundaries |
| `heatmap`    | same                                          | test × env baseline matrix |
| `launcher`   | `query:<launchcmd>`                           | the launchcmd's flags as a form, or its command line with the arguments open for editing |

The shipped `x2uicfg.widget` rows are working examples of
every pairing.

### A new app in four rows
<a href="#a-new-app-in-four-rows"></a>

```bash
cat <<EOF | acr -insert -write
x2uicfg.app  app:trading  label:Trading  icon:CandlestickChart  sortpos:40  hidden:N  comment:"Order-flow metrics"
x2uicfg.widget  widget:trading/lag  app:trading  label:"Commit Lag"  cmd:metric  query:"metric?name=%.cmt_lag"  type:table  sortpos:0  hidden:N  comment:""
x2uicfg.widget  widget:trading/recv  app:trading  label:"GW recv"  cmd:metric  query:""  type:chart  sortpos:10  hidden:N  comment:""
x2uicfg.widgetmetric  widgetmetric:trading/recv.%.gw_conn_read_byte  color:""  style:line  sortpos:10  comment:""
x2uicfg.widget  widget:trading/disk  app:trading  label:"Disk %"  cmd:cmt/storage  query:cmt/storage  type:gauge  sortpos:20  hidden:N  comment:""
EOF
acr -check x2uicfg.% -x
amc                      # regenerate ts/gen/x2uicfg_gen.ts
bin/x2ui -prod           # rebuild and serve the SPA
```

The app appears in the sidebar and renders at `/app/trading`; no gateway
restart is needed.  For a deployed environment, ship the rebuilt bundle
the usual way (`x2rel -create -build -upload -node:"<env>.%" -start
-product:x2ui`).

If a plain table over a REST endpoint is enough, use an `x2uicfg.page`
row instead of an app: set `group`, `apimethod` (e.g. `v1.proc.GET`) and
`kind:list`.  The page is a dashboard of one table tile; the reader charts a
column from the table.

### The protocol pages
<a href="#the-protocol-pages"></a>

The dock group Protocols holds one page per gateway protocol a foreign client
speaks: Kafka, NATS and MQTT.
Every tile on them is a shipped view over a platform command, so a page shows
the protocol's objects under the names x2 gives them.  This table says which
line answers what a Kafka UI or a NATS monitor would show.  Most lines are
x2cli commands.  The metric names are what a chart reads, which `metric
<name>` prints in x2cli.  The `-match:` filters and `x2db.jsstream` are queries
of the page only: x2cli rejects them, and `gw -fetch`, `gw -produce` and
`gw -subscription` without the filter list every protocol's rows.

| you are looking for                         | line                                                                                                                                                                                         | how to read it |
| ------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | -------------- |
| Kafka brokers                               | `broker`                                                                                                                                                                                     | the gateways a client is told to dial |
| listeners, connections, bytes in and out    | `gwport %kafka%`, `gwport %nats%`, `gwport %mqtt%`                                                                                                                                           | one row per port; the chart and the stat tiles draw the same ports' `gw_conn_*` metrics: connections held and refused, bytes read and written |
| fetches, produces and congested connections | `%kafka%.gw_conn_fetch`, `%kafka%.gw_conn_produce`, `%kafka%.gw_conn_congested`                                                                                                              | per port, summed over the clients whose session is their own |
| refusals                                    | the chart at `%.n_frame_toobig`, `%.n_produce_toobig`, `%.n_produce_badshape`, `%.n_produce_hold`, plus `%.n_kafka_frame_toobig` on the Kafka page and `%.n_nats_drop_full` on the NATS page | the gateway's trace counters, per process; a frame past the buffer, a produce too large or badly shaped, a publish held at the produce bound, a NATS frame a full out buffer dropped |
| topics                                      | `ls /topic/% -l`                                                                                                                                                                             | a topic is an entry under `/topic`: a stream, a directory of `part-<N>` streams, or a link to either |
| partitions with message and byte counts     | `ls /topic/%/% -l`                                                                                                                                                                           | rows carry the path each topic links to |
| consumer groups                             | `ls /group/%/cut -l`                                                                                                                                                                         | a group is the cut entry `/group/<id>/cut`, and `target` names its cut |
| group members and state                     | `gw -cgrp`                                                                                                                                                                                   | one row per member of each group the gateway coordinates, with the group's state and generation; a group with no member is one row |
| consumer lag                                | `cut`                                                                                                                                                                                        | per partition stream: `entry` is the group's cut entry, `seq` the committed position, `eof` the end, `lag` the difference |
| client connections                          | `conn %kafka%`, `conn %nats%`, `conn %mqtt%`                                                                                                                                                 | a connection id carries the port it came in on |
| the flow of messages                        | the dataflow tile at `conn %/kafka-%`, `conn %/nats-%`, `conn %/mqtt-%`                                                                                                                      | one band per client of the protocol, with its gateway; the view draws sixteen bands and says how many matched |
| requests in flight                          | `gw -fetch -match:conn:%kafka%`, `gw -produce -match:conn:%kafka%`                                                                                                                           | a row names the connection that asked, and the port in its id says the protocol |
| NATS and MQTT subscriptions                 | `gw -subscription -match:conn:%nats%`, `gw -subscription -match:conn:%mqtt%`                                                                                                                 | one row per subscription: the filter, the queue group, the streams it matched and the records it delivered; `gw -fetch` lists the fetch each matched stream holds open |
| MQTT topics                                 | the streams tile at `/`                                                                                                                                                                      | the topic `a/b` is the stream `/a/b` |
| NATS subjects                               | the streams tile at `/`                                                                                                                                                                      | the subject `a.b` is the stream `/a/b` when one stands there; a subject with no stream is delivered and stored nowhere |
| JetStream streams                           | `x2db.jsstream`                                                                                                                                                                              | the replicated rows, drawn from the watched copy |
| JetStream consumers                         | `gw -jsconsumer`                                                                                                                                                                             | the live positions: the last delivery and the ack floor as JetStream sequences, and the pending, ack pending, waiting and redelivered counts |
| messages a JetStream stream holds           | `stream /nats/stream/%%`                                                                                                                                                                     | one row per captured subject |
| messages                                    | the streams tile at `/topic/` or `/nats/`                                                                                                                                                    | walk to a stream to read it, or open any row naming a path and follow Read messages |

Four actions are on the pages.  The `+` on a topics or subjects table makes a
path: give a link target and a partition count to make a Kafka topic with
several partitions, which has to be a link.  Open a link row and press Unlink to
remove a topic; the streams it pointed at stay.  Open a connection row and press
Kill to close it.  The `+` on the streams tile publishes a message to the stream
it stands at.  Each of these runs as the signed-in principal, and the shared `ui`
identity may only read, so sign in first, on the Connect page or through the
cluster's IdP when its issuer names a console client (`oidc -client`).

### Reference
<a href="#reference"></a>

In the full X2 tree, per-table field documentation lives in
`txt/ssimdb/x2uidb/` and `txt/ssimdb/x2uicfg/`; the SPA's internal
architecture is described in `txt/ts/x2ui/architecture.md`, and the launcher
in `txt/exe/x2ui/README.md`.
