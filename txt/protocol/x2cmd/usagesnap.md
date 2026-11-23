## usagesnap - Write the node usage snapshot now


### Syntax
<a href="#syntax"></a>
```usage
usagesnap: Write this node's usage snapshot now
Usage: usagesnap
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

`usagesnap` makes every node's monitor write a usage snapshot of its node to
`/sys/usage/stat` at once, and print it.  The monitors write one every hour on
their own; the command exists for tests.  While the topology has
`usagereport:N`, each monitor refuses it and writes nothing.
The x2usage README describes the snapshot and what is sent.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `usagesnap`.

### REST endpoint
<a href="#rest-endpoint"></a>
`usagesnap` is answered by every process matching `x2mon-%`.

It is reached from x2cli and answers no REST endpoint.
