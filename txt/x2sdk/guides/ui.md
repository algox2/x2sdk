## Serving and using the UI
<a href="#serving-and-using-the-ui"></a>

X2's UI is a web page that shows an instance's streams, its nodes and its
traffic.  `x2ui` serves the page for one instance.  It reads the instance's
gateways from `x2cfg`, starts nginx on port 3000, and nginx serves the page
and relays the page's requests to the gateways.  The terminal that started
the page shows a sign-in link, `http://localhost:3000/#token=<token>`, and the
page opened at it signs in as the instance's `ui` user.

This guide serves the page, signs in, lists every entry of the dock with the
command that prints the same rows, walks through the jobs the page does, and
connects an AI client to the cluster through the page.  It serves for a person
and for an AI agent alike: each address and command below works from a browser
or a terminal.  [Configuring x2ui](/txt/x2/x2ui.md) says which clusters the
page offers, and `x2ui -help` lists its options.

### In the SDK image
<a href="#in-the-sdk-image"></a>

The image holds the built page and nginx.  It and the repository need the
access and logins of [Access](/txt/x2sdk/README.md#access).  The quick start's
`x2sdk-start` maps port 3000.  Start it from a clone, and in the image's shell,
start the instance with `-ui`:

```bash
gh repo clone algox2/x2sdk -- --depth 1
cd x2sdk
x2sdk/bin/x2sdk-start
x2sup -temp -daemon -ui
```

Once the instance is ready, the supervisor starts `x2ui` and prints its
sign-in link:

```
x2sup.ui_ready  signin:"http://localhost:3000/#token=<token>"
```

Open it in a browser on your host.  The supervisor stops `x2ui` with the
instance.

`x2sdk-start` prints the `docker run` line it runs, and the comment at the top of
`x2sdk/bin/x2sdk-start` says why it needs each of its
settings.

### On a Linux host
<a href="#on-a-linux-host"></a>

Each GitHub release carries an `x2-ui` tarball per platform, with the built page
and the programs that serve it.  Unpack it over the tree that the `x2sdk` and
`x2-server` tarballs made, as
[Starting a local X2](/txt/x2sdk/guides/local.md#starting-a-local-x2) describes.
`gh release download` takes the `gh` login of [Access](/txt/x2sdk/README.md#access):

```bash
gh release download <version> -R algox2/x2sdk -p 'x2-ui-*Linux-x86_64.tar.gz' -D ..
tar -xzf ../x2-ui-<version>.Linux-x86_64.tar.gz
```

The page needs nginx 1.19.5 or later, which no tarball holds.
`bin/x2sdk-prereq` installs nginx 1.27.0, and the apt package of Ubuntu 24.04
is recent enough: `sudo apt-get install nginx`.  Then start the instance with
the page:

```bash
x2sup -temp -daemon -ui
```

To serve the page on another port, start the instance without `-ui` and run
`x2ui -port:<port>` in the same tree.

### Beside an instance that already runs
<a href="#beside-an-instance-that-already-runs"></a>

`x2ui` finds an instance the way `x2cli` does: the one `-initdir` names, else
the one that the last `x2sup -temp` started.  It serves the page until you stop
it:

```bash
x2ui -initdir:temp/sdk
```

The `x2-ui` image runs `x2ui` alone, for an instance whose directory you mount
at `/instance`.  A local instance's gateways listen on the host, so run the
image on the host's network, with docker logged in to ghcr.io as
[Access](/txt/x2sdk/README.md#access) says:

```bash
docker run --rm --network host -v $PWD/temp/sdk:/instance ghcr.io/algox2/x2-ui:latest
```

### On a deployed cluster
<a href="#on-a-deployed-cluster"></a>

The deploy kit serves the page on each host the cluster file lists under `ui`,
and prints its address and the sign-in steps
([Deploy the cluster](/txt/x2sdk/guides/deploy.md#deploy-the-cluster)).
The page serves plain HTTP, so open it from a network you trust or through an
ssh tunnel ([The network fence](/txt/x2sdk/guides/security.md#the-network-fence)).

### Signing in
<a href="#signing-in"></a>

The sign-in link carries the instance's `ui` token after `#token=`.  A browser
sends no fragment to the server, and the page removes it from the address bar
and keeps the token in the tab's storage.  When the tab holds a token pasted
into the connect form for that cluster, the page asks before the link's token
replaces it.  `x2sup`, `x2ui` and the dev launcher
print the link on a terminal, and the bare address to a log.  `x2cfg -initdir:<dir>
-token -user:ui` prints the token again.  A page opened at the bare address
reads as anon, and [Securing a cluster](/txt/x2sdk/guides/security.md) says what
anon and `ui` may read.  To sign in as another user, paste that user's token into the
page's connect form.  `x2cfg -token` on the instance's host prints the
instance's tokens.

The connect form is the Connect entry at the top of the dock, at
`/app/connect`; the row under it, Cluster, opens the cluster's dataflow picture
at `/app/dataflow`.

### The admin view
<a href="#the-admin-view"></a>

Most entries of the dock show in the admin view only, which the users `root`
and `admin` may switch on.  To use it:

1. Print root's token on the instance's host:
   `x2cfg -initdir:<dir> -token -user:root`.
2. Paste it into the connect form at `/app/connect`.
3. Open the interface settings, the gear at the top of the dock, and turn on
   Admin view.

WARNING: root's token may do anything on the cluster, and the page sends it in
cleartext over plain HTTP.  Paste it only into a page you reach on your own host
or through an ssh tunnel.

### The dock
<a href="#the-dock"></a>

The dock is the list of entries on the left.  Its top two entries, Connect and
Cluster, open the connect form and the dataflow picture
([Signing in](#signing-in)).  The entries below them follow, in their order.
ADMINONLY Y marks an entry that shows only in [the admin view](#the-admin-view).
A list page reads one REST call, under API; X2CLI is the command that prints the
same rows in a terminal, such as `echo 'cmt -kvstat' | x2cli -r`.  An agent
checks a page from a terminal with that command.

```
inline-command: { echo 'declare -A gs ga gh'; acr x2uicfg.group -ndown:1 -report:N | ssimfilt -cmd:'case $head in x2uicfg.group) gs[$group]=$sortpos ga[$group]=$adminonly gh[$group]=$hidden;; x2uicfg.app) [ $hidden$preset = NN ] && echo "25 $sortpos x2uicfg.dock  entry:\"$label\"  address:/app/$app  adminonly:N  api:\"\"  x2cli:\"\"";; x2uicfg.page) m=${apimethod%.GET}; [ $hidden${gh[$group]} = NN ] && echo "${gs[$group]} $sortpos x2uicfg.dock  entry:\"$label\"  address:/$page  adminonly:$([ $adminonly${ga[$group]} = NN ] && echo N || echo Y)  api:\"${m:+GET /api/${m//.//}}\"  x2cli:\"$([ -n "$m" ] && echo $(acr x2db.apimethod:$apimethod -field:cmd) $(s=$(acr x2db.apimethod:$apimethod -field:selector); echo ${s:+-$s}))\"";; esac'; } | bash | sort -n -s -k1,1 -k2,2 | cut -d' ' -f3- | ssimfilt -t
ENTRY          ADDRESS                   ADMINONLY  API                          X2CLI
Nodes          /system/nodes             Y          GET /api/v1/node             node
Cores          /system/cores             Y          GET /api/v1/core             core
Disks          /system/disks             Y          GET /api/v1/disk             disk
Processes      /system/procs             Y          GET /api/v1/proc             proc
Storage        /system/storage           Y          GET /api/v1/storage          storage
Tables         /system/tables            Y          GET /api/v1/table            table
Interfaces     /system/interfaces        Y          GET /api/v1/intf             intf
Multicast      /system/multicast         Y          GET /api/v1/intf/mc          intf -mc
Key-Value      /system/kvstat            Y          GET /api/v1/cmt/kvstat       cmt -kvstat
Commits        /performance/commits      Y          GET /api/v1/cmt/part         cmt -part
Txn Cache      /performance/txnstream    Y          GET /api/v1/txn/streamcache  txn -streamcache
Widgets        /performance/widgets      Y
Perf           /performance/perf         Y          GET /api/v1/perf             perf
Connections    /performance/connections  Y          GET /api/v1/conn             conn
Sessions       /performance/sessions     Y          GET /api/v1/session          session
Gateways       /performance/gateways     Y          GET /api/v1/gwport           gwport
Data           /app/streams              N
Health         /app/health               N
Performance    /app/bench                N
Admin          /app/admin                N
Console        /app/console              N
API            /platform/api-docs        Y
Documentation  /help                     N

```

The rows of this list come from `data/x2uicfg` (page, group and app), the
same rows the page is built from, and the unit test `dock.test.ts` of
`ts/x2ui` checks the list against the dock the page builds.

Below the dock stand your own pages, the dashboards.  The page ships these, in
folders by topic:

```
inline-command: { echo 'declare -A gs gl'; acr x2uicfg.group -ndown:1 -report:N | ssimfilt x2uicfg.group\|x2uicfg.app -cmd:'case $head in x2uicfg.group) gs[$group]=$sortpos gl[$group]=$label;; x2uicfg.app) [ $hidden$preset = NY ] && if [ $group = none ]; then echo "$sortpos 0 x2uicfg.dashboard  folder:\"\"  entry:\"$label\"  address:/user/$app"; else echo "${gs[$group]} $sortpos x2uicfg.dashboard  folder:\"${gl[$group]}\"  entry:\"$label\"  address:/user/$app"; fi;; esac'; } | bash | sort -n -s -k1,1 -k2,2 | cut -d' ' -f3- | ssimfilt -t
FOLDER      ENTRY                    ADDRESS
            Walkthrough              /user/walkthrough
Demo        Matching engine          /user/matching
Demo        Context ledger           /user/ctxledger
Demo        Video                    /user/samp_vod
Demo        Step sequencer           /user/synth
Demo        Account service          /user/rpc
Demo        Click counter            /user/agg
Demo        Courier fleet            /user/geo
Demo        Crash and resume         /user/state
Demo        TimeSeries: Energy Grid  /user/tsdb
Protocols   X2                       /user/x2
Protocols   Kafka                    /user/kafka
Protocols   NATS                     /user/nats
Protocols   MQTT                     /user/mqtt
Monitoring  Monitoring               /user/monitoring
Monitoring  Dashboard                /user/dashboard
Monitoring  Reconciliation           /user/reconcile
            Inventory                /user/inventory

```

The dashboards are yours to change: add, move and delete widgets, make new
pages, and drag pages between folders.  The browser keeps your pages, per
cluster; another browser starts from the shipped ones.  Restore shipped
dashboards, in the interface settings, brings back the shipped pages.

These keys move around the page; the keyboard shortcuts sheet lists the rest:

```
inline-command: acr 'x2uicfg.key:(dock|global).%' -report:N | ssimfilt -t -field:chord -field:label
CHORD             LABEL
Alt+Shift+Digit1  open the first ten pages of the dock
Alt+Shift+F       search the dock for a metric, a chart or a page
Mod+B             show or hide the dock
Alt+Shift+B       enter or leave big picture mode, the dashboards alone for a wall display
Escape            leave big picture mode
Ctrl+Backquote    open or close the console drawer
Enter             confirm a dialog; Escape closes it
Mod+Slash         open the keyboard shortcuts sheet
Alt+BracketRight  focus the next widget on the page
Alt+Shift+P       open the performance tools
Alt+BracketLeft   focus the previous widget on the page
R                 refresh the page, on a page with a refresh control
Mod+A             select the field being typed in, not the page
Alt+Shift+D       switch between the dark and the light theme

```

### The tour
<a href="#the-tour"></a>

The page carries a tour that goes down the dock and through the controls
around it, one step per entry.  Start it with Start tour, at the bottom of the
interface settings.  In the admin view the tour covers the admin entries too.

### Jobs
<a href="#jobs"></a>

#### Cluster health and alarms
<a href="#cluster-health-and-alarms"></a>

Health, at `/app/health`, is the cluster's alarm table; its dock entry counts
the active alarms and turns red when one is critical.  An alarm's own page
charts the metric that raised it.  `echo alarm | x2cli -r` prints the same table.
[Alarms](/txt/x2sdk/guides/monitoring.md#alarms) says what each alarm means.

#### Following a stream
<a href="#following-a-stream"></a>

Data, at `/app/streams`, holds the cluster's streams as a tree.  Pick a stream
to read its messages and to see what each committer holds of it.
The page reads only the streams its user may read: `ui` reads every stream
outside `/sys` ([Securing a cluster](/txt/x2sdk/guides/security.md)).

#### Metrics
<a href="#metrics"></a>

The dashboards in the Monitoring folder chart the processes, the storage and
the gateways.  To find a chart of one metric, search the dock (Alt+Shift+F) for
its name; `%` stands for any run of characters.  Performance, at `/app/bench`,
shows how fast the cluster moves data and the benchmark run that moves it.
[Monitoring a cluster](/txt/x2sdk/guides/monitoring.md) lists every metric and
says what the `ui` user may read of them.

#### Running a command
<a href="#running-a-command"></a>

Console, at `/app/console`, stacks an x2cli prompt, a login shell on a node and
x2diag.  The prompt runs the commands `x2cli` runs, as the signed-in user; Tab
completes a verb.  The node shell also opens as a drawer over any page
(Ctrl+Backquote) and keeps running as you move between pages.

#### Users and ACLs
<a href="#users-and-acls"></a>

Admin, at `/app/admin`, stacks the principals, the ACLs over them, the
capability paths that gate the privileged commands, and the audit stream.
[Securing a cluster](/txt/x2sdk/guides/security.md) says what each principal may
do and how to change it.  In the admin view, API, at `/platform/api-docs`, lists
every REST endpoint with a curl line, and runs a call in place.

#### Protocol clients
<a href="#protocol-clients"></a>

The Protocols folder holds one page per client protocol: native X2, Kafka,
NATS and MQTT.  Each shows the protocol's ports, its connected clients and
their traffic; the Kafka page shows the lag of each consumer group.

#### Demos
<a href="#demos"></a>

The Demo folder holds sample programs that run on the cluster, each page
beside the streams the program writes, with the demo script that drives it.
Walkthrough, at the top, walks through X2 itself, with a diagram that moves
with each slide.

### Connecting an AI client
<a href="#connecting-an-ai-client"></a>

The gateway serves the Model Context Protocol (MCP) at `/mcp`, and the page's
nginx passes `/mcp` on to it, so an AI client reaches the cluster at
`http://<page address>/mcp`.  The page's AI tab shows that
address, mints a token for the client, and pairs the tab with the client.

For a client that takes a header, such as Claude Code, Cursor or VS Code:

1. Open the AI tab, pick how long the token works (1, 7 or 30 days), and press Mint a
   read-only token.  The page runs `token -create -perm:r -ttl:<seconds>` as the
   signed-in user and shows the token once.
2. Run the line it prints, for Claude Code:

   ```bash
   claude mcp add -s user --transport http x2 http://<page address>/mcp --header "Authorization: Bearer <token>"
   ```

   Another client takes the same address and the header
   `Authorization: Bearer <token>`.

The token reads what its user may read, and the gateway refuses it every write
and every command that changes the cluster.  The text a client reads from the
cluster can carry instructions nobody meant it to follow, and the read-only
token keeps the client from acting on them
([Managing tokens](/txt/x2/auth.md#managing-tokens)).  From a terminal,
`echo 'token -create -perm:r -ttl:86400' | x2cli -r` mints the same kind of
token for root.

A cloud client, such as claude.ai or ChatGPT, takes no header: add the address
alone, and the client opens a sign-in page of the cluster, where you sign in as
your user and allow read access.  The client then needs a public HTTPS address
in front of the page ([Signing an AI client in with OAuth](/txt/x2/auth.md#signing-an-ai-client-in-with-oauth)).

The client gets these tools:

```
inline-command: acr x2db.mcptool -report:N | ssimfilt -t -field:mcptool -field:comment
MCPTOOL       COMMENT
compose_page  Build an x2ui page from widgets and return the link that opens it as a new page in the reader's dock
read_page     Return a page compose_page made, as JSON with its name and widgets, to change it and compose it again
run_command   Run a read-only x2 command and return its rows as JSON. Start with help, ls /, metric -name:%lag% and uiwidget -widgettype:chart

```

A page that `compose_page` builds opens as a new page in the reader's dock
from the link it returns.  To draw it in a tab as the client composes it, press
Pair this tab in the AI tab, and tell the client the code the tab shows:
`compose the page with pair: <code>`.  The client's pages then appear in that
tab.
