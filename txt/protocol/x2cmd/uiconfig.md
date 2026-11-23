## uiconfig - Return the clusters and ports the web interface starts from


### Syntax
<a href="#syntax"></a>
```usage
uiconfig: Return the clusters and ports the web interface starts from
Usage: uiconfig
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

`uiconfig` returns the configuration x2ui reads when it starts: the clusters it
may connect to and the ports each one answers on.  It exists so the web interface
can bootstrap from the gateway it reached rather than from a file next to it.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `uiconfig`.

### REST endpoint
<a href="#rest-endpoint"></a>
`uiconfig` is answered by every process matching `x2gw-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type | Default | Comment |
| ----- | ---- | ------- | ------- |

#### GET /api/v1/uiconfig
<a href="#get-api-v1-uiconfig"></a>

Return the clusters and ports the web interface starts from

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/uiconfig
```
