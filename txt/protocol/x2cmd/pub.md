## pub - List the writes not yet committed by enough committers


### Syntax
<a href="#syntax"></a>
```usage
pub: List the writes not yet committed by enough committers
Usage: pub [[-name:]<regx>]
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

`pub` lists the publish requests that have not yet completed, with the stream each
one names and how far it has got.  A publish is complete when it has been committed
by enough committers to be durable, so a request that stays here is one waiting on
storage or on a committer that is not answering.

An empty listing is the normal state of a healthy cluster under a load it is
keeping up with.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `pub`.

### REST endpoint
<a href="#rest-endpoint"></a>
`pub` is answered by every process matching `%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type     | Default | Comment |
| ----- | -------- | ------- | ------- |
| name  | `string` | "%"     | (regx) Main filter |

#### GET /api/v1/pub
<a href="#get-api-v1-pub"></a>

List the writes not yet committed by enough committers

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/pub
```

**Response** (`x2rest.Pub`):

| Field  | Type     | Default | Comment |
| ------ | -------- | ------- | ------- |
| from   | `string` |         | source process |
| id     | `string` |         | request id |
| stream | `string` |         | stream path |
| state  | `string` |         | request state |
| tstamp | `string` |         | timestamp |
| msg    | `string` |         | message preview |
