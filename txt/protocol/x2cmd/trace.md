## trace - Turn a process's diagnostic categories on and off, and list them


### Syntax
<a href="#syntax"></a>
```usage
trace: Turn a process's diagnostic categories on and off, and list them
Usage: trace [-name:]<string> [options]
    OPTION        TYPE    DFLT  COMMENT
    -n                          Show numeric output (default: human-readable)
    -ssim                       Print raw ssim tuples instead of a table
    -help                       Display help and exit; alias -h
    -u                          Use unreliable channel (debugging)
    -count                      Show line count
    -v                          Verbose output
    [name]        string        Category name pattern
    -update                     (action) Apply the attributes given here
    -enabled      string  ""    (with -update) Y turns the matched categories on, N turns them off
    -maxmsg       int     -1    (with -enabled:Y) maxmsg for the matched categories (0=disable)
    -window       int     -1    (with -enabled:Y) window for the matched categories
    -filter       string  ""    (with -enabled:Y) filter for the matched categories
    -negfilter    string  ""    (with -enabled:Y) negative filter for the matched categories
    -all                        Show disabled categories too, with each one's throttle
    -probe        int     0     (action) Print a probe line of N bytes, at most the publish allowance
    -payload_lim  int     -1    (with -update) Payload bytes a trace line prints; -1 = unchanged
```

### Description
<a href="#description"></a>

`trace` turns on the tracing categories a process emits and says what they are.
The positional argument is a pattern selecting them.  The listing shows the
categories that are on, and `-all` adds the ones that are off.

`-update -enabled:Y` turns the matched categories on and `-update -enabled:N`
off, and `-enabled:N` with no pattern stops all tracing.  The parameters of
`-enabled:Y` configure what it turns on.  `-maxmsg` bounds how many messages a
category emits before it stops itself, which is what keeps a trace on a busy
path from flooding the log, and `-window` sets the interval that bound applies
over.  `-filter` and `-negfilter` narrow a category to the messages matching, or
not matching, an expression.  `-update -payload_lim` sets how many payload bytes
each trace line of the process prints.

Tracing is per process: the command reaches the processes its `at` selects, so
tracing one process means directing the command at it.  Controlling tracing
requires write on `/sys/cap/trace`.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `trace`.

### REST endpoint
<a href="#rest-endpoint"></a>
`trace` is answered by the process the request arrives at.

Every endpoint below takes these parameters, as URL query parameters:

| Field       | Type     | Default | Comment |
| ----------- | -------- | ------- | ------- |
| name        | `string` |         | Category name pattern |
| update      | `bool`   |         | (action) Apply the attributes given here |
| enabled     | `string` | ""      | (with -update) Y turns the matched categories on, N turns them off |
| maxmsg      | `i32`    | -1      | (with -enabled:Y) maxmsg for the matched categories (0=disable) |
| window      | `i32`    | -1      | (with -enabled:Y) window for the matched categories |
| filter      | `string` | ""      | (with -enabled:Y) filter for the matched categories |
| negfilter   | `string` | ""      | (with -enabled:Y) negative filter for the matched categories |
| all         | `bool`   |         | Show disabled categories too, with each one's throttle |
| probe       | `i32`    | 0       | (action) Print a probe line of N bytes, at most the publish allowance |
| payload_lim | `i32`    | -1      | (with -update) Payload bytes a trace line prints; -1 = unchanged |

#### GET /api/v1/trace
<a href="#get-api-v1-trace"></a>

Turn a process's diagnostic categories on and off, and list them

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/trace
```

**Response** (`x2rest.Trace`):

| Field      | Type     | Default | Comment |
| ---------- | -------- | ------- | ------- |
| from       | `string` |         | source process |
| trace      | `string` |         | trace name |
| enabled    | `string` |         | enabled Y/N |
| filter     | `string` |         | trace filter |
| throttling | `string` |         | throttling Y/N |
| maxmsg     | `string` |         | max messages |
| window     | `string` |         | time window |
| totmsg     | `string` |         | total messages |
| comment    | `string` |         |  |

#### PUT /api/v1/trace
<a href="#put-api-v1-trace"></a>

Turn a process's diagnostic categories on and off, and list them

```bash
curl -s -X PUT http://<gateway>:<httpport>/api/v1/trace
```

**Response** (`x2rest.Trace`):

| Field      | Type     | Default | Comment |
| ---------- | -------- | ------- | ------- |
| from       | `string` |         | source process |
| trace      | `string` |         | trace name |
| enabled    | `string` |         | enabled Y/N |
| filter     | `string` |         | trace filter |
| throttling | `string` |         | throttling Y/N |
| maxmsg     | `string` |         | max messages |
| window     | `string` |         | time window |
| totmsg     | `string` |         | total messages |
| comment    | `string` |         |  |
