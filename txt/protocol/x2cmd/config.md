## config - Read entries of the cluster's key-value store


### Syntax
<a href="#syntax"></a>
```usage
config: Read entries of the committers' key-value store
Usage: config [[-key:]<regx>]
    OPTION  TYPE  DFLT  COMMENT
    -n                  Show numeric output (default: human-readable)
    -ssim               Print raw ssim tuples instead of a table
    -help               Display help and exit; alias -h
    -u                  Use unreliable channel (debugging)
    -count              Show line count
    -v                  Verbose output
    [key]   regx  "%"   Config keys to show
```

### Description
<a href="#description"></a>

`config` reads the cluster's key-value store.  A literal key fetches one entry;
a pattern scans the keys in order and prints each match.  The value is printed as
it is stored, with no formatting applied.

The store is served over HTTP at `/config` and `/config/<key>`, which is a direct
route of the gateway rather than an `/api/v1` endpoint, so a reader fetches plain
text rather than JSON.  See [x2rest](/txt/protocol/x2rest/README.md).

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `config`.

### REST endpoint
<a href="#rest-endpoint"></a>
`config` is answered by every process matching `x2cmt-%-0`.

It is reached from x2cli and answers no REST endpoint.
