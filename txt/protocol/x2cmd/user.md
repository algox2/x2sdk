## user - List, create and change the principals that sign in


### Syntax
<a href="#syntax"></a>
```usage
user: List, create and change the principals that sign in
Usage: user [[-name:]<regx>] [options]
    OPTION        TYPE    DFLT  COMMENT
    -n                          Show numeric output (default: human-readable)
    -ssim                       Print raw ssim tuples instead of a table
    -help                       Display help and exit; alias -h
    -u                          Use unreliable channel (debugging)
    -count                      Show line count
    -v                          Verbose output
    [name]        regx    "%"   Users to show or change
    -whoami                     Show the calling user only
    -create                     (action) Create the named user and print its first token
    -update                     Set attributes on an existing user
    -homedir      string  ""    Home directory
    -maxstream    int     -1    Cap on streams owned; 0 = unlimited
    -maxuserproc  int     -1    Cap on userprocs held; 0 = unlimited
    -maxshmmb     int     -1    Cap on shm MB at one attach point; 0 = unlimited
    -maxopen      int     -1    Cap on streams held open; 0 = unlimited
    -passhash     string  ""    Crypt hash of the new password, as x2cli's passwd verb computes it
    -addrole      string  ""    (action) Join the user to this role
    -delrole      string  ""    (action) Remove the user from this role
    -maxsession   int     -1    Cap on sessions held at once; 0 = unlimited
    -scram...     string        (with -create or -update) SCRAM credential, as x2cli passwd computes it
    -confine      string  ""    Isolation of the user's userprocs, as in byoj:podman:<container>; root only
    -enable       string  ""    (with -create or -update) Y or N: allow logins and userprocs; root only
    -maxholdmb    int     -1    Cap on partition MB the user's cuts hold behind eof; 0 = the topology's
    -del                        (action) Delete the named user, its credentials, roles and rules; root
    -kvstream     string  ""    (with -create or -update) Keyed stream of RESP GET, SET and DEL
    -oidc         string  ""    (with -create or -update) Bind the user to this issuer, or - to unbind
```

### Description
<a href="#description"></a>

`user` lists, creates and changes the principals that sign in.  A user is who a
session authenticates as.  Each user carries limits on what it may hold: streams
owned, user processes, shared memory attached, streams open at once and sessions at
once.  A limit of 0 means unlimited.

`-whoami` shows the caller, which is how a session finds out who it is
authenticated as.  `-create` makes a principal, mints its first token and prints
the token as an `x2rest.Token` row beside the user row, so one command yields an
account that can log in; the secret appears in that answer alone, and `token
-create` mints another.  `-oidc:<issuer>`, beside `-create` or `-update`, binds
the user to an OIDC issuer, whose JWTs then log it in (see [oidc](oidc.md)); it
takes `w` on `/sys/cap/user`, never binds root or anon, and `-create -oidc` mints
no token; `-update -oidc:-` removes the binding.  A bound user sets itself no password or SCRAM key, and mints itself no
token: an administrator does.  `-update` changes an existing principal.
`-addrole` and `-delrole` move a user in and out of a role, which is how
permissions are granted in practice: rules are written for roles, and membership is
what a user is given.

`-passhash` sets the password, and takes the hash rather than the password.
Computing it is what x2cli's `passwd` verb does, so that a password never appears in
a command line the audit stream records.  The hash is SHA-512 crypt at 50000 rounds
(`$6$rounds=50000$<salt>$<digest>`); a hash at another cost, crypt's default included,
is refused.  A login still checks a default-cost row that a dataset holds.  Administering another principal requires
write on `/sys/cap/user`.

`-enable:N` disables a user, and `-enable:Y` enables it again.  The gateway
refuses a disabled user's login whatever credential it presents.  The user also
loses every client session it holds and runs no userproc.  An enable brings the
userprocs back.
Only x2's `root` sets the mark, and a root or anon user stays enabled.  `bench`
is disabled when the cluster is created, so a cluster that runs benchmarks
enables it once: `user bench -update -enable:Y`.

`-del` deletes one user, and only x2's `root` runs it.  It refuses while a row acts under
the user's name, and names each one: a path the user owns, its home included, a userproc
or named session it holds, a JetStream consumer it made, and a JetStream stream whose
sources or republish run as it.  Removing data is an act of its own, so remove or hand
over each first: `path -del`, `acl -update -owner`, `userproc -del`, `session -del` or the
JetStream API.
Otherwise the user's ACL rules and roles go, and an `x2db.userdel` row records the
delete.  While that row stands, every gateway refuses the user's logins and ends its
sessions, and the cluster refuses to give the name new state: an ACL rule, an owned entry,
a role, a password or a token.  A repeated `-del` waits for the same delete.  The gateway beside the office then removes the user's tokens, passwords,
SCRAM keys, OIDC issuer binding, OAuth codes, MCP pages and row bounds, then the user, its principal and the
`x2db.userdel` row.  The command answers once the principal is gone, so the name is free
for `-create` at once, and a user made again under it holds none of the old credentials.
With no gateway beside the office, the command ends with an error after half the command
deadline (`X2CMDDEADLINE`, ten seconds by default), and the delete finishes when one runs.  A root or anon user stays.

```
user alice -del
```

`-scram` sets a SCRAM credential, which x2cli's `passwd` verb also computes.  Its
value is `<mech>,<iterations>,<salt>,<stored_key>,<server_key>`, with the salt and
both keys in base64.  Give one `-scram` per mechanism.  `-scram:<mech>,-` removes
the user's credential of that mechanism.

