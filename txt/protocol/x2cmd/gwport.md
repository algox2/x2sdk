## gwport - List the ports each gateway listens on, and their protocols


### Syntax
<a href="#syntax"></a>
```usage
gwport: List the ports each gateway listens on, and their protocols
Usage: gwport [[-name:]<regx>]
    OPTION  TYPE  DFLT  COMMENT
    -n                  Show numeric output (default: human-readable)
    -ssim               Print raw ssim tuples instead of a table
    -help               Display help and exit; alias -h
    -u                  Use unreliable channel (debugging)
    -count              Show line count
    -v                  Verbose output
    [name]  regx  "%"   Main filter
```

### Description
<a href="#description"></a>

`gwport` lists the ports the gateways listen on and what protocol each one speaks.
A gateway carries several: the native X2 protocol, Kafka, HTTP, and whatever else
the topology gave it, each on its own port.  This is where a client that cannot
connect finds out which port it should have used.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `gwport`.

### REST endpoint
<a href="#rest-endpoint"></a>
`gwport` is answered by every process matching `x2gw-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type     | Default | Comment |
| ----- | -------- | ------- | ------- |
| name  | `string` | "%"     | (regx) Main filter |

#### GET /api/v1/gwport
<a href="#get-api-v1-gwport"></a>

List the ports each gateway listens on, and their protocols

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/gwport
```

**Response** (`x2rest.Gwport`):

| Field       | Type     | Default | Comment |
| ----------- | -------- | ------- | ------- |
| from        | `string` |         | source process |
| gwport      | `string` |         | gateway port id |
| intf        | `string` |         | interface |
| port        | `string` |         | port number |
| framing     | `string` |         | protocol framing |
| n_accept    | `u64`    |         |  |
| active_conn | `u64`    |         |  |
| read_byte   | `u64`    |         |  |
| write_byte  | `u64`    |         |  |
| read_msg    | `u64`    |         |  |
| write_msg   | `u64`    |         |  |
