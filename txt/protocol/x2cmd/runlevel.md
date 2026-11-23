## runlevel - Show and set the level of service the cluster is driven to


### Syntax
<a href="#syntax"></a>
```usage
runlevel: Show and set the level of service the cluster is driven to
Usage: runlevel [options]
    OPTION   TYPE  DFLT     COMMENT
    -n                      Show numeric output (default: human-readable)
    -ssim                   Print raw ssim tuples instead of a table
    -help                   Display help and exit; alias -h
    -u                      Use unreliable channel (debugging)
    -count                  Show line count
    -v                      Verbose output
    -update                 (action) Drive the cluster toward the -target runlevel
    -target  enum  unknown  (with -update) runlevel to drive the cluster toward (shutdown|readonly|singleuser|multiuser|service|unknown)
```

### Description
<a href="#description"></a>

`runlevel` shows the cluster's runlevel and, with `-update -target:<level>`, sets
where it is heading.  The runlevel is a pair: the level in force and the target
the cluster is being driven toward.  The levels, low to high, are `shutdown`,
`readonly`, `singleuser`, `multiuser` and `service`.

Each level says what the cluster permits.  `service` runs userprocs.  `multiuser`
stops them.  `singleuser` admits only root.  `readonly` closes every user
partition to writes while the control plane stays open, so the cluster still
answers commands and serves reads; only root is connected there, and it is the
level a cluster is stopped from.  `shutdown` is a stopped cluster.

`runlevel -update -target:shutdown` stops the whole cluster.  The level steps
down one at a time.  At `readonly` the userprocs are gone, user partitions are
closed and data is settled, and the cluster then stops.  Raising the target
climbs the same ladder back up with an ordinary command, since the cluster
still answers commands at `readonly`.  Changing the runlevel requires write on `/sys/cap/node`.

Taking one node down, rather than the cluster, is `node -update -state:stopping`.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `runlevel`.

### REST endpoint
<a href="#rest-endpoint"></a>
`runlevel` is answered by every process matching `x2txn-%-0`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field  | Type       | Default | Comment |
| ------ | ---------- | ------- | ------- |
| update | `bool`     |         | (action) Drive the cluster toward the -target runlevel |
| target | `Runlevel` |         | (with -update) runlevel to drive the cluster toward |

#### GET /api/v1/runlevel
<a href="#get-api-v1-runlevel"></a>

Show and set the level of service the cluster is driven to

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/runlevel
```

**Response** (`x2rest.Runlevel`):

| Field    | Type       | Default | Comment |
| -------- | ---------- | ------- | ------- |
| from     | `string`   |         | source process |
| runlevel | `Runlevel` |         | Runlevel in force |
| target   | `Runlevel` |         | Runlevel the office drives the cluster toward |

#### POST /api/v1/runlevel
<a href="#post-api-v1-runlevel"></a>

Show and set the level of service the cluster is driven to

```bash
curl -s -X POST http://<gateway>:<httpport>/api/v1/runlevel
```

**Response** (`x2rest.Runlevel`):

| Field    | Type       | Default | Comment |
| -------- | ---------- | ------- | ------- |
| from     | `string`   |         | source process |
| runlevel | `Runlevel` |         | Runlevel in force |
| target   | `Runlevel` |         | Runlevel the office drives the cluster toward |
