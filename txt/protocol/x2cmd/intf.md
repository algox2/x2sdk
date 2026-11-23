## intf - Show every node's network devices and their fabric attachment


### Syntax
<a href="#syntax"></a>
```usage
intf: Show every node's network devices and their fabric attachment
Usage: intf [[-name:]<regx>]
    OPTION  TYPE  DFLT  COMMENT
    -n                  Show numeric output (default: human-readable)
    -ssim               Print raw ssim tuples instead of a table
    -help               Display help and exit; alias -h
    -u                  Use unreliable channel (debugging)
    -count              Show line count
    -v                  Verbose output
    [name]  regx  "%"   Interface name filter; traffic class filter with -rxq
    -mc                 (select) Show multicast group bindings of these interfaces
    -uc                 (select) Show unicast endpoints, one per interface and traffic class
    -rxq                (select) Show the shared receive pool of each traffic class
```

### Description
<a href="#description"></a>

`intf` shows the network interfaces of each node and how they are attached to the
fabric.  A cluster sends over multicast between its own processes, so an interface
is not merely up or down: it carries group bindings, unicast endpoints and receive
pools, and a fault in any of them stops traffic while the link still reads as up.

`-mc` lists the multicast groups bound to each interface, which is where a
partition that receives nothing is diagnosed.  `-uc` lists the unicast endpoints,
one per interface and traffic class.  `-rxq` shows the shared receive pool of each
traffic class, and a pool that is exhausted is a receiver that will start dropping.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `intf`.

### REST endpoint
<a href="#rest-endpoint"></a>
`intf` is answered by every process matching `x2mon-%|x2cmt-%|x2txn-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type     | Default | Comment |
| ----- | -------- | ------- | ------- |
| name  | `string` | "%"     | (regx) Interface name filter; traffic class filter with -rxq |
| mc    | `bool`   |         | (select) Show multicast group bindings of these interfaces |
| uc    | `bool`   |         | (select) Show unicast endpoints, one per interface and traffic class |
| rxq   | `bool`   |         | (select) Show the shared receive pool of each traffic class |

#### GET /api/v1/intf
<a href="#get-api-v1-intf"></a>

Show every node's network devices and their fabric attachment

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/intf
```

**Response** (`x2rest.Nodeintf`):

| Field    | Type        | Default | Comment |
| -------- | ----------- | ------- | ------- |
| from     | `string`    |         | source process |
| nodeintf | `string`    |         |  |
| addr     | `string`    |         |  |
| intfname | `string`    |         |  |
| model    | `string`    |         |  |
| link     | `string`    |         |  |
| speed    | `string`    |         | speed in bps |
| state    | `Operstate` |         |  |
| ucport   | `string`    |         |  |

#### GET /api/v1/intf/mc
<a href="#get-api-v1-intf-mc"></a>

Show every node's network devices and their fabric attachment

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/intf/mc
```

**Response** (`x2rest.Intfmc`):

| Field           | Type     | Default | Comment |
| --------------- | -------- | ------- | ------- |
| from            | `string` |         | source process |
| intfmc          | `string` |         | interface multicast id |
| group           | `string` |         | multicast group |
| intf            | `string` |         | interface address |
| mtu             | `string` |         | MTU size |
| send_msg        | `u64`    |         |  |
| send_byte       | `u64`    |         | message bytes the sent datagrams carried |
| send_dg         | `u64`    |         | datagrams the interface handed the fabric: a successful IB post or socket send |
| dg_nofit_msg    | `u64`    |         | datagrams closed because the next whole message did not fit |
| dg_nofit_frag   | `u64`    |         | datagrams closed because the next frag did not fit |
| dg_flush        | `u64`    |         | datagrams sent with nothing more queued |
| room_nofit_msg  | `u64`    |         | payload bytes the dg_nofit_msg datagrams left unused |
| room_nofit_frag | `u64`    |         | payload bytes the dg_nofit_frag datagrams left unused |
| room_flush      | `u64`    |         | payload bytes the dg_flush datagrams left unused |
| recv_msg        | `u64`    |         |  |
| n_send_wr       | `u32`    |         |  |
| n_send_wr_free  | `u32`    |         |  |
| flags           | `string` |         | connection flags |
| ib              | `string` |         | infiniband Y/N |
| comment         | `string` |         |  |

#### GET /api/v1/intf/rxq
<a href="#get-api-v1-intf-rxq"></a>

Show every node's network devices and their fabric attachment

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/intf/rxq
```

**Response** (`x2rest.Rxq`):

| Field        | Type     | Default | Comment |
| ------------ | -------- | ------- | ------- |
| from         | `string` |         | source process |
| trafficclass | `string` |         | traffic class the pool serves |
| mtu          | `string` |         | payload bytes per slot |
| n_recv_wr    | `u32`    |         | pool slots |
| n_recv_done  | `u32`    |         | completions holding undelivered messages |
| recv_msg     | `u64`    |         |  |

#### GET /api/v1/intf/uc
<a href="#get-api-v1-intf-uc"></a>

Show every node's network devices and their fabric attachment

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/intf/uc
```

**Response** (`x2rest.Intfuc`):

| Field        | Type     | Default | Comment |
| ------------ | -------- | ------- | ------- |
| from         | `string` |         | source process |
| nodeintf     | `string` |         | interface the endpoint is bound on |
| trafficclass | `string` |         | traffic class the endpoint carries |
| addr         | `string` |         | local address the endpoint occupies |
| recv         | `string` |         | Y when the endpoint binds the class's recorded receive port |
| mtu          | `string` |         | payload bytes per datagram |
| recv_msg     | `u64`    |         |  |
| recv_byte    | `u64`    |         |  |
| recv_err     | `u64`    | 0       | Datagram reads the socket refused with an error other than EAGAIN |
