## msgschema - Message layout tables of this gateway's build


### Syntax
<a href="#syntax"></a>
```usage
msgschema: Message layout tables of this gateway's build
Usage: msgschema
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

`msgschema` prints the message layout tables of the build that answers it: the
payload headers, the messages and their fields.  It is how a caller learns the wire
format the cluster is speaking without having the source of that build.

The tables are what `index` names when it takes a payload ctype and a field: the
offset and width it records for a field are read from here.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `msgschema`.

### REST endpoint
<a href="#rest-endpoint"></a>
`msgschema` is answered by every process matching `x2gw-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type | Default | Comment |
| ----- | ---- | ------- | ------- |

#### GET /api/v1/msgschema
<a href="#get-api-v1-msgschema"></a>

Message layout tables of this gateway's build

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/msgschema
```
