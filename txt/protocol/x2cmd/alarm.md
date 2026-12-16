## alarm - Show the fault conditions observed on the cluster's objects


### Syntax
<a href="#syntax"></a>
```usage
alarm: Show the fault conditions observed on the cluster's objects
Usage: alarm [[-name:]<regx>] -descr:<string> [options]
    OPTION     TYPE    DFLT  COMMENT
    -n                       Show numeric output (default: human-readable)
    -ssim                    Print raw ssim tuples instead of a table
    -help                    Display help and exit; alias -h
    -u                       Use unreliable channel (debugging)
    -count                   Show line count
    -v                       Verbose output
    [name]     regx    "%"   Alarm key pattern, code@objtype.objinst
    -all                     Show historic (cleared) alarms too; default shows only active (raised)
    -update                  (action) Apply -flag to the named cmdraise alarm
    -flag      string  ""    (with -update) raised or cleared
    -feed                    (action) Feed -readings to the named alarm, exercising its debounce
    -readings  string  ""    (with -feed) one reading per char, 1 = condition present
    -purge                   Drop historic (cleared) alarms
    -descr     string        (with -update or -feed) condition text carried into the description
```

### Description
<a href="#description"></a>

`alarm` shows the cluster's fault-management alarms.  An alarm names a condition
and the object it was observed on, and it is raised when the condition appears and
cleared when it goes away, so the default listing is the set of conditions holding
now.  `-all` adds the ones already cleared, which is the history.

Alarms are published on `/sys/alarm`, so the list survives a restart of the
process that reports it.

`-update -flag:raised|cleared` and `-feed` drive an alarm by hand and are
accepted only for alarms declared as command-raisable, which exist so an operator
can exercise a notification path without waiting for the condition.  Both act on
the alarm the positional argument names, as `code@sys.<node>.cmd`, the key a
command raises on a node; `test_exer@%` names it on every node.  A name that
matches no node's key, such as `test_exer@node-0.cmd` without its `sys.`, is
refused.  `-feed` pushes
the string of `-readings`, one character per observation, through the alarm's
debounce so the flap suppression can be watched working.  `-purge` drops the
cleared alarms and leaves the raised ones alone.  It writes a purge marker to
`/sys/alarm`, so the purge holds across a restart.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `alarm`.

### REST endpoint
<a href="#rest-endpoint"></a>
`alarm` is answered by every process matching `x2mon-%`.

Every endpoint below takes these parameters, as URL query parameters:

| Field    | Type     | Default | Comment |
| -------- | -------- | ------- | ------- |
| name     | `string` | "%"     | (regx) Alarm key pattern, code@objtype.objinst |
| all      | `bool`   |         | Show historic (cleared) alarms too; default shows only active (raised) |
| update   | `bool`   |         | (action) Apply -flag to the named cmdraise alarm |
| flag     | `string` | ""      | (with -update) raised or cleared |
| feed     | `bool`   |         | (action) Feed -readings to the named alarm, exercising its debounce |
| readings | `string` | ""      | (with -feed) one reading per char, 1 = condition present |
| purge    | `bool`   |         | Drop historic (cleared) alarms |
| descr    | `string` |         | (with -update or -feed) condition text carried into the description |

#### GET /api/v1/alarm
<a href="#get-api-v1-alarm"></a>

Show the fault conditions observed on the cluster's objects

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/alarm
```

**Response** ([x2db.Alarm](/txt/ssimdb/x2db/README.md)):

| Field           | Type       | Default | Comment |
| --------------- | ---------- | ------- | ------- |
| alarm           | `string`   |         | Alarm key: code@object |
| code            | `string`   |         | Alarm code |
| object          | `string`   |         | Alarmed object: objtype.objinst |
| objtype         | `string`   |         | Alarmed object type |
| objinst         | `string`   |         | Alarmed object instance |
| objprefix       | `string`   |         | Node of the alarmed object instance: the part of objinst before its first dot |
| objname         | `string`   |         | Human-facing name of the alarmed object; empty when its key is its name |
| flag            | `Flag`     |         | Flag: raised or cleared |
| severity        | `Severity` |         | Perceived severity |
| n_occurred      | `i32`      |         | How many times the alarm occurred since first_time |
| first_time      | `UnTime`   |         | Time of first occurrence |
| last_time       | `UnTime`   |         | Time of last occurrence |
| clear_time      | `UnTime`   |         | Time when the alarm has beed cleared (only for cleared alarms |
| update_time     | `UnTime`   |         | Time of last update |
| objtype_summary | `string`   |         | Object type explained |
| summary         | `string`   |         | Alarm summary from inventory |
| description     | `string`   |         | Alarm message from object |
| metric          | `string`   |         | Metric whose reading raised the alarm; empty when no metric carries it |
| shelved         | `bool`     | false   | RFC 8632 shelving: published but hidden from the default operator view |
| n_flap          | `u32`      |         | Reading transitions absorbed by the debounce window |
| alerted         | `bool`     |         | The raise of this episode was announced (alert.raise); its clear is then announced |
| runid           | `u64`      |         | The monitor run that wrote this record (x2mon's runid); 0 from any other writer |
| from            | `string`   | ""      | source process |
| objlocal        | `string`   |         | Alarmed object instance past objprefix: the object on its node (a proc's bareproc) |