`-kvstream:<path>` names the keyed stream that the gateway's RESP GET, SET and
DEL of the user read and write.  The value is an absolute path; an empty value
means `/public/imdb`.  The user sets it on its own row, as `-homedir`, and w on
`/sys/cap/user` sets it on any row.  The setting grants nothing: each RESP
command checks the verb on the stream.

```
user alice -update -kvstream:/home/alice/kv
```

### Sample output
<a href="#sample-output"></a>
```
user
principal  id     root  anon  homedir        maxstream  nstream  maxuserproc  nuserproc  maxshmmb  shmmb  maxopen  nopen  from       maxsession  nsession  confine     enable  maxholdmb  holdmb  kvstream
alice      4      N     N     /home/alice    0          0        0            0          0         0      0        0      x2txn-0-0  0           0         confined    Y       0          0
anon       1,000  N     Y     /public        10,000     0        0            0          0         0      0        0      x2txn-0-0  4,096       0         confined    Y       0          0
bench      11     N     N     /public        0          0        0            0          0         0      0        0      x2txn-0-0  1,024       0         unconfined  N       0          0
bob        5      N     N     /home/bob      0          0        0            0          0         0      0        0      x2txn-0-0  0           0         confined    Y       0          0
charlie    6      N     N     /home/charlie  0          0        0            0          0         0      0        0      x2txn-0-0  0           0         confined    Y       0          0
root       0      Y     N                    0          27       0            0          0         0      0        0      x2txn-0-0  0           1         unconfined  Y       0          0
ui         10     N     N                    0          0        0            0          0         0      0        0      x2txn-0-0  4,096       0         confined    Y       0          0
x2sup.proc  proc:x2gw-0-0  status:Exited  code:0
x2sup.proc  proc:x2txn-0-0  status:Exited  code:0
x2sup.proc  proc:x2mon-0-0  status:Exited  code:0
x2sup.proc  proc:x2cmt-0-0  status:Exited  code:0
```

### REST endpoint
<a href="#rest-endpoint"></a>
`user` is answered by every process matching `x2txn-%-0`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field       | Type     | Default | Comment |
| ----------- | -------- | ------- | ------- |
| name        | `string` | "%"     | (regx) Users to show or change |
| whoami      | `bool`   |         | Show the calling user only |
| create      | `bool`   |         | (action) Create the named user and print its first token |
| update      | `bool`   |         | Set attributes on an existing user |
| homedir     | `string` | ""      | Home directory |
| maxstream   | `i32`    | -1      | Cap on streams owned; 0 = unlimited |
| maxuserproc | `i32`    | -1      | Cap on userprocs held; 0 = unlimited |
| maxshmmb    | `i32`    | -1      | Cap on shm MB at one attach point; 0 = unlimited |
| maxopen     | `i32`    | -1      | Cap on streams held open; 0 = unlimited |
| passhash    | `string` | ""      | Crypt hash of the new password, as x2cli's passwd verb computes it |
| addrole     | `string` | ""      | (action) Join the user to this role |
| delrole     | `string` | ""      | (action) Remove the user from this role |
| maxsession  | `i32`    | -1      | Cap on sessions held at once; 0 = unlimited |
| scram       | `string` |         | (with -create or -update) SCRAM credential, as x2cli passwd computes it |
| confine     | `string` | ""      | Isolation of the user's userprocs, as in byoj:podman:<container>; root only |
| enable      | `string` | ""      | (with -create or -update) Y or N: allow logins and userprocs; root only |
| maxholdmb   | `i32`    | -1      | Cap on partition MB the user's cuts hold behind eof; 0 = the topology's |
| del         | `bool`   |         | (action) Delete the named user, its credentials, roles and rules; root |
| kvstream    | `string` | ""      | (with -create or -update) Keyed stream of RESP GET, SET and DEL |
| oidc        | `string` | ""      | (with -create or -update) Bind the user to this issuer, or - to unbind |

#### GET /api/v1/user
<a href="#get-api-v1-user"></a>

List, create and change the principals that sign in

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/user
```

**Response** (`x2rest.User`):

| Field       | Type     | Default | Comment |
| ----------- | -------- | ------- | ------- |
| principal   | `string` |         |  |
| id          | `u32`    |         |  |
| root        | `bool`   |         | Bypasses the ACL walk at the gateway |
| anon        | `bool`   |         | Identity of an unauthenticated session |
| homedir     | `string` | ""      | Cwd at login |
| maxstream   | `u32`    |         | Cap on owned streams (0 = unlimited) |
| nstream     | `u32`    |         | Streams the user owns now |
| maxuserproc | `u32`    |         | Cap on userprocs held; 0 = unlimited |
| nuserproc   | `u32`    |         | Userprocs held now |
| maxshmmb    | `u32`    |         | Cap on bridge shm MB; 0 = unlimited |
| shmmb       | `u32`    |         | Bridge shm MB held now |
| maxopen     | `u32`    |         | Cap on streams held open; 0 = unlimited |
| nopen       | `u32`    |         | Streams the user holds open now |
| from        | `string` |         | source process |
| maxsession  | `u32`    |         | Cap on sessions held at once; 0 = unlimited |
| nsession    | `u32`    |         | Sessions the user holds now |
| confine     | `string` | ""      | Loosest isolation the user's userprocs run under, with its jail |
| enable      | `bool`   |         | The user may log in and run userprocs |
| maxholdmb   | `u32`    |         | Cap on partition MB the user's cuts hold behind eof; 0 = the topology's |
| holdmb      | `u32`    |         | Partition MB the user's cuts hold behind eof now |
| kvstream    | `string` | ""      | Keyed stream of RESP GET, SET and DEL; empty = /public/imdb |
