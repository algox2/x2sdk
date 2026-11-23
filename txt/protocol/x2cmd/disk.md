## disk - List every node's block devices and what each holds


### Syntax
<a href="#syntax"></a>
```usage
disk: List every node's block devices and what each holds
Usage: disk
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

`disk` lists the block devices the cluster's nodes carry and what each one holds.
Commit volumes live on these, and `storage` reports the volumes themselves.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `disk`.

### REST endpoint
<a href="#rest-endpoint"></a>
`disk` is answered by every process matching `x2mon-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type | Default | Comment |
| ----- | ---- | ------- | ------- |

#### GET /api/v1/disk
<a href="#get-api-v1-disk"></a>

List every node's block devices and what each holds

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/disk
```

**Response** (`x2rest.Disk`):

| Field  | Type        | Default | Comment |
| ------ | ----------- | ------- | ------- |
| from   | `string`    |         | source process |
| disk   | `string`    |         |  |
| device | `string`    |         |  |
| model  | `string`    |         |  |
| state  | `Operstate` |         |  |
