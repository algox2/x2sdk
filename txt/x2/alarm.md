## X2 Alarms
<a href="#x2-alarms"></a>

An alarm signifies an undesirable state in an object that requires
corrective action.  The concept follows the fault-management model of
[RFC 8632](https://datatracker.ietf.org/doc/html/rfc8632), adapted to the
platform's needs.  An alarm reports a condition of the environment that an
operator can act on.

### Concepts
<a href="#concepts"></a>

An alarm is a state on an object, not a discrete notification.  The
object is identified as `objtype.objinst`, for example a process or a
storage volume.  The alarm code identifies one possible undesirable
condition of that object.  The pair of code and object names one alarm
instance: the alarm key is `code@objtype.objinst`.

An alarm is either raised or cleared.  A raised alarm is called active;
a cleared alarm is called historic.  Severity (critical, major, minor)
is orthogonal to the raised/cleared status: a cleared alarm keeps its
severity.  The platform raises an alarm when it observes the condition.  A few
conditions have no observer inside the platform, and the inventory marks those
codes `cmdraise`: their raise arrives from the outside publisher that does
observe them, through the `alarm` verb.  No other code can be raised that way,
so an operator reading the table is reading observed conditions and not typed
ones.  A cleared alarm that recurs reuses its record, so the record carries the
occurrence count and the times of first and last occurrence.

### The inventory
<a href="#the-inventory"></a>

The table `x2db.alm` lists every alarm code the system can raise, with its
assigned severity and a summary that defines the code for untrained personnel.
The columns below show each code with its severity, its two debounce windows in
seconds (see Debounce), whether the `alarm` verb can raise it (`cmdraise`) and
whether it reports the host that x2 runs on (`env`).  An `env` alarm raises only
on a topology with `envmon`.  [alarm-code.md](/txt/x2/alarm-code.md) gives each
code's summary and explains it.

```ssim
inline-command: acr x2db.alm -report:N | ssimfilt -t -field:alm -field:severity -field:raisesec -field:clearsec -field:cmdraise -field:env
ALM                 SEVERITY  RAISESEC  CLEARSEC  CMDRAISE  ENV
addr_absent         major     60        10        N         N
appender_offline    critical  60        20        N         N
badcookie           major     10        30        N         N
bench_degraded      minor     0         0         Y         N
board_private       major     20        20        N         N
bp_forfeit          major     20        20        N         N
cap_missing         major     0         20        N         Y
clock_unsync        major     60        10        N         Y
cmd_stall           major     20        20        N         N
cmt_offline         critical  20        20        N         N
commit_gap          major     0         20        N         N
commit_stall        major     20        20        N         N
conn_bound_reached  minor     0         30        N         N
core_short          major     0         20        N         N
count_mismatch      major     30        30        N         N
cursor_timeout      minor     10        30        N         N
dedup_cut           minor     0         30        N         N
dedup_short         major     0         20        N         N
droprequest_full    minor     10        30        N         N
elect_quorum_lost   critical  20        20        N         N
fault_active        major     0         0         N         N
hugepage_short      minor     0         20        N         Y
ib_cm_err           major     0         30        N         N
ib_recv_err         critical  0         30        N         N
ib_srq_low          minor     20        60        N         N
mem_full            critical  0         0         N         Y
mem_high            minor     10        30        N         Y
member_lag          minor     10        30        N         N
node_down           major     20        20        N         N
open_bound_reached  minor     10        30        N         N
open_timeout        major     0         30        N         N
partclose_stall     major     0         30        N         N
proc_blocked        major     10        0         N         N
proc_mem_full       critical  0         0         N         N
proc_mem_high       minor     10        30        N         N
proc_offline        major     0         0         N         N
proc_stall          critical  20        20        N         N
read_err            major     0         30        N         N
read_slow           minor     10        30        N         N
records_lost        critical  10        20        N         N
redundancy_low      major     20        20        N         N
refill_nofloor      minor     0         60        N         N
refill_starve       minor     20        60        N         N
ret_forfeit         major     20        20        N         N
ret_hold            major     30        30        N         N
s3_refused          major     0         60        N         Y
sens_down           major     10        10        N         N
sens_stall          major     20        0         N         N
snf_flow_refused    major     5         5         N         N
space_full          critical  0         0         N         Y
space_low           minor     10        30        N         Y
storage_degraded    major     0         0         N         N
store_dup           major     0         30        N         N
sync_slow           minor     10        30        N         N
test_exer           major     0         0         Y         N
test_flap           major     2         2         Y         N
unmounted           major     0         0         N         Y
write_slow          minor     10        30        N         N

```

The code names the condition, in the system's own words, not a severity
tier in an abbreviation.  Where an alarm is driven by a counter, the code
is the counter's condition name: the counter `n_cursor_timeout` drives the
alarm `cursor_timeout`, and the gauge `ret_forfeit` drives `ret_forfeit` —
one term for one condition across the metric and alarm domains.  Where two
codes grade the same resource (`mem_high`/`mem_full`, `space_low`/
`space_full`), each names its own condition; the severity lives only in
the severity column.

The object type is one of `member` (a stream member), `net` (a network
interface of a process), `node`, `part` (a partition), `proc` (a process),
`storage` (a commit storage volume) and `sys` (the system).  The object instance
is prefixed with the node name, so an alarm key such as
`unmounted@storage.node-0./mnt/data-1/` is cluster-unique and names the exact
volume.

### Life of an alarm
<a href="#life-of-an-alarm"></a>

An alarm about a shared object, such as a node or a partition, shows once in the
cluster, not once per observer.  When a node dies, every surviving node sees it
down, and the cluster still shows a single `node_down` alarm for it.

Every announced change is published as an `fm.AlarmMsg` on the committed stream
`/sys/alarm`.  The stream holds the state of every alarm, so the alarm list
survives a restart of the process that reports it: a restarted process rebuilds
the list from the stream and then follows it for live updates.  An older message
never overrides a newer state.  A standing alarm republishes only when its
description text changes, and that refresh is throttled.

Each announced raise and clear also writes an alert (`alert.raise` or
`alert.clear`) to the `x2alarm` log category.  The alert is the operator-facing
event that escalation and external alerting hang off.

### Debounce
<a href="#debounce"></a>

During a load test, the `refill_starve` condition on a saturated node
came and went three times in ninety seconds.  Each cycle produced a
raise and a clear — six operator-facing transitions for one underlying
fact: the node was running at its limit and healing itself.  A condition
that recovers within its own duty cycle is not something an operator can
act on, yet each transition looked exactly like news.

The general problem: a detector reads a condition far faster than an
operator can respond to it, so the raw reading stream must be reduced to
the transitions worth a human's attention.  A reading is one observation
of the condition, and readings are never published.

The alarm's inventory row carries the answer: two time windows,
`raisesec` and `clearsec`.  A raise announces only once the condition
has stood for `raisesec`.  The raise run starts at the first over
reading and survives quiet gaps shorter than `clearsec` — a flapping
condition is a standing condition — so continuous flapping also raises
the alarm once the disturbance has lasted `raisesec`.  The run dies only
when quiet stands for `clearsec`, the alarm's own definition of gone.  A
clear announces only after `clearsec` of unbroken quiet, and any over
reading kills the pending clear on the spot; the two sides are
asymmetric because sickness is evidence while health is only the absence
of evidence.  A window of zero announces on the first reading, which
keeps edge-driven alarms exact.

A run that dies before its window was a flap: the condition healed
itself.  The flap is absorbed and counted on the alarm record (`n_flap`),
so sustained flapping stays visible on the record without ever paging.
The `/sys/alarm` stream, the alert log and every consumer of alarms see
only announced transitions.

### Shelving
<a href="#shelving"></a>

An X2 cluster is born shelved — out of service, in the telecom sense.
While the cluster is starting or restarting, readings reflect the
bringup, not conditions an operator acts on.  During this period every
alarm state change is marked shelved.  A shelved alarm is published like
any other, so the record exists everywhere and survives a restart, but
consumers hide it from the default view and it is never alerted.

The mode drops once, when the node has settled: it has reached ready, and
either the settle window has elapsed or no alarm stands.  At that moment
an alarm whose condition still stands is kept and shown.  An alarm whose
condition went away during the start is cleared.  A condition that persists
past the settle is therefore never lost: it simply stops being shelved.
A node that restarts leaves the standing alarms of its peers as they were.

### Correlation
<a href="#correlation"></a>

When one root cause implies other conditions on the same object, showing
all of them buries the cause.  The table `x2db.alm_suppress` records
which codes a raised code suppresses:

```ssim
inline-command: acr x2db.alm_suppress
x2db.alm_suppress  alm_suppress:mem_full/mem_high
x2db.alm_suppress  alm_suppress:proc_mem_full/proc_mem_high
x2db.alm_suppress  alm_suppress:sens_down/sens_stall
x2db.alm_suppress  alm_suppress:space_full/space_low
x2db.alm_suppress  alm_suppress:unmounted/space_full
x2db.alm_suppress  alm_suppress:unmounted/space_low
report.acr  n_select:6  n_insert:0  n_delete:0  n_ignore:0  n_update:0  n_file_mod:0  n_badline:0
```

Raising a code clears every code it suppresses on the same object, so
only the root-cause alarm is shown: an unmounted volume has no meaningful
free space, so `unmounted` suppresses both space alarms of that volume.

### Purge
<a href="#purge"></a>

Historic alarms accumulate.  The operator drops them by publishing a
purge marker — an `AlarmMsg` carrying the purge flag — on `/sys/alarm`.
Readers apply the marker by deleting their cleared alarms; active alarms
are unaffected.  Because the marker lives on the committed stream, purged
history stays purged across restarts.

The alarm list is also bounded on its own.  A cleared alarm about an
object that no longer exists stays in the list until a purge.  When the
list is full, a new alarm drops the oldest cleared one.  A raised alarm
is never dropped.

### Operator interface
<a href="#operator-interface"></a>

The `alarm` command (via `x2cli` or `GET /api/v1/alarm`) lists the
cluster-wide alarm list.  The default form shows active alarms — raised
and not shelved; `-all` includes historic and shelved records, `-purge`
publishes the purge marker, and `-update -flag:raised|cleared` raises or clears
the alarm the name selects — `alarm test_exer@% -update -flag:raised` exercises
the whole path end to end.
Only an alarm the platform never observes for itself may be named this
way; the inventory's `cmdraise` column records which those are, so an
alarm an operator reads is never one an operator could have typed.
The x2ui health page renders the same list with a worst-active-severity
rollup.  [alarm-code.md](/txt/x2/alarm-code.md) explains each code: what you
see, what it means for your data and clients, and what to do.  In x2ui, Open
alarm on an alarm row leads to the alarm's own page, which shows that section, a
chart of the metric the alarm names, and the alarms beside it.
