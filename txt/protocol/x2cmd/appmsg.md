## appmsg - Give an app's openacr layout a type number of the cluster


### Syntax
<a href="#syntax"></a>
```usage
appmsg: Give an app's openacr layout a type number of the cluster
Usage: appmsg [[-schema:]<string>] [options]
    OPTION      TYPE    DFLT  COMMENT
    -n                        Show numeric output (default: human-readable)
    -ssim                     Print raw ssim tuples instead of a table
    -help                     Display help and exit; alias -h
    -u                        Use unreliable channel (debugging)
    -count                    Show line count
    -v                        Verbose output
    [schema]    string  "%"   The layout's id on /sys/schema, or a pattern to list
    -create                   (action) Give the layout a type number, or report the one it has
    -layout...  string        Text of the layout the id names; the gateway adds it
```

### Description
<a href="#description"></a>

An app numbers its own openacr messages without regard to X2's numbers or to
another app's, so two apps on one cluster can pick the same number.
`appmsg <schemaid> -create` gives the layout stored on `/sys/schema` under
`<schemaid>` a type number of the cluster's own, from `0x80000000` up, and prints
the `x2db.appmsg` row that records it.  A layout keeps its number, so asking
again prints the same row.  Without `-create`, `appmsg` lists the numbers given,
selected by a pattern on the layout id.  A number is a permanent row, so
giving a new one takes w on the capability `/sys/cap/appmsg`, which every admin
holds.  `-create` on a layout that has a number reports it to any principal,
and a listing takes no grant.  The gateway answers `-create` once the number's
record on `/sys/schema` is acked, so a reader that meets the number can find
it.

The office refuses a layout that `/sys/schema` lacks, one whose fields lie
outside the message, and one with a field whose type is the message itself or
a message or message header the cluster knows, since the client library
translates the outermost app header alone.  A layout names a field's type by its
ctype, so a field of an app message that has no number passes as a plain struct.
The gateway fetches the layout from `/sys/schema` before the office sees the
command, and then stores the row on `/sys/schema` under `appmsg/<type>`, where
a reader looks a number up.  The client library sends this command when an app
registers a layout, and translates between the app's numbers and the cluster's
([payload schemas](/txt/x2/msgschema.md)).

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `appmsg`.

### REST endpoint
<a href="#rest-endpoint"></a>
`appmsg` is answered by every process matching `x2txn-%-0`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field  | Type     | Default | Comment |
| ------ | -------- | ------- | ------- |
| schema | `string` | "%"     | The layout's id on /sys/schema, or a pattern to list |
| create | `bool`   | false   | (action) Give the layout a type number, or report the one it has |
| layout | `string` |         | Text of the layout the id names; the gateway adds it |

#### GET /api/v1/appmsg
<a href="#get-api-v1-appmsg"></a>

Give an app's openacr layout a type number of the cluster

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/appmsg
```

**Response** ([x2db.Appmsg](/txt/ssimdb/x2db/README.md)):

| Field   | Type       | Default | Comment |
| ------- | ---------- | ------- | ------- |
| appmsg  | `SchemaId` |         | The layout's id on /sys/schema |
| type    | `u32`      |         | The type number, from 0x80000000 up |
| ctype   | `string`   |         | The ctype the layout lays out |
| comment | `Comment`  |         |  |

#### POST /api/v1/appmsg
<a href="#post-api-v1-appmsg"></a>

Give an app's openacr layout a type number of the cluster

```bash
curl -s -X POST http://<gateway>:<httpport>/api/v1/appmsg
```

**Response** ([x2db.Appmsg](/txt/ssimdb/x2db/README.md)):

| Field   | Type       | Default | Comment |
| ------- | ---------- | ------- | ------- |
| appmsg  | `SchemaId` |         | The layout's id on /sys/schema |
| type    | `u32`      |         | The type number, from 0x80000000 up |
| ctype   | `string`   |         | The ctype the layout lays out |
| comment | `Comment`  |         |  |
