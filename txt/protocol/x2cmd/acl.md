## acl - Show and change who may read, write and create under each path


### Syntax
<a href="#syntax"></a>
```usage
acl: Show and change who may read, write and create under each path
Usage: acl [[-path:]<regx>] -user:<string> -addperm:<string> -owner:<string> -sticky:<string> -perprincipal:<string> [options]
    OPTION         TYPE    DFLT  COMMENT
    -n                           Show numeric output (default: human-readable)
    -ssim                        Print raw ssim tuples instead of a table
    -help                        Display help and exit; alias -h
    -u                           Use unreliable channel (debugging)
    -count                       Show line count
    -v                           Verbose output
    [path]         regx    "%"   Paths to read or change
    -user          string        Evaluate as this user (defaults to caller)
    -update                      (action) Apply the attributes given here to the named paths
    -addperm       string        (action) Add or replace a rule: <principal>:<perm>
    -delperm       string  ""    (action) Remove this principal's rule from the named paths
    -owner         string        (with -update) principal the named paths belong to
    -sticky        string        (with -update) Y sets, N clears the sticky bit on the named directories
    -perprincipal  string        (with -update) Y sets, N clears the per-principal bit on the named directories
    -eval                        Evaluate effective permissions on the named paths, broken down by principal
    -comment       string  ""    (with -addperm or -addbits) Text the rule carries; empty keeps the old text
    -addbits       string  ""    (action) Merge signed bits into a principal's rule: <principal>:<perm>
    -delbits       string  ""    (action) Clear signed bits from a principal's rule: <principal>:<perm>
```

### Description
<a href="#description"></a>

`acl` shows and changes the rules that decide who may read, write and create under
a path.  A rule names a principal and the permissions it grants there, and rules
are inherited down the tree, so a rule on `/public` reaches every entry beneath it.

`-eval` answers the question a reader usually has, which is not what rules exist
but what they add up to: it evaluates the effective permission on each named path
and breaks the answer down by principal, including the roles the caller belongs
to.  The user's row is what the caller's login holds there, the verbs every judge
grants it: root holds every verb, and a login on a token that withholds a verb
lacks it.  With `-user` naming another principal, the row is that principal's
own full rights.  Each role's row is what the rules naming that role grant.
Without `-eval` the command lists the rules themselves.

`-addperm <principal>:<perm>` writes a rule and `-delperm <principal>` removes one.
`-addbits <principal>:<perm>` merges the signed letters of `<perm>` into the rule and
keeps its other letters, and refuses (acl.bitsclash) a letter the rule holds with the
other sign, so no verdict is erased.  `-delbits <principal>:<perm>` clears the letters it
names with that sign, and a rule left with no letter is removed.  Neither stands beside
another rule verb or `-update`; the Kafka ACL APIs edit rules this way, one binding per
letter.
`-comment:<text>` beside `-addperm` or `-addbits` gives the rule its text; without it, a
rule keeps the old one's text.  A `-comment` without either is refused.
`-update` records the attributes given beside it -- `-owner`, which names the
principal that administers the entry's own ACL, and `-sticky`, which stops a
non-owner from removing entries in a directory they may write to.

A rule may also sit on a key address, `<path>[<prefix>]`, where it covers the
keys of the stream's keyed index that start with the prefix.  An empty prefix
covers every key.  Rules on a stream's key addresses apply after the stream's
own rules, shortest prefix first, so a principal may read a stream's keys
without reading the stream:

```
acl '/public/kv[orders:]' -addperm:alice:+r
acl '/sys/cmd[]' -eval -user:alice
```

The listing names each rule `<addr>,<principal>`, as in `/public,root` or
`/public/kv[orders:],alice`.

Each node log stream `/sys/log-<n>` carries its own closure, `/sys/log-<n>,all` with
perm `-r`, and the grant-back `/sys/log-<n>,admin` with perm `+r`, so root and the
holders of the role `admin` read a node's log, whatever a rule on `/sys` grants: a log
line can name a principal or carry a command's text.  A new cluster and a new node
get both rules.  Where the closure is missing, the office writes it back, after the
grant-back cut to the verbs admin holds on the stream at that moment.  While the
closure stands, the office writes nothing: a deleted admin rule stays deleted, and a
rule you write for either key stands as you wrote it:

```
acl /sys/log-0 -addperm:all:+r
```

### Sample output
<a href="#sample-output"></a>
Effective permissions on one path, broken down by principal

```
acl /public -eval
from       acl            principal  path     perm  addr     comment
x2txn-0-0  /public,root   root       /public  rwc   /public
x2txn-0-0  /public,all    all        /public  rwc   /public
x2txn-0-0  /public,admin  admin      /public        /public
```

### REST endpoint
<a href="#rest-endpoint"></a>
`acl` is answered by every process matching `x2txn-%-0`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field        | Type     | Default | Comment |
| ------------ | -------- | ------- | ------- |
| path         | `string` | "%"     | (regx) Paths to read or change |
| user         | `string` |         | Evaluate as this user (defaults to caller) |
| update       | `bool`   |         | (action) Apply the attributes given here to the named paths |
| addperm      | `string` |         | (action) Add or replace a rule: <principal>:<perm> |
| delperm      | `string` | ""      | (action) Remove this principal's rule from the named paths |
| owner        | `string` |         | (with -update) principal the named paths belong to |
| sticky       | `string` |         | (with -update) Y sets, N clears the sticky bit on the named directories |
| perprincipal | `string` |         | (with -update) Y sets, N clears the per-principal bit on the named directories |
| eval         | `bool`   |         | Evaluate effective permissions on the named paths, broken down by principal |
| comment      | `string` | ""      | (with -addperm or -addbits) Text the rule carries; empty keeps the old text |
| addbits      | `string` | ""      | (action) Merge signed bits into a principal's rule: <principal>:<perm> |
| delbits      | `string` | ""      | (action) Clear signed bits from a principal's rule: <principal>:<perm> |

#### GET /api/v1/acl
<a href="#get-api-v1-acl"></a>

Show and change who may read, write and create under each path

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/acl
```

**Response** (`x2rest.Acl`):

| Field     | Type     | Default | Comment |
| --------- | -------- | ------- | ------- |
| from      | `string` |         | source process |
| acl       | `string` |         |  |
| principal | `string` |         |  |
| path      | `string` |         |  |
| perm      | `string` |         | rw/r/w (empty = denied) |
| addr      | `string` |         | What the rule is on: the path, or a key address of it, <path>[<prefix>] |
| comment   | `string` |         |  |
