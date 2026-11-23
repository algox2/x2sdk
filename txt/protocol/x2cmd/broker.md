## broker - List the gateway ports a Kafka client discovers


### Syntax
<a href="#syntax"></a>
```usage
broker: List the gateway ports a Kafka client discovers
Usage: broker
    OPTION  TYPE  DFLT  COMMENT
    -n                  Show numeric output (default: human-readable)
    -ssim               Print raw ssim tuples instead of a table
    -help               Display help and exit; alias -h
    -u                  Use unreliable channel (debugging)
    -count              Show line count
    -v                  Verbose output
```

### Description
<a href="#description"></a>

`broker` lists the Kafka brokers the cluster presents.  X2 answers the Kafka
protocol on its gateway ports, so a Kafka client discovers brokers here the way it
would from a Kafka cluster, and each one maps to a gateway rather than to a
separate process.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `broker`.

### REST endpoint
<a href="#rest-endpoint"></a>
`broker` is answered by the process the request arrives at.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type | Default | Comment |
| ----- | ---- | ------- | ------- |

#### GET /api/v1/broker
<a href="#get-api-v1-broker"></a>

List the gateway ports a Kafka client discovers

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/broker
```

**Response** (`x2rest.Broker`):

| Field            | Type     | Default | Comment |
| ---------------- | -------- | ------- | ------- |
| from             | `string` |         | source process |
| broker           | `string` |         | broker id |
| id               | `string` |         | broker numeric id |
| up               | `string` |         | broker status Y/N |
| ipport_plaintext | `string` |         | plaintext endpoint |
| ipport_ssl       | `string` |         | SSL endpoint |
