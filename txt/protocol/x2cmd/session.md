## session - Show who a socket authenticated as, and the state behind it


### Syntax
<a href="#syntax"></a>
```usage
session: Show who a socket authenticated as, and the state behind it
Usage: session [[-name:]<regx>] [options]
    OPTION         TYPE    DFLT  COMMENT
    -n                           Show numeric output (default: human-readable)
    -ssim                        Print raw ssim tuples instead of a table
    -help                        Display help and exit; alias -h
    -u                           Use unreliable channel (debugging)
    -count                       Show line count
    -v                           Verbose output
    [name]         regx    "%"   Main filter
    -all                         List every session, not only the caller's own
    -create                      (action) Create a named session, whose end kills the userprocs attached to it
    -update                      (action) Apply the attributes given here to the selected sessions
    -del                         (action) End the named sessions and drop everything attached to them
    -notifystream  string  ""    (with -update) stream this session publishes its notifications to
```

### Description
<a href="#description"></a>

A session is the identity and state behind a connection: who authenticated, what
their working directory is, and what is attached to them.  A connection can come
and go while the session stands.

`session` alone shows the caller's own; `-all` adds every other session for a
caller holding r on `/sys/cap/conn`, because a session row says who is signed in.  `-create` makes a named session, a
standing box whose end takes with it the user processes attached to it -- which is
how a set of child processes is given a single lifetime.  `-del` ends sessions and
drops everything they hold.

`-update -notifystream` names the stream a session publishes its notifications to.

The filter is positional and comes first.  `session dev1.x2gw-0-0@1 -del` ends one
session; `session -update -notifystream /public/anon dev1.x2gw-0-0@1` does not,
because the word after the flag is the flag's value and the verb then acts on the
caller's own session.

### Sample output
<a href="#sample-output"></a>
```
session -ssim
x2rest.Session  from:x2gw-0-0  session:dev1.x2gw-0-0@2  sesstype:client  conn:dev1.x2gw-0-0/x2-0@2  ext_proc:ext-0-1  n_fetch:0  n_produce:0  n_prodgrp:0  inorder:N  user:root  cwd:""
x2rest.Session  from:x2gw-0-0  session:background  sesstype:named  conn:""  ext_proc:""  n_fetch:0  n_produce:0  n_prodgrp:0  inorder:""  user:root  cwd:/
x2rest.Session  from:x2gw-0-0  session:platform  sesstype:named  conn:""  ext_proc:""  n_fetch:0  n_produce:0  n_prodgrp:0  inorder:""  user:root  cwd:/
```

### REST endpoint
<a href="#rest-endpoint"></a>
`session` is answered by every process matching `x2gw-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field        | Type     | Default | Comment |
| ------------ | -------- | ------- | ------- |
| name         | `string` | "%"     | (regx) Main filter |
| all          | `bool`   | false   | List every session, not only the caller's own |
| create       | `bool`   | false   | (action) Create a named session, whose end kills the userprocs attached to it |
| update       | `bool`   |         | (action) Apply the attributes given here to the selected sessions |
| del          | `bool`   | false   | (action) End the named sessions and drop everything attached to them |
| notifystream | `string` | ""      | (with -update) stream this session publishes its notifications to |

#### GET /api/v1/session
<a href="#get-api-v1-session"></a>

Show who a socket authenticated as, and the state behind it

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/session
```

**Response** (`x2rest.Session`):

| Field     | Type     | Default | Comment |
| --------- | -------- | ------- | ------- |
| from      | `string` |         | source process |
| session   | `string` |         | session id |
| sesstype  | `string` |         | Session kind: client or named |
| conn      | `string` |         | connection id |
| ext_proc  | `string` |         | External client proc id (ext_proc_id); correlates session with the stream member |
| n_fetch   | `u32`    |         |  |
| n_produce | `u32`    |         |  |
| n_prodgrp | `u32`    |         |  |
| inorder   | `string` |         | in-order delivery |
| user      | `string` |         | login user |
| cwd       | `string` |         | Current working directory |
