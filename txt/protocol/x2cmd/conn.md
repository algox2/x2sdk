## conn - List the sockets clients hold on the gateways, and their traffic


### Syntax
<a href="#syntax"></a>
```usage
conn: List the sockets clients hold on the gateways, and their traffic
Usage: conn [[-name:]<regx>]
    OPTION  TYPE  DFLT  COMMENT
    -n                  Show numeric output (default: human-readable)
    -ssim               Print raw ssim tuples instead of a table
    -help               Display help and exit; alias -h
    -u                  Use unreliable channel (debugging)
    -count              Show line count
    -v                  Verbose output
    [name]  regx  "%"   Main filter
    -lso                List open streams under each connection
    -stats              Show the traffic and liveness counters instead of the identity columns
    -kill               (action) Kill each matching connection at the socket level (RST)
```

### Description
<a href="#description"></a>

`conn` lists the connections the gateway holds: who is connected, from where, as
whom, and how much each one holds open.  A connection is a socket; a session is
the identity and state behind it, and `session` reports those.

`-stats` lists the same connections with what each has carried, what it has
queued, and how long since its peer was last heard from.  `-lso` adds the streams
each connection has open, which is how a reader finds who is holding a stream.
`-kill` closes the matching connections at the socket level, and requires write
on `/sys/cap/conn`.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `conn`.

### REST endpoint
<a href="#rest-endpoint"></a>
`conn` is answered by every process matching `x2gw-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type     | Default | Comment |
| ----- | -------- | ------- | ------- |
| name  | `string` | "%"     | (regx) Main filter |
| lso   | `bool`   | false   | List open streams under each connection |
| stats | `bool`   | false   | Show the traffic and liveness counters instead of the identity columns |
| kill  | `bool`   | false   | (action) Kill each matching connection at the socket level (RST) |

#### GET /api/v1/conn
<a href="#get-api-v1-conn"></a>

List the sockets clients hold on the gateways, and their traffic

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/conn
```

**Response** (`x2rest.Conn`):

| Field    | Type     | Default | Comment |
| -------- | -------- | ------- | ------- |
| from     | `string` |         | source process |
| conn     | `string` |         | connection id |
| remote   | `string` |         | Remote peer ip:port |
| nickname | `string` |         | Proc nickname (userproc name / ext client-id) |
| user     | `string` |         | user name |
| session  | `string` |         | session id |
| ext_proc | `string` |         | External client proc id (ext_proc_id); correlates conn/session with the stream member |
| streams  | `u32`    |         | subscribed streams |
| appends  | `u64`    |         | pending append requests |
| comment  | `string` |         |  |

#### GET /api/v1/conn/stats
<a href="#get-api-v1-conn-stats"></a>

List the sockets clients hold on the gateways, and their traffic

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/conn/stats
```

**Response** (`x2rest.Connstat`):

| Field      | Type     | Default | Comment |
| ---------- | -------- | ------- | ------- |
| from       | `string` |         | source process |
| conn       | `string` |         | connection id |
| read_msg   | `u64`    |         | messages read from this connection |
| write_msg  | `u64`    |         | messages written to this connection |
| read_byte  | `u64`    |         | bytes read from this connection |
| write_byte | `u64`    |         | bytes written to this connection |
| inbuf      | `u64`    |         | input buffer bytes |
| outbuf     | `u64`    |         | output buffer bytes |
| idle       | `u32`    | 0       | Seconds since last byte/HbMsg received from peer |
| hbtimeout  | `u32`    | 0       | Idle deadline in force, seconds: negotiated or framing default, clamped by topo; 0 = none (native x2 without heartbeats) |
| hold       | `string` |         | What the conn's read waits for (ReadHold); empty when it reads |
| hold_sec   | `u32`    | 0       | Seconds the conn has been held with no input consumed |
| rewake     | `u32`    | 0       | Times the one-second re-check woke this conn with room: missed wakers |
| grant      | `string` |         | Partition of the conn's overdrawn grant, else of its last charged one |
| nbyte      | `u64`    | 0       | That grant's publish bytes counted |
| maxbyte    | `u64`    | 0       | That grant's limit |
| nfree      | `u64`    | 0       | That grant's bytes let go |
| nproduce   | `u32`    | 0       | Produces the conn's session holds |
| head       | `string` |         | The session's oldest produce: partition, state, seconds since made |
