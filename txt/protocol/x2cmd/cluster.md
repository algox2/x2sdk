## cluster - Show the cluster's identity, nickname and build signatures


### Syntax
<a href="#syntax"></a>
```usage
cluster: Show the cluster's identity, nickname and build signatures
Usage: cluster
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

`cluster` reports what this cluster is and what it was built from: the identity it
minted at first start, the nickname the topology gave it, and the build and schema
signatures of the binaries answering.

The signatures are the useful part when something is wrong.  A process refuses to
talk to one built against a different schema, so a cluster whose signatures do not
all match is a cluster that was half upgraded, and this is where that shows.

### Sample output
<a href="#sample-output"></a>
```
cluster -ssim
x2rest.Cluster  from:x2gw-0-0  cluster:***  nickname:dev1  signaled:Y  client_sig:***  build:***  fs_gitref:***  fs_builddate:***  fs_client_sig:***  fs_msg_sig:***
```

### REST endpoint
<a href="#rest-endpoint"></a>
`cluster` is answered by the process the request arrives at.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type | Default | Comment |
| ----- | ---- | ------- | ------- |

#### GET /api/v1/cluster
<a href="#get-api-v1-cluster"></a>

Show the cluster's identity, nickname and build signatures

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/cluster
```

**Response** (`x2rest.Cluster`):

| Field         | Type     | Default | Comment |
| ------------- | -------- | ------- | ------- |
| from          | `string` |         | source process |
| cluster       | `string` |         | unique cluster ID (fsid) |
| nickname      | `string` | "x2"    |  |
| signaled      | `bool`   |         |  |
| client_sig    | `string` |         | lib_x2prot.Client dispatch signature |
| build         | `string` |         | Build identifier from dev.gitinfo |
| fs_gitref     | `string` |         | Git ref of that build |
| fs_builddate  | `string` |         | When that build was made |
| fs_client_sig | `string` |         | lib_x2prot.Client signature it spoke |
| fs_msg_sig    | `string` |         | lib_ams.Msg signature it spoke |
