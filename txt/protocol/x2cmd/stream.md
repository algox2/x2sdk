## stream - List the message logs: their size, partition and members


### Syntax
<a href="#syntax"></a>
```usage
stream: List the message logs: their size, partition and members
Usage: stream [[-name:]<string>] -parent:<regx> [options]
    OPTION     TYPE    DFLT  COMMENT
    -n                       Show numeric output (default: human-readable)
    -ssim                    Print raw ssim tuples instead of a table
    -help                    Display help and exit; alias -h
    -u                       Use unreliable channel (debugging)
    -count                   Show line count
    -v                       Verbose output
    [name]...  string        Stream names (or patterns)
    -append                  Show append members
    -cmt                     Show commit members
    -readreq                 Show members with read request
    -member                  Show member info
    -lag                     Show lagging streams
    -parent    regx          Show only streams embedded in a parent partition whose path matches
    -own               Y     Only show own members / streams
    -lso                     List open stream memberships
    -limit     int     100   Max rows stream lists; 0 = unlimited
    -unhold                  (root) Break the held-append hold on the named streams
```

### Description
<a href="#description"></a>

`stream` lists the cluster's streams: how many messages each holds, how large it
is, and which partition it embeds into.

The member selectors ask who is attached and how.  `-append` shows the members
appending, `-readreq` the ones with a read outstanding, and `-member` all of
them.  `-lag` narrows the listing to streams a member has
fallen behind on.  `-lso` lists the open memberships, which is how the holder of a
stream that will not close is found.

`-parent` selects by the partition the streams embed into, so `-parent
/sys/txn/part-%` is every stream carried by a partition rather than every stream by
name.  `-own` limits the listing to the caller's own, which is the default.

A lane has no path.  Root's listing names each lane by its id, `<P>.x.<N>`,
and a name pattern selects a lane as it selects a path, so `stream %.x.1 -append`
lists the lanes that node 1 writes.

`-unhold` breaks the held-append hold on the named streams.  Only root may give
it.  It ends the holder's hold, so the cluster grants the next append or held open.

### Sample output
<a href="#sample-output"></a>
```
stream -ssim
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/cmd
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/alarm
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/audit
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/cmdinbox/x2gw-0-0
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/inbox/x2gw-0-0
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/nats/queue
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/nats/transit/0
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/req
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/schema
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/terminal
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/txn/part-0
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/txn/part-1
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/sys/log-0
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/dev/null-txn-0-0
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/private/potato
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/private/tomato
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/public/anon
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/public/anon2
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/public/imdb
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/public/test-0
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/public/test-1
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/topic/private.potato
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/topic/private.tomato
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/topic/public.anon
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/topic/public.imdb
x2rest.Stream  from:x2txn-0-0  perms:rw  nmsg:***  size:***  id:***  path:/topic/__dev.null-txn-0-0
x2rest.Stream  from:x2txn-0-0  perms:""  nmsg:***  size:***  id:***  path:0.x.0
x2rest.Stream  from:x2txn-0-0  perms:""  nmsg:***  size:***  id:***  path:1.x.0
```

### REST endpoint
<a href="#rest-endpoint"></a>
`stream` is answered by every process matching `x2txn-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field   | Type     | Default | Comment |
| ------- | -------- | ------- | ------- |
| name    | `string` |         | Stream names (or patterns) |
| append  | `bool`   |         | Show append members |
| cmt     | `bool`   |         | Show commit members |
| readreq | `bool`   |         | Show members with read request |
| member  | `bool`   |         | Show member info |
| lag     | `bool`   |         | Show lagging streams |
| parent  | `string` |         | (regx) Show only streams embedded in a parent partition whose path matches |
| own     | `bool`   | true    | Only show own members / streams |
| lso     | `bool`   | false   | List open stream memberships |
| limit   | `u32`    | 100     | Max rows stream lists; 0 = unlimited |
| unhold  | `bool`   | false   | (root) Break the held-append hold on the named streams |

#### GET /api/v1/stream
<a href="#get-api-v1-stream"></a>

List the message logs: their size, partition and members

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/stream
```

**Response** (`x2rest.Stream`):

| Field | Type     | Default | Comment |
| ----- | -------- | ------- | ------- |
| from  | `string` |         | source process |
| perms | `string` |         | Caller-effective rw/r/w on this stream |
| nmsg  | `u64`    |         | committed message count |
| size  | `u64`    |         | committed bytes |
| id    | `string` |         | stream id; its first number is the partition |
| path  | `string` |         | absolute path of the selected entry (for a link row, the link path) |

#### POST /api/v1/stream
<a href="#post-api-v1-stream"></a>

List the message logs: their size, partition and members

```bash
curl -s -X POST http://<gateway>:<httpport>/api/v1/stream
```
