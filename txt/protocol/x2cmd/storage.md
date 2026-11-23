## storage - Show the places committers write to, and drain one


### Syntax
<a href="#syntax"></a>
```usage
storage: Show the places committers write to, and drain one
Usage: storage [[-name:]<regx>] [options]
    OPTION   TYPE  DFLT     COMMENT
    -n                      Show numeric output (default: human-readable)
    -ssim                   Print raw ssim tuples instead of a table
    -help                   Display help and exit; alias -h
    -u                      Use unreliable channel (debugging)
    -count                  Show line count
    -v                      Verbose output
    [name]   regx  "%"      Storage key pattern
    -update                 (action) Apply the attributes given here to the matched volumes
    -state   enum  unknown  (with -update) target state: offline releases the volume, readonly drains it (offline|readonly|online|unknown|"")
```

### Description
<a href="#description"></a>

A storage volume is a filesystem location a committer writes its partitions into.
`storage` shows the volumes, how full each is, and what state it is in, and lets an
operator take one out of service.

`-update -state:readonly` drains a volume: it stops taking new data and keeps
serving what it holds, so the partitions on it can move elsewhere while readers are
still answered.  `offline` releases it outright, and `online` returns it.  Changing
a volume's state requires write on `/sys/cap/storage`.

A volume filling up is what the percentage column is watched for; retention, set
per partition by `part -update -retmb` and `-retsec`, is what bounds it.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `storage`.

### REST endpoint
<a href="#rest-endpoint"></a>
`storage` is answered by every process matching `x2cmt-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field  | Type           | Default | Comment |
| ------ | -------------- | ------- | ------- |
| name   | `string`       | "%"     | (regx) Storage key pattern |
| update | `bool`         |         | (action) Apply the attributes given here to the matched volumes |
| state  | `Storagestate` |         | (with -update) target state: offline releases the volume, readonly drains it |

#### GET /api/v1/storage
<a href="#get-api-v1-storage"></a>

Show the places committers write to, and drain one

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/storage
```

**Response** (`x2rest.Storage`):

| Field      | Type           | Default | Comment |
| ---------- | -------------- | ------- | ------- |
| from       | `string`       |         | source process |
| storage    | `string`       |         | storage path |
| state      | `Storagestate` |         | effective volume state: observed down dominates, then the recorded drain, then observed health |
| by         | `string`       |         | who imposed an off state: operator (drain) or system (failure) |
| pct        | `u64`          |         | filesystem percent full |
| used_gb    | `u64`          |         | filesystem used, GB |
| avail_gb   | `u64`          |         | filesystem available, GB |
| total_gb   | `u64`          |         | filesystem capacity, GB |
| reason     | `string`       |         | the imposing failure, when the system holds the volume |
| notes      | `string`       |         | notes |
| reserve_mb | `u64`          |         | free MB the committer keeps on the volume: the smaller of storereservemb and storereservepct of its size |
