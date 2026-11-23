## role - List and create the principals other principals belong to


### Syntax
<a href="#syntax"></a>
```usage
role: List and create the principals other principals belong to
Usage: role [[-name:]<regx>]
    OPTION   TYPE  DFLT  COMMENT
    -n                   Show numeric output (default: human-readable)
    -ssim                Print raw ssim tuples instead of a table
    -help                Display help and exit; alias -h
    -u                   Use unreliable channel (debugging)
    -count               Show line count
    -v                   Verbose output
    [name]   regx  "%"   Roles to show
    -create              (action) Create the named role
```

### Description
<a href="#description"></a>

A role is a principal that other principals belong to, so a rule written for the
role reaches every member.  `role` lists them and creates new ones; `user -addrole`
puts a user into one.

Every user belongs to `all`, which is what a rule granting something to everybody
is written against.  Creating a role requires create on `/sys/cap/user`.

### Sample output
<a href="#sample-output"></a>
```
role
from       principal
x2txn-0-0  admin
x2txn-0-0  all
x2txn-0-0  auditor
```

### REST endpoint
<a href="#rest-endpoint"></a>
`role` is answered by every process matching `x2txn-%-0`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field  | Type     | Default | Comment |
| ------ | -------- | ------- | ------- |
| name   | `string` | "%"     | (regx) Roles to show |
| create | `bool`   |         | (action) Create the named role |

#### GET /api/v1/role
<a href="#get-api-v1-role"></a>

List and create the principals other principals belong to

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/role
```

**Response** (`x2rest.Role`):

| Field     | Type     | Default | Comment |
| --------- | -------- | ------- | ------- |
| from      | `string` | ""      | source process |
| principal | `string` |         |  |
