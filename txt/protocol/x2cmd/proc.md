## proc - Show every process the cluster runs, and start, stop or kill one


### Syntax
<a href="#syntax"></a>
```usage
proc: Show every process the cluster runs, and start, stop or kill one
Usage: proc [[-name:]<regx>]
    OPTION  TYPE  DFLT  COMMENT
    -n                  Show numeric output (default: human-readable)
    -ssim               Print raw ssim tuples instead of a table
    -help               Display help and exit; alias -h
    -u                  Use unreliable channel (debugging)
    -count              Show line count
    -v                  Verbose output
    [name]  regx  "%"   Main filter
    -start              Start matched process (child x2sup only)
    -stop               Stop matched process (child x2sup only)
    -kill               (action) kill matched procs; a module death takes the node down
```

### Description
<a href="#description"></a>

`proc` shows the process table -- every process the cluster runs, on which node,
with its memory, descriptors and scheduling counters -- and lets an operator act on
one.

`-start` and `-stop` reach only the processes a child supervisor owns.  `-kill`
kills the matching processes, and it exists for testing recovery: killing a module
process takes its node down, because a node that has lost one of its modules cannot
serve.  It requires write on `/sys/cap/proc`.

### Sample output
<a href="#sample-output"></a>
```
proc -ssim
x2rest.Proc  from:x2mon-0-0  proc:dev1.x2cmt-0-0  name:""  pid:***  MHz:***  n_fd:***  vm:***  data:***  ram:***  locked:0  hugetlb:***  vol_cs:***  nonvol_cs:***  state:""  by:""  reason:""
x2rest.Proc  from:x2mon-0-0  proc:dev1.x2gw-0-0  name:""  pid:***  MHz:***  n_fd:***  vm:***  data:***  ram:***  locked:0  hugetlb:***  vol_cs:***  nonvol_cs:***  state:""  by:""  reason:""
x2rest.Proc  from:x2mon-0-0  proc:dev1.x2mon-0-0  name:""  pid:***  MHz:***  n_fd:***  vm:***  data:***  ram:***  locked:0  hugetlb:***  vol_cs:***  nonvol_cs:***  state:""  by:""  reason:""
x2rest.Proc  from:x2mon-0-0  proc:dev1.x2sup-0-0  name:""  pid:***  MHz:***  n_fd:***  vm:***  data:***  ram:***  locked:0  hugetlb:***  vol_cs:***  nonvol_cs:***  state:""  by:""  reason:""
x2rest.Proc  from:x2mon-0-0  proc:dev1.x2txn-0-0  name:""  pid:***  MHz:***  n_fd:***  vm:***  data:***  ram:***  locked:0  hugetlb:***  vol_cs:***  nonvol_cs:***  state:""  by:""  reason:""
```

### REST endpoint
<a href="#rest-endpoint"></a>
`proc` is answered by every process matching `x2mon-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field | Type     | Default | Comment |
| ----- | -------- | ------- | ------- |
| name  | `string` | "%"     | (regx) Main filter |
| start | `bool`   |         | Start matched process (child x2sup only) |
| stop  | `bool`   |         | Stop matched process (child x2sup only) |
| kill  | `bool`   |         | (action) kill matched procs; a module death takes the node down |

#### GET /api/v1/proc
<a href="#get-api-v1-proc"></a>

Show every process the cluster runs, and start, stop or kill one

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/proc
```

**Response** (`x2rest.Proc`):

| Field     | Type     | Default | Comment |
| --------- | -------- | ------- | ------- |
| from      | `string` |         | source process |
| proc      | `string` |         |  |
| name      | `string` |         | userproc name (nickname); empty for topology procs |
| pid       | `i32`    |         |  |
| MHz       | `string` |         | CPU MHz (giveup rate) |
| n_fd      | `u32`    |         |  |
| vm        | `u64`    |         | virtual memory bytes |
| data      | `u64`    |         | bytes of vm the process holds privately: VmData plus VmStk |
| ram       | `u64`    |         | RSS bytes |
| locked    | `u64`    |         | locked memory bytes |
| hugetlb   | `u64`    |         | hugetlb bytes |
| vol_cs    | `u64`    |         |  |
| nonvol_cs | `u64`    |         |  |
| state     | `string` | ""      | Service state: on/off; empty = on |
| by        | `string` | ""      | Who imposed off: operator, or the system actor |
| reason    | `string` | ""      | Why the proc is offline |
