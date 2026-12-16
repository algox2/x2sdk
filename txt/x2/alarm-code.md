## X2 alarm codes
<a href="#x2-alarm-codes"></a>
An alarm names a condition and the object it was observed on.  This page
explains each condition: what you see, what it means for your data and clients,
and what to do about it.  The alarm concept, the severity of each code and the
windows that decide when an alarm raises are in [alarm.md](/txt/x2/alarm.md).

An alarm row carries the code, the object and a description.  The code says
which condition stands.  The object says where it stands: a process, a
partition, a member, a storage volume, a node or the system.  The description
gives the exact condition that the monitor saw, such as the threshold it
crossed.  An alarm raised by a metric also carries that metric's key, and x2ui
charts it beside the alarm.

Each section below opens with the code and its summary, as the `alarm` command
prints them.

### Alarm codes
<a href="#alarm-codes"></a>
#### addr_absent -- Fabric address absent: the node sends and hears nothing on it
<a href="#addr_absent"></a>
A transaction or commit process binds its fabric endpoints to the address that the
topology gives its node's fabric interface.  When the host does not hold that
address, at start or later, the process keeps running, but every datagram it sends
through the interface is dropped and counted on `send_drop`, and no peer reaches
it.  The object names the node and the address, as in
`addr_absent@net.node-1.10.0.1.5`.  The alarm raises after the address has been
absent for 60 seconds and clears 10 seconds after the host holds it.  Once the
address returns, each process measures the interface's MTU and sends at its size.

Causes:

- A DHCP client or another network manager deleted a static address, as cloud-init's
  dhcpcd does an hour after boot.  Check: `ip addr` on the node; the address is
  missing from the interface.
- The topology names an address the host never held.  Check: `node -ssim` against
  `ip addr`.

Put the address back on the interface; the process needs no restart.

#### appender_offline -- Partition offline: it accepts no new data
<a href="#appender_offline"></a>
The partition has no writer attached, so it accepts no new data.  Publishes to it
wait until the cluster attaches a writer.  The object is the partition, keyed by
its path, as in `appender_offline@part.node-0./sys/txn/part-3`.  The alarm raises
after the partition has stood without a writer for 60 seconds, which is longer
than a normal change of writer takes.  The description ends in `an assignment
stands unattached` or `and none is assigned`.

Causes:

- An assignment stands that never attached.  Check: `part <partition> -ssim`;
  the description reads `an assignment stands unattached` and `state` reads
  `attach`.
- A committer of the partition is silent while its node is up.  Check: `alarm
  -ssim`; a `cmt_offline` or `partclose_stall` stands beside it, and `stream
  <partition> -cmt -own:N -ssim` lists the committers to check.
- A change of writer is in progress and will finish.  Check: `part <partition>
  -ssim` a few times; `state` moves from `vote` or `closing` to `open`, and the
  alarm clears 20 seconds later.

A partition configured closed raises no alarm.  A cluster that lost its majority
raises `elect_quorum_lost` instead, so this alarm says the cluster is whole and the
fault lies nearer the partition.

#### badcookie -- Datagrams without this cluster's fabric cookie: dropped
<a href="#badcookie"></a>
Every cluster holds a fabric cookie, 8 random bytes that change with its
filesystem id (fsid), and each node tags its network traffic with it.  A
transaction process (`x2txn`) drops any datagram that carries another cookie and
counts it on `n_badcookie`.  The nodes on the two
sides exchange no data, and every process keeps reporting healthy.  A node that
hears no peer with its own cookie logs `x2txn.foreigncookie` with the remedy,
once its peers have been silent for the topology's `nodetimeout` and then once a
minute.  The alarm names
`net.<node>.<proc>`, the process that dropped the datagrams.  It raises after the
process has dropped 10 or more a second for 10 seconds.  It clears after 30 seconds
with fewer.

Causes:

- A node was redeployed with a fresh filesystem, so it no longer shares the
  cluster's identity and cookie.  Check: compare `<reldir>/x2fs/X2GUID` on each node with
  `x2node`; the node whose file differs is cut off, its processes sit in
  `wait_startup`, and its log names `x2txn.foreigncookie`.
- Another environment shares this cluster's network groups and ports.  Check:
  grep the node logs for `x2txn.badcookie`; its `src` names the sending
  process.
- A process on a node that never read the instance directory sends to the
  fabric ports.  Check: the `src` of `x2txn.badcookie` names no process of the
  topology.

Give a redeployed node the cluster's identity by cloning it from a peer.
`x2diag metric` reports a nonzero `n_badcookie` even after the alarm clears.

#### bench_degraded -- Bench judge failed a repetition on pace, memory, or throughput
<a href="#bench_degraded"></a>
A soak campaign raises this alarm when one repetition breaks a bound set for the
run.  The campaign raises it with `alarm bench_degraded@% -update -flag:raised`,
so the alarm names `sys.<node>.cmd`, the node that took the command.  The
description carries the verdict: `slowdown`, `memgrowth` or `speed`, the measured
ratio and the bound.  The campaign clears the alarm at its next clean repetition.
Clients of the cluster see no effect.

Causes:

- The repetition ran slower than its baseline allows.  Check: the description;
  `slowdown <ratio> max <max_slowdown>` names a run time over the bound.
- A node's memory grew past the bound since the warmup.  Check: the description;
  `memgrowth <ratio> max <max_memgrowth>` is this case.
- Throughput fell below the bound.  Check: the description; `speed <ratio> min
  <min_speed> on cmt` or `on gw` names the byte counters that sagged.

The alarm reports a judgment about a test run.  A campaign stopped while the
alarm stands leaves it raised; clear it with `alarm bench_degraded@% -update
-flag:cleared`.

#### board_private -- Not enough /dev/shm: delivery on this node copies each record
<a href="#board_private"></a>
A transaction process (`x2txn`) could not create its shared memory region in
`/dev/shm` and runs on a private one.  The node stays up, but each local reader
receives a copy of every record, which costs memory and speed.  The alarm names
the process (`objtype` proc, `objinst` its proc id, such as `x2txn-0-0`) and reads
the metric `n_board_private`.  It raises once the condition has stood for 20
seconds and clears 20 seconds after the process runs on shared memory again.

Causes:

- `/dev/shm` is smaller than the region, or the region would leave less than a
  tenth of it free.  Check: the supervisor log carries `lib_ams.board_too_big`
  with `size` above `shm_avail`.
- Other files fill `/dev/shm`, such as several nodes of one development topology
  on one host.  Check: `df -h /dev/shm` on the host; the used space exceeds what
  this node needs.

Free or enlarge `/dev/shm`, then restart the node.  The alarm clears when the
process starts with its region.  The region's size comes from the topology's
`boardmb`, which is fixed when the cluster is created.

#### bp_forfeit -- Slow reader lost its hold on history: it fell too far behind
<a href="#bp_forfeit"></a>
A userproc that states a band with `userproc -backpressure:A-B` makes the
publishers of the streams it reads wait while it catches up.  When the reader
falls B records behind the end of the stream, the cluster stops holding
publishers for it.  The reader goes on as an ordinary reader and catches up on its
own, and publishers no longer wait for it.  The alarm names the process that serves
the reader (`objtype` proc) and counts forfeits in the metric `n_bp_forfeit`.  It
raises when forfeits recur for 20 seconds and clears after 20 seconds without one.

Causes:

- The reader stopped or slowed while publishers kept sending, so the partition
  ran past the band.  Check: `stream <s> -member -ssim`; the reader's read row
  lacks `flags:backpressure` and its `seq` trails eof by more than B.
- The band is too narrow for the publishers' bursts.  Check: `userproc <name>
  -ssim`; the gap between A and B in `backpressure` is smaller than one burst of
  records.

The hold resumes once the reader is back within A records of the end.  Widen the
band with `userproc <name> -update -backpressure:A-B`.

#### cap_missing -- Process lacks a capability its configuration needs
<a href="#cap_missing"></a>
A process runs without a Linux capability that its configuration uses.  Without it
the process can fail to open its network stack or a port.  The node start script
runs x2tune, which sets each program's file capabilities from `x2db.progcap`.  A
start whose x2tune could not run as root leaves them unset.  The alarm names the
process (`objtype` proc, `objinst` its proc id, such as `x2gw-0-0`), and its
description lists the missing capabilities.  It raises on the first reading that
lacks one and clears 20 seconds after the last such reading.

A grant counts only where the configuration uses it.  The sniffer needs its set
whenever it runs; the gateway and the transaction processes need `net_raw` and
`ipc_lock` on a netstack other than the kernel's, and a gateway needs
`net_bind_service` for a port below 1024.  A cluster on the kernel stack with high
ports needs none and raises none.  The alarm raises only when the topology sets
`envmon`, as every env topology does.  A dev topology runs no x2tune, and its
sniffer replays a capture.

Causes:

- The release's x2tune is not installed set-user-id root.  Check: `ls -l
  release/sbin/x2tune` on the node; the file is missing or not owned by root with
  mode `-rwsr-x---`.
- x2tune ran and the kernel refused the change.  Check: the node's start log
  carries an `x2tune.progcap` line with `err` set for the program.
- The program's file was replaced after the start, which drops its
  capabilities.  Check: `getcap release/bin/<program>` lists no capability.

Install x2tune as root with `install -o 0 -g <node group> -m 4750
release/bin/x2tune release/sbin/x2tune`, then run `x2tune progcap` from the release
directory and restart the process.

#### clock_unsync -- Node clock unsynchronized: cross-node times are unreliable
<a href="#clock_unsync"></a>
The node's kernel reports its system clock unsynchronized: no time source has
disciplined it recently.  The node keeps running, but the times it stamps on
records and every latency measured between it and another node drift from the
truth.  The alarm names the node (`objtype` sys), and the gauge
`clock_maxerror_ns` charts the kernel's maximum error.  It raises after 60
seconds of the condition, so a node that is still syncing after boot stays quiet,
and clears 10 seconds after the kernel reports the clock synchronized.  The alarm
applies only where `topo.envmon` is set.

Causes:

- An EC2 host whose chrony names no reachable source.  Check: `chronyc -n
  sources` on the host; every source reads `^?`, and none is `169.254.169.123`.
  Reapply the host's OS settings, which install the time unit and point chrony
  at Amazon Time Sync.
- A bare-metal host whose PTP chain stopped.  Check: `systemctl status
  algox2-ptp4l.service` and `pmc -u -b 0 'GET TIME_STATUS_NP'`.
- A host with no daemon disciplining the clock at all.  Check: `timedatectl
  show -p NTPSynchronized` reads `no`.

#### cmd_stall -- Cluster command stream stalled: delivery on the node frozen
<a href="#cmd_stall"></a>
A process on another node has stopped receiving commands from `/sys/cmd` while its
heartbeat keeps arriving, so that node applies no command.  Symptoms on the stuck
node are a verb that hangs and a gateway that accepts logins and never answers
them.  The object is the process's read member of `/sys/cmd`, prefixed with the
observing node, as in `cmd_stall@member.node-0.x2cmt-1-0/0.0-read`.  It raises
when the member has stood unmoved for 10 seconds while the stream moved on, and
the condition has held for 20 seconds.  It clears after 20 seconds of the read
moving again.

Causes:

- The node's `x2txn` runs but delivers no records to that process.  Check: `at
  x2txn-<node>-<k> txn -ssim` on the node that serves `/sys/cmd`, and read that
  process's log.
- The process stopped reading while its heartbeat still runs.  Check: `alarm
  -ssim` for `proc_stall` on that process, or `at <process> proc -ssim` on the stuck
  node; no answer means the process is wedged.

A node whose `x2txn` stopped whole loses its heartbeats too.  That node raises
`node_down`, and this alarm drops.

#### cmt_offline -- Partition has no storage online: new data not reaching disk
<a href="#cmt_offline"></a>
Every committer assigned to the partition is offline, so new records reach no
disk.  The object is the partition, keyed by its path.  The alarm raises after 20
seconds and clears after 20 seconds with at least one committer online.  A
committer counts as online while it heartbeats and its node is not recorded down.
While the alarm stands, publishes at acklevel 2 or higher stop acking, and
publishers to the partition stall once unwritten records pile up.

Causes:

- The committers' nodes are down.  Check: `node -ssim`; the nodes that carry the
  committers read `down`, and `node_down` stands for each.
- The committer processes are not running.  Check: `proc x2cmt-% -ssim`; the
  committer is missing, or `state` reads `off` with `by` and `reason` saying
  why.
- The committer runs but has not opened its copy of the partition.  Check: `at
  <committer> cmt -part -ssim`; `state` reads `opening` or `error` for the
  partition, and `storage_degraded` or `open_timeout` may stand on its volume.

`part <partition> -ssim` shows `health:failed` and `cmt:0/<n>` while this alarm
stands.  It clears when one committer comes back, or after `part <partition>
-addcmt:any` assigns a committer on a live node.

#### commit_gap -- Stored copy incomplete: some records are on no node
<a href="#commit_gap"></a>
A committer found a range of its partition that no copy still holds, so it stopped
copying the partition.  Its own copy can no longer be completed.  The committer
keeps the records it holds and still serves them.  The object is the committer
process, as in `commit_gap@proc.node-1.x2cmt-1-0`, and the alarm rides the
committer's metric `n_commit_gap`.  It raises on the first second the counter
moves and clears after 20 seconds with no further gap.  A range that is truly gone
keeps the counter moving and the alarm raised.

Causes:

- The committer lagged past `cmtfloormb`, so the partition's retention moved
  past its position and the band was freed.  Check: `alarm -all -ssim`;
  `ret_forfeit` on the partition precedes this alarm.
- The committer lagged on a slow volume.  Check: `alarm -all -ssim` for
  `write_slow` or `sync_slow` on the committer's volume before the gap.
- A gap whose cause is unclear.  Check: `at <committer> cmt -part -ssim`; the
  partition's `comment` names the missing range with its `beg` and `end`, and the
  log line `x2txn.gap_commit` names the same range.

Making a whole copy is the operator's act.  `part <partition> -addcmt:any` assigns
another committer, which fills its copy from the holders.

#### commit_stall -- Commit stalled: records wait and recovery is not advancing
<a href="#commit_stall"></a>
The partition's committed position (`recover`) has stood still while uncommitted
records wait behind it.  The object is the partition, keyed by its path.  A
position counts as stopped once it has stood still for a member window (9
seconds); the alarm raises 20 seconds after that, about 30 seconds into the
stall, and clears after 20 seconds of advance.  An idle
partition with one record waiting raises none.  A second form names a committer
that is stuck while the others keep up, in the text `committer <proc> not
advancing`.  The text adds `settlement waits for it` when the partition's
settlement stands at that committer: the partition's caches keep every record
fewer stores hold than the promised acklevel, so the writers stop once the band
fills.
The committer counts whether or not it answers heartbeats, because a frozen
process misses them long before its supervisor restarts it past its heartbeat
timeout (60 seconds for x2cmt).

Causes:

- A committer's volume blocks or refuses writes.  Check: `alarm -ssim` for
  `write_slow`, `sync_slow` or `storage_degraded` on the committer's volume; `at
  <committer> cmt -part -ssim` shows the partition's `state`.
- The committers wait on a cluster decision about the partition that has not
  reached them.  Check: grep the node's supervisor log for `lib_x2.stuck_pub` with
  `state:wait_cmt`.
- One committer froze or hangs while its partition has as many committers as
  the promised acklevel.  Check: the alarm text names it with `settlement waits for
  it`; the stall ends when it resumes or its supervisor restarts it.
  A partition with one committer more than the promise rides through it.
- The committers' loop rates collapsed.  Check: `x2diag stall`; it names
  `commit_stall` on a node whose committers' rates dropped against their own
  rate a moment earlier.

Publishers to the partition stall while the alarm stands.  It clears once the
committed position advances.

#### conn_bound_reached -- Gateway at its connection bound: new clients refused
<a href="#conn_bound_reached"></a>
A gateway holds as many connections as the topology's `maxconn` allows.  It
accepts each further connection and closes it at once, and the client sees a
connect that ends immediately.  The alarm names the gateway (`objtype` proc,
`objinst` such as `x2gw-0-0`) and counts the refusals in the metric
`n_conn_refused`.  It raises on the first refusal and clears after 30 seconds
without one.  Each refusal also logs `x2gw.conn_refused` with `nconn` and
`maxconn`.

Causes:

- A client opens connections and never closes them.  Check: `conn -stats`; many
  connections come from one address and its peer has been silent for a long
  time.
- The client population, userprocs and shm bridges included, outgrew the bound.
  Check: `conn -count` against `topo maxconn`; the count stands at the bound and
  the connections are all live.

Close leaked connections with `conn <filter> -kill`.  Raise the bound live with
`topo -update -maxconn:<n>`.  Each connection costs the gateway about 2 MB of
buffers, so a higher bound needs memory on the node.  The gateway's memory
reservation, which `proc_mem_full` and the node's memory check judge against,
rises with the bound by the same 2 MiB a connection.

#### core_short -- perf:Y node has too few cores for its processes
<a href="#core_short"></a>
The topology declares `perf:Y`, which asks each process of a node to spin on a
core of its own.  The node needs one core per process and three more for its
helpers and the system, and the host lets it use fewer.  So the node runs with
its processes sleeping between events or sharing cores, and every client sees
higher latency than the topology asked for.

The object is the node, as in `core_short@node.node-0`.  It raises on the first
reading and clears 20 seconds after the node restarts with enough cores.  The
description reads `<n> usable cores where the node's processes need <m>`, then says
whether the processes sleep or share cores.  The supervisor's log carries the same
counts on its `lib_x2.core_short` line.

Causes:

- The host has fewer cores than the node needs.  Check: `nproc --all` on the
  host prints less than the need the description names.
- A container limit or a `taskset` narrows the cores the node may use.  Check:
  `taskset -p <pid>` on the node's supervisor; the mask holds fewer cores than
  `nproc --all` prints.

Give the node more cores, or run fewer processes on it, and restart it.  A host
that will never have the cores runs better under a `perf:N` topology, which
sleeps by design.

#### count_mismatch -- A sink passed records it never wrote, or its cut outran them
<a href="#count_mismatch"></a>

#### cursor_timeout -- Reader cursors timing out: delivery stalled
<a href="#cursor_timeout"></a>
A transaction process (`x2txn`) answers another process's catch-up read from its
cache.  A read that makes no progress for one second is dropped, and the requester
asks again.  Readers see delayed delivery while catch-up reads time out.  The alarm
names the serving process (`objtype` net, `objinst` its proc id) and counts the
drops in the metric `n_cursor_timeout`.  It raises once the timeouts have gone on
for 10 seconds and clears after 30 seconds without one.

Causes:

- The requester has no room to receive.  Check: `metric %n_serve_nobudget% -ssim`;
  the alarmed process's `rate` stays above zero.
- The requesting process is stalled or its node is down.  Check: `txn -serve
  -ssim` names each requester; `alarm` shows `proc_stall` or `node_down` on that
  process or node.

A burst of timeouts during a catch-up heals on its own, because the requester
asks again and another holder may answer.

#### dedup_cut -- Dedup window cut short: its keys outgrow the dedup memory
<a href="#dedup_cut"></a>
A stream's dedup window covers a shorter span than configured, because its keys
outgrow the memory the topology gives deduplication (`dedupmb`).  A retry older
than the span the window covers stores a second record.  The alarm names the
stream and how far its window falls short.  Raise `dedupmb`, or shorten the
stream's window.

#### dedup_short -- Dedup window short: some of its records are on no node
<a href="#dedup_short"></a>
The dedup window of a stream reaches back less far than configured, because the
records it needs are gone from every holder.

#### droprequest_full -- Read requests dropped: the node serves too many readers
<a href="#droprequest_full"></a>
A transaction process (`x2txn`) serves catch-up reads for other processes, and it
holds a bounded number at once.  A read that arrives while the process is at that
bound is dropped, and the requester asks again later.  The alarm names the process
(`objtype` proc) and counts the drops in the metric `n_droprequest_full`.  It
raises once the drops have gone on for 10 seconds and clears after 30 seconds
without one.

Causes:

- Many readers on other nodes catch up from this process at the same time.
  Check: `txn -serve -ssim`; the alarmed process's rows (`from`) number close to
  its bound.
- Catch-up reads do not drain because their requesters have no room to receive.
  Check: `metric %n_serve_nobudget% -ssim`; the alarmed process's `rate` stays
  above zero, and `cursor_timeout` stands on the same process.

No data is lost, since every dropped read is asked again.  The alarm clears when
the catch-up finishes or the requesters drain.

#### elect_quorum_lost -- Too few nodes reachable: failover and settlement wait
<a href="#elect_quorum_lost"></a>
The reporting node reaches fewer peers than a majority of the cluster.  No
partition can change its writer while it lasts, no new `/sys/cmd` writer can be
chosen, and new writes do not settle.  Reads keep being served.  The object is the
reporting node, as in `elect_quorum_lost@node.node-2`, and every node that suffers
the loss raises its own.  It raises after 20 seconds below a majority and clears
after 20 seconds at one.  The description reads `<n> of <m> electors reachable, an
election needs <q>`.

Causes:

- A majority of the nodes is gone.  Check: `at x2mon-<n>-0 alarm
  elect_quorum_lost@% -all -ssim` on each node that still answers; every one
  raises it and names the same missing peers.
- This node alone is cut off while the rest hold a majority.  Check: the same
  query; only one node raises it, and the others answer commands normally.

Ask each monitor on its own, because a fan-out over `-u` returns empty while any
node is unreachable.  `at x2mon-<n>-0 node -ssim -u` shows which peers that node
reads up, suspect or down.  Returning nodes is the only recovery.
`appender_offline` stays quiet while this alarm stands.

#### fault_active -- Faults stand: an alarm may report an injected condition
<a href="#fault_active"></a>
At least one fault stands in the cluster, so another alarm may report a
condition that a test injected.  The object is the system, keyed
`fault_active@sys.<node>.fault`, and the cluster carries one such alarm.  It raises
and clears at once.  The description reads `<n> fault(s) stand`.

Causes:

- A test or an operator created a fault with the `fault` command.  Check:
  `fault`; it lists each standing fault by key, action and comment.

A fault outlives a restart of the cluster.  Remove the faults with `fault <key>
-del`, or `fault % -del` for all of them.  Read any `space_full` or
`storage_degraded` raised beside it as possibly forged until `fault` says
otherwise.

#### hugepage_short -- Huge page pool short: a process maps ordinary pages
<a href="#hugepage_short"></a>
The kernel refused a process a huge page, so the process maps its later memory on
ordinary pages for the rest of its life.  The process keeps running, slower by the
cost of ordinary pages.  A refusal says the host's pool, or the pod's allowance,
ran short.  The alarm names the process (`objtype` proc).  It reads the level of
the metric `algo_lib-n_huge_refused`, which counts the refusals, and stands until
the process restarts with a counter at zero.  The alarm raises only when the
topology sets `envmon`, since a dev or test host often has no pool at all.

Causes:

- The host's pool is smaller than what its residents map.  Check:
  `grep HugePages_ /proc/meminfo` on the host; `HugePages_Free` is 0, and the
  node's start log carries `x2tune.hugepages` with `total` below `want`.
- x2tune could not grow the pool.  Check: the `x2tune.hugepages` line has `err`
  set.
- The pod's cgroup caps huge pages below what the node maps.  Check:
  `hugetlb.2MB.events` on the pod's cgroup slice counts the refusals.
- The process's memlock limit is below its huge heap.  A refused lock stops the
  huge pages even when the pool has room.  Check: `grep 'Max locked memory'
  /proc/<pid>/limits`, and `HugePages_Free` above 0 on the host.  The fix is a
  larger `LimitMEMLOCK` or `ulimit -l` for the node account, not a larger pool.

Grow the pool with `x2tune hugepages -x2node:<node>` from the release directory,
or raise the pod's allowance, then restart the process.

#### ib_cm_err -- RDMA CM errors on the fabric
<a href="#ib_cm_err"></a>
A process counts `n_ib_cm_err` each time the RDMA connection manager reports an
error.  The errors are a lost network membership, a failed lookup of a peer's
address, and a refused answer to a peer's lookup.  The alarm names
`net.<node>.<proc>`, the process that saw the error.  Both windows are zero, so
the alarm raises in any second the counter moves and clears in the first second
it holds still.  Delivery to and from the process can lapse until it heals.

Causes:

- The network dropped one of the interface's memberships.  Check: `intf -mc`; the
  `comment` column reads `RDMA_CM_EVENT_MULTICAST_ERROR` on the dropped binding,
  and `metric %n_ib_rejoin% -n` climbs as the process joins again.
- A peer's address or route does not resolve, because the peer node is down or
  restarting.  Check: `node`; a peer recorded down while the alarm stands is this
  case, and `metric %n_ib_resolve_timeout% -n` may climb beside it.
- The subnet manager or a port changed state.  Check: grep the node logs for
  `lib_x2net.ib_async_event`, and run `ibv_devinfo` on the node; a port that
  reads other than `PORT_ACTIVE` is this case.

The process retries an unresolved peer once a second and rejoins a dropped
membership by itself.  An alarm that clears within seconds is a membership that
healed.

#### ib_recv_err -- IB receive errors: silent message loss
<a href="#ib_recv_err"></a>
A process counts `n_ib_recv_err` for each IB receive that completes with an
error status.  The datagram is lost, and its sender never learns it.  The alarm
names `net.<node>.<proc>`, the process whose receive failed.  Both windows are
zero, so the alarm raises in any second the counter moves and clears in the
first second it holds still.

Causes:

- The device or port failed, and the device flushed the posted receives with an
  error.  Check: `ibv_devinfo` on the node; a port that reads other than
  `PORT_ACTIVE` is this case, and `dmesg | grep -i mlx` names the device error.

Readers ask again for the gaps that the lost datagrams leave.  A counter that
keeps climbing means the process receives no data on that device.  Collect `x2diag
-evidence` and the node logs before a restart erases the state.

#### ib_srq_low -- IB receive pool below its watermark under burst
<a href="#ib_srq_low"></a>
A process on an InfiniBand node ran low on receive buffers during a burst.  The
device can drop datagrams while the buffers stay low, and readers then recover the
gaps by asking again.  The process counts the event on `n_ib_srq_limit`, at most
once a second.  The alarm names `net.<node>.<proc>`, the process whose buffers
dipped.  It raises after the dips have gone on for 20 seconds, with gaps shorter
than 60 seconds.  It clears after 60 seconds with no dip.

Causes:

- Publishers send in bursts faster than the node drains, though their mean rate
  fits.  Check: grep the node logs for `lib_x2net.ib_srq_limit`;
  `trafficclass:data` repeating is this case, and `out_of_buffer` under
  `/sys/class/infiniband/<dev>/ports/1/hw_counters` climbs where the device
  dropped datagrams.
- The `x2txn` process is saturated in steady state.  Check: `metric -step` on it;
  a pass rate near 10K a second with a small timed share is this case.
- A mass stream open floods the command stream.  Check: the log line reads
  `trafficclass:control`, and `member_lag` alarms on `/sys/cmd` stand beside it.
- A fresh deploy fills its cache for the first time.  Check: run the same load
  again on the same deploy; no new `n_ib_srq_limit` is this case.

`intf -rxq` shows each device's buffer depth and `n_recv_done`, the completions
waiting for delivery.  Pace the publishers or spread the load to recover.

#### mem_full -- Node memory usage critical
<a href="#mem_full"></a>
Memory in use on the node, which is total memory less the kernel's available
figure, has reached 95%.  The alarm raises on the first reading at or above 95%
and clears on the first reading below.  The object is the node itself, so the key
reads `mem_full@sys.<node>.memory`.  The node's `mem_total_bytes` and
`mem_avail_bytes` metrics carry the reading; `mem_used_bytes` counts page cache
as used and reads higher than the figure judged.  The alarm applies only when the
topology sets `envmon`.

Causes:

- An x2 process outgrew its memory reservation.  Check: `proc`; one row's `vm`
  less `shm` stands far above its peers, and a `proc_mem_full` or
  `proc_mem_high` alarm names the same process.
- A program outside x2 holds the memory.  Check: `ps aux --sort=-rss | head` on
  the node; the top rows are not x2 processes.
- Shared memory fills the node's tmpfs.  Check: `df -h /dev/shm` on the node; its
  use is a large part of the node's memory.

`mem_full` suppresses `mem_high` on the same node, so only the higher level
shows.  A node whose processes together hold more than 1.25 times their summed
reservation is stopped, and `node_down` follows.

#### mem_high -- Node memory usage high
<a href="#mem_high"></a>
Memory in use on the node, which is total memory less the kernel's available
figure, has stood at or above 80% for 10 seconds.  The alarm clears after 30
seconds of readings below.  The object is the node, so the key reads
`mem_high@sys.<node>.memory`.  The node's `mem_total_bytes` and
`mem_avail_bytes` metrics carry the reading.  The alarm applies only when the
topology sets `envmon`.

Causes:

- An x2 process is growing toward its reservation.  Check: `proc`; one row's
  `vm` less `shm` rises from one listing to the next, and `proc_mem_high` names
  it.
- A program outside x2 shares the host.  Check: `ps aux --sort=-rss | head` on
  the node; the large rows are not x2 processes.
- Shared memory fills the node's tmpfs.  Check: `df -h /dev/shm` on the node; its
  use is a large part of the node's memory.

Treat this alarm as capacity-planning input.  `mem_full` replaces it when the
node reaches 95%.

#### member_lag -- Stream member far behind the end: it is not keeping pace
<a href="#member_lag"></a>
An online consuming member sits more than 100000 records behind its stream's end,
and its position has not moved for 10 seconds.  The member is a copy of the stream
or a reader of it, so a reader's clients see delivery stalled.  Every member role
except append is judged.  The object is the member, prefixed with the observing
node, as in `member_lag@member.node-0.x2txn-1-0/0.0-read`.  It raises after 10
seconds and clears after 30 seconds of movement.  It also clears when the member is
deleted, for example when a subscription closes.

Causes:

- A committer is stuck on its volume.  Check: `at <committer> cmt -part -ssim`;
  the partition reads `error` or `opening`, and `write_slow` or
  `storage_degraded` may stand on its volume.
- A node's delivery to a reader is starved of catch-up data.  Check: `x2diag
  read`; it names readers stuck below the live edge, and `refill_starve` stands on
  that node.
- A `/sys/cmd` read loses control traffic on an InfiniBand network.  Check: grep
  the node logs for `ib_srq_limit trafficclass:control`; the line repeats on
  every `x2txn`, and `ib_srq_low` stands.

`stream <stream> -member -own:N -ssim` lists the stream's members, and `x2diag
stream` names the members trailing the end.  A member that is merely far behind and
moving raises no alarm.

#### node_down -- Node recorded down: its processes and data copies are offline
<a href="#node_down"></a>
The cluster has recorded a node down, so its processes and its copies of data
are offline.  The object is the node, as in `node_down@node.node-0.node-1`.  The
alarm raises after 20 seconds and clears 20 seconds after the node returns.  When
the node's supervisor had time to record why, the description adds `offline by
<who>: <reason>`.

Causes:

- An operator took the node down.  Check: `node -ssim`; `target` reads `offline`
  and `by` is empty, and the description reads `offline by operator`.
- A module died, and its death took the node down.  Check: `node -ssim`; `by`
  names the module and `reason` says why.
- A module outlived its kill in the kernel, and its supervisor took the node
  down after `nodetimeout` seconds.  Check: `node -ssim`; `reason` reads
  `<module> alive <n>s after its kill, uninterruptible sleep in <wchan>`.  The
  process stays on the host until its call returns: `ps -o pid,stat,wchan -p
  <pid>` reads `D`.
- The host crashed or lost its network, and the survivors recorded it down.
  Check: `x2diag host`; it checks over ssh whether the host is up and which x2
  processes run there, with the tail of its supervisor log.

Restart the node with `x2ctl <node> -stop && x2ctl <node> -start`.  `node <node>
-update -state:online` cancels only an `offline` that the supervisor has not yet
enforced.  A lost majority raises `elect_quorum_lost` and records no node down.

#### open_bound_reached -- Cluster at its open-stream bound: further opens refused
<a href="#open_bound_reached"></a>
The cluster holds as many open streams as the topology's `maxopen` allows, and a
gateway refuses each further open.  The alarm names the gateway that refused
(`objtype` proc) and counts the refusals in the metric `n_open_bound_reached`.  It
raises once refusals have gone on for 10 seconds and clears after 30 seconds
without one.  A Kafka produce that needs a new append role gets
`NOT_LEADER_OR_FOLLOWER` while the bound holds.

Causes:

- A client opens streams and never closes them.  Check: `conn -lso`; one
  connection holds far more open streams than its work needs.
- One principal holds most of the opens.  Check: `user -ssim`; one row's `nopen`
  is a large share of `topo maxopen`.
- The workload outgrew the bound.  Check: `topo maxopen`; the open streams are
  all in use.

Opens succeed again as clients close streams, so an idle cluster clears the
alarm.  Raise the bound live with `topo -update -maxopen:<n>`, or cap a
principal with `user <name> -update -maxopen:<n>`.

#### open_timeout -- Storage open timed out: commit volume not responding
<a href="#open_timeout"></a>
A committer asked its volume to open a partition's copy, and the volume has not
answered within the committer's budget.  The commit fails and the cluster puts the
volume under system hold.  Every other partition copy on the same volume fails with
it, and the partitions' other committers serve their clients.  The alarm names the
committer (`objtype` proc, `objinst` such as `x2cmt-0-0`) and counts the failures
in the metric `n_open_timeout`.  It raises on the first failure and clears after 30
seconds without one.

Causes:

- The mount stopped answering, as a hung network filesystem or a failing disk
  does.  Check: `storage -ssim`; the volume reads `by:system` with a `reason`
  naming the unanswered open, and `dmesg` on the host shows I/O errors or hung
  tasks.

The volume stays held until an operator returns it.  Fix the mount, then run
`storage <volume> -update -state:online`.  Expect `storage_degraded` on the volume
for as long as it is held.

#### partclose_stall -- Partition close stalled: a storage node has not answered
<a href="#partclose_stall"></a>
The cluster is closing a partition and a committer on a live node has not answered
for 30 seconds.  Every producer to the partition waits until the close completes.
The cluster asks again every second and keeps asking.  The object is the
`x2txn` process that runs the close, as in `partclose_stall@proc.node-1.x2txn-1-0`,
and the alarm rides that process's metric `n_partclose_stall`.  It raises on the
first second the counter moves and clears after 30 seconds without it.

Causes:

- The committer runs, but it has not opened its copy of this partition.  Check:
  `at x2txn-<n>-0 part % -ssim`; `closewait` names the committer, and
  `storage_degraded` on its volume or `storage -ssim` shows the volume not
  committing.
- A recovering cluster is still bringing the committer up.  Check: `at
  x2txn-<n>-0 part % -ssim` again; `closewait` changes or empties as committers
  answer, and `closeage` stops growing.

A close that finishes within seconds of the committer's start was recovery, and
the alarm clears.  A killed node's committer is reported by `node_down`.

#### proc_blocked -- Process blocked in the kernel: uninterruptible sleep
<a href="#proc_blocked"></a>
The kernel holds the process in uninterruptible sleep, state `D`, inside a call
that has not returned.  Such a process makes no progress and takes no signal, SIGKILL
included, until the call returns.  The alarm raises once the process has stood in
`D` for 10 seconds without a context switch, since a process that keeps waiting and
waking is slow rather than stuck.  It clears on the first reading that is not stuck.
The object is the process, named by its bare proc id; a userproc's alarm also
carries its name.  The description names the kernel function the process waits in,
as in `uninterruptible sleep in rq_qos_wait`.

A module that its supervisor kills while it is in `D` takes its node down
`nodetimeout` seconds after the kill, and `node_down` follows.  A userproc fails
alone and holds its slot until the call returns.

A module stuck in `D` keeps the alarm raised until its node's monitor stops.  A
userproc's alarm clears once the userproc is recorded offline or deleted, even
when the process is still in `D`.  The supervisor's log line
`x2sup.userproc_end_kill` names a deleted userproc that will not die, with its
state and wait channel.  A userproc's pid is its wrapper's, `ams_bridge` or a bash
that did not exec in place, so a child in `D` behind a wrapper raises no alarm.
Check: `ps -o pid,stat,wchan --ppid <pid>`.

Causes:

- The device behind a volume stopped answering or is very slow.  Check: `dmesg`
  on the node; it shows I/O errors, timeouts or hung-task reports, and the wait
  channel is a block-layer or filesystem function such as `rq_qos_wait` or
  `folio_wait_bit`.  A committer often shows `write_slow` or `sync_slow` first.
- A network filesystem does not answer.  Check: `mount` on the node and the wait
  channel; an `nfs_` or `fuse_` function names the mount.
- A test injected the condition.  Check: `fault`; a `proc_state` fault with
  `-hang` stands, `fault_active` is raised, and the wait channel reads
  `proc_state_fault`.

#### proc_mem_full -- Process memory at its limit: allocation failure imminent
<a href="#proc_mem_full"></a>
A process's private memory is over its memory reservation.  Private memory is
every private writable mapping and the stack, without the shared memory the
process maps; the process's `data_bytes` metric carries it.  The alarm raises
when the figure is over the reservation and clears on the first reading at or
under it.  The reservation is two thirds of the process's `memlimitmb`, and a
process with none raises no alarm.  The object is the process, named by its bare
proc id, such as `x2txn-0-0`; a userproc's alarm also carries its name.

Causes:

- A transaction process's backlog of unconfirmed publishes outgrows its
  reservation under a load that disk commit is too slow for.  Check: `proc`;
  the named `x2txn` row's `data` keeps climbing while the publish load runs.
- A gateway holds unacknowledged produces from a publisher with no bound on
  messages in flight.  Check: `alarm`; the alarm names an `x2gw` proc and
  appeared when the client started.
- A userproc grows past the `-memlimitmb` it was created with.  Check:
  `userproc`; the named userproc's limit is small for what it holds, and `proc`
  shows its `data` near one and a half times the reservation.
- One process stands out from its peers.  Check: `x2diag mem`; it reports the
  process as an outlier against its own figure.

`proc_mem_full` suppresses `proc_mem_high` on the same process.  X2 kills no
module for crossing its reservation.  A node whose modules together pass 1.25
times their summed reservation is stopped as a whole.  A userproc runs under a
hard limit and dies of allocation failure, which raises `proc_offline`.

#### proc_mem_high -- Process memory near its limit
<a href="#proc_mem_high"></a>
A process's private memory, its `data_bytes` metric, has reached 90% of its memory
reservation.  The alarm clears below 90%.  The reservation is two thirds of the
process's `memlimitmb`, and a process with none raises no alarm.  The object is the
process, named by its bare proc id; a userproc's alarm also carries its name.

Causes:

- A gateway holds produces from a publisher with no bound on messages in flight,
  such as a nats bench run without `-ack`, whose publishers pipeline with
  `pub async`.  Check: `alarm`; the alarm names `x2gw` procs and was raised after
  the run began.
- A transaction process's receive cache grows under heavy reading.  Check:
  `alarm`; the alarm names an `x2txn` proc, and `proc` shows its `vm` less `shm`
  rising.
- A userproc approaches the `-memlimitmb` it was created with.  Check:
  `userproc` beside `proc`; the userproc's memory nears two thirds of its limit.

`proc_mem_full` replaces this alarm once the process passes its reservation.

#### proc_offline -- Process offline: not running by design
<a href="#proc_offline"></a>
A process's row reads offline.  The alarm raises at once and clears when the row
reads online again.  A per-node userproc child that exited 0 reads offline by
`rest` and raises no alarm, since it found no work on its node.  The object
is the process, named by its bare proc id, such as `user-3-4`; a userproc's alarm
also carries its name.  The description names who took the process offline and why,
as in `process offline by exit: exit code 1`.  A process that died unasked also
gets its last resident memory appended, as `last rss <bytes>`.

Causes:

- An operator stopped or killed the process.  Check: `proc`; the row reads
  `by:operator` or an empty `by`, and the reason names the command, such as
  `userproc -kill`.
- The process exited or died on a signal.  Check: `proc`; `by:exit` or
  `by:signal` with the exit code or signal, and the node's x2sup log holds the
  process's last output.
- The kernel's out-of-memory killer ended the process, since the host ran out of
  RAM.  Check: `proc`; `by:oom`.  The x2tune log at the node's start reads
  `x2tune.mem_short` when the nodes' worst-case need exceeds the host's RAM.
- The supervisor killed the process for a missed heartbeat.  Check: `proc`;
  `by:hbtimeout` with `no heartbeat for <n>s (SIGQUIT)`.  When the process was
  waiting in the kernel, the reason names where, as in `no heartbeat for 60s,
  uninterruptible sleep in rq_qos_wait (SIGQUIT)`: a device that stopped
  answering, and `proc_blocked` stands beside it.
- A userproc ran out of memory under its `-memlimitmb`.  Check: `alarm -all`;
  the description carries a `last rss` near the userproc's limit.
- The node stopped.  Check: `proc`; `by:nodestop`, and `node` shows the node
  leaving or down.

A userproc restarts only within its restart budget, and the default budget is
zero.  Restart it with `userproc <name> -start`.

#### proc_stall -- Process stalled: it makes no progress
<a href="#proc_stall"></a>
A process's loop rate, which the `proc` command shows as the `MHz` column, has
stayed under 100 turns a second.  A process that does not turn its loop serves no
requests, and its clients see their calls hang.  The alarm raises after the low
rate has stood for 26 seconds and clears after 20 seconds of normal rate.  The
object is the process, named by its bare proc id.  Only a cluster whose processes
spin is judged, since a low rate is normal idle for a process that sleeps between
events.

Causes:

- Other work on the host takes the process's core.  Check: `top` on the node;
  another process, often another cluster sharing the host, holds the CPU the
  stalled process needs.
- The process is blocked inside a kernel call.  Check: `ps -o pid,stat,wchan -p
  <pid>` on the node; state `D` with a wait channel such as `rq_qos_wait`, and a
  committer then shows `write_slow` or `sync_slow` beside it.
- Someone stopped the process with a signal.  Check: `ps -o pid,stat -p <pid>`;
  state `T`.

Run `x2diag stall` while the alarm stands.  It samples every loop rate twice and
reports which processes are stopped right now.

#### read_err -- Store reads failing: commit device refuses reads
<a href="#read_err"></a>
A committer counts a read from its commit volume that the device refused on its
`n_read_err` counter.  Those reads serve history to a reader or to a peer that is
rebuilding its copy.  The alarm raises on the first second in which the counter
moves, and clears after 30 seconds with no new failure.  The object is the
committer process, such as `x2cmt-0-0`.  The committer stays up and keeps
committing, and the reader asks again, possibly of another copy.

Causes:

- The device behind the commit volume is failing.  Check: `dmesg` on the node;
  it shows I/O errors for the disk that holds the volume.
- A test injected a read fault.  Check: `fault`; a `store_read` fault with
  `-err` stands, and `fault_active` is raised.

The committer's log line `x2cmt.read_err` names the path, offset and length of each
failed read.  Find it in the node's x2sup log.  Plan to drain the volume with
`storage <key> -update -state:readonly` and replace the disk.

#### read_slow -- Store reads blocking: commit device latency high
<a href="#read_slow"></a>
A committer counts a read from its commit volume that blocked for 3 seconds or
longer on its `n_read_slow` counter.  These reads serve older history, so they
reach the device.  The alarm raises once slow reads keep occurring for 10 seconds,
and clears after 30 seconds with none.  The object is the committer process.  While
a read blocks, the committer stops all other work, so clients of its partitions see
delays.

Causes:

- Other work contends for the device.  Check: `iostat -x 1` on the node; the
  disk reads `%util` near 100 with high `r_await`.
- The device behind the volume is failing.  Check: `dmesg`; it shows I/O errors
  or resets for that disk.
- A test injected a read delay.  Check: `fault`; a `store_read` fault with
  `-delaysec` stands.

The committer logs `x2cmt.read_slow` with the path and the duration in
milliseconds.  The `lat-store_read` metrics of the named committer carry the
full latency distribution.

#### records_lost -- Records lost: no committer holds them and no floor freed them
<a href="#records_lost"></a>
A reader asked for records of a stream, and every committer of its partition
answered that it lacks them, above the stream's retention floor.  No reader gets
past the range, and no retention explains it.  The alarm names the reader's
`x2txn` process, the stream, the partition and the range (`objtype` stream,
`objinst` such as `x2txn-0-3./public/ssteps@/sys/txn/part-1[0,1001)`), and the
gauge `records_lost` reads the count of positions.  It raises once the gauge has
stood for 10 seconds and clears 20 seconds after the range reads again.  A
committer that is silent may still hold the range, so the alarm waits for its
answer.

Causes:

- A committer's volume was replaced or wiped while its peers lacked the range.
  Check: `cmt -part -ssim`; the stores' first held positions lie above the range,
  and `x2cmt.firstheld_break` in a committer's log names a store whose records
  start above its applied floor.
- A store lost segments.  Check: `metric '%n_fetch_notfound%'` grows on every
  committer of the partition.

Bring back a volume that held the range; `x2diag alarm` reports `records_lost`.

#### redundancy_low -- Redundancy below promised acklevel; node loss may lose data
<a href="#redundancy_low"></a>
The partition's online copies sit on fewer nodes than the acklevel that the
cluster promises.  The next node loss can lose acked data.  The object is the
partition, keyed by its path.  The alarm raises after 20 seconds and clears after
20 seconds at the promised level.  The description reads `acked data held on <n>
node(s), the cluster promises <m>`.

Causes:

- A node that held a copy is down.  Check: `node -ssim`; a node reads `down`,
  and `node_down` stands for it.
- One committer of the partition is offline.  Check: `part <partition> -ssim`;
  `health` reads `degraded` and `cmt` reads below its target.
- The topology sets `cmthome`, so after one loss the surviving committer shares
  a node with the partition's writer.  Check: `part <partition> -showcopy`; the
  surviving committer column sits on the writer's node.
- A cluster boot is registering its members.  Check: `alarm -all -ssim`; the
  raise reads `shelved:Y` and clears within the boot's first seconds.

Writes keep acking at the lower level while the alarm stands.  Return the node,
or assign a committer on another node with `part <partition> -addcmt:any`.

#### refill_nofloor -- Reader is behind retention: the range it wants is gone
<a href="#refill_nofloor"></a>
A reader asked for a range of a stream on a partition with no committer (topo
`rampart`), and no live cache holds that range any more.  On such a partition a
cache is the only copy, so the range is gone.  The alarm names the reader's
`x2txn` process (`objtype` net, `objinst` its proc id).  The process counts one
report in the metric `n_refill_nofloor` each time a request has gone unanswered
for a full `nodetimeout`, and it logs `x2txn.refill_nofloor` with the stream and
the position `seq`.  The alarm raises on the first report and clears after 60
seconds without a new one.  The waiting reader asks no more, so the clear says
only that no new report arrived.

On a partition with committers the alarm never raises.  A range that retention
freed reaches the reader as a gap, and a range whose copies are all silent
raises `refill_starve`.

Causes:

- Every cache freed the range while the reader was behind.  Check: `stream <s>
  -member -ssim` shows every member's `beg` above the `seq` the log line names.
- Every cache that held the range is offline.  Check: `alarm` shows
  `proc_offline` for the processes that held it.

A reader that must see a range takes a cut before the range is written, since
retention frees no record at or above a cut.

#### refill_starve -- Reader catch-up stalled: history reads go unanswered
<a href="#refill_starve"></a>
A reader that misses records asks a holder for them.  When the asks draw no answer
for a full `nodetimeout`, the reader's catch-up has stalled and its clients see
delayed delivery.  The reader's `x2txn` process counts one report in the metric
`n_refill_starve` and logs `x2txn.refill_starve` with the stream and position each
time.  The alarm names that process (`objtype` net, `objinst` its proc id).  It
raises once reports have gone on for 20 seconds and clears after 60 seconds without
one.

Causes:

- The holder fails to send to the reader, or its answers do not advance the
  reader.  Check: `x2diag read` classifies each standing starve.
- Commands that wait on the cluster go unanswered.  Check: `x2diag access`.

A short starve during an ordinary catch-up heals on its own.  Start with `x2diag
read`.

#### ret_forfeit -- Lagging storage copy left behind: retention freed its range
<a href="#ret_forfeit"></a>
A partition's retention waits for its lowest live committer, so a committer that
lags can still catch up.  The topology's `cmtfloormb` bounds that allowance past
the partition's retention budget.  Past it, retention moves past the laggard's
position.  The gauge `ret_forfeit` on the partition (`objtype` part) reads 1 while
retention passes a live lagging committer, and 0 once it does not.  The alarm
raises once the gauge has stood at 1 for 20 seconds and clears 20 seconds after
it falls.  On a partition of two committers that must both store every write, a
stalled committer holds retention back until its node is recorded down.

Causes:

- A peer committer writes too slowly to keep up.  Check: `part <p> -showcopy`;
  one committer column trails the end far behind the others, and `alarm` shows
  `write_slow` or `sync_slow` on its node.
- A peer committer stopped copying but still heartbeats.  Check: the log line
  `x2txn.retention_floor_forfeit` names the laggard in `laggard`; `cmt
  -part -ssim` at that committer shows its position frozen.
- The allowance is small for the burst.  Check: `topo cmtfloormb`; the value is
  small next to the bytes one burst writes.

Once retention frees the laggard's next record on every copy, the laggard stops
copying and raises `commit_gap`.  Raise the allowance live with `topo -update
-cmtfloormb:<n>`.

#### ret_hold -- Retention over budget: a referenced cut holds history
<a href="#ret_hold"></a>
A referenced cut keeps a committer's copy of a partition over its retention budget,
so disk use grows until an operator acts.  A cut's hold never gives way on its own.
The alarm names the committer and the partition (`objtype` part, `objinst` such as
`x2cmt-0-0./sys/txn/part-1`).  It raises once the condition has stood for 30
seconds and clears 30 seconds after it ends.

Causes:

- A consumer stopped reading or checkpointing.  Check: `part <p> -ssim`;
  `holdcut` names a group's cut, and `cut <stream>` shows its lag growing.
- An operator pin stays in place with no reader behind it.  Check: `part <p>
  -hold`; a cut under `/cut` holds the partition.
- The budget is too small for the checkpoint cadence.  Check: the alarm raises
  and clears once per checkpoint while `holdcut` keeps moving.

The alarm clears once the consumer moves its reference or the pin goes.  Raise
the budget with `part <p> -update -retmb:<n>`.

#### s3_refused -- S3 refuses uploads: check the keys, bucket and bucket policy
<a href="#s3_refused"></a>
x2s3 counts each upload that S3 refused for good in `n_upload_refused`: an HTTP
4xx answer that a retry does not change.  x2s3 keeps running, and reads the
refused object's chunk again after a backoff that grows to `-retry_cap_sec`.
Its log names each refusal (`lib_x2s3.upload_refused`) with the S3 error.  x2s3
publishes the counter only when it runs in the cluster under `-proc`.

Causes:

- The keys are wrong or expired (403 `InvalidAccessKeyId`, `ExpiredToken`).
  Check: the `AWS_` variables in x2s3's environment.
- The bucket is absent (404 `NoSuchBucket`).  Check: `-bucket` and `-region`.
- A bucket or IAM policy denies the write (403 `AccessDenied`).  Check: the
  policy grants `s3:PutObject` and the multipart actions on the prefix.

The alarm clears once the next attempt lands.  A fixed bucket, key or policy
needs no restart; a key that x2s3 reads from its environment needs one.

#### sens_down -- Sensor not running: nothing is reading this node's machine
<a href="#sens_down"></a>
The node's sensor process, x2sens, is not running.  While it stands, no process reads
the node's memory, volumes, disks, processes or interfaces, so every alarm fed by
those readings stands frozen at its last state.  The alarm raises when no sensor
has been running for 10 seconds and clears after 10 seconds with one running.  The
object is the node's sensor, so the key reads `sens_down@sys.<node>.x2sens`.

Causes:

- The `x2sens` binary is missing beside the `x2mon` binary.  Check: `ls` the
  directory that holds the running `x2mon` on the node; no `x2sens` sits there.
- The sensor starts and dies at once.  Check: `ps -C x2sens` on the node a few
  times; no process stays, or its pid changes each second.

`sens_down` suppresses `sens_stall` on the same node.

#### sens_stall -- A kernel call about this object has not returned
<a href="#sens_stall"></a>
A kernel call that the node's sensor, x2sens, made about the named object has not
returned for 6 seconds.  Every reading on the node stays frozen until it does.  The
alarm raises after the call has stood for 20 seconds and clears as soon as the
answer arrives.  The object is the request's kind and object, such as
`vol//mnt/data-3`, `proc/<proc>`, `disk/<device>` or `intf/<interface>`.

Causes:

- The volume's disk is failing or its network mount does not answer.  Check:
  `dmesg` on the node; it shows I/O errors, timeouts or hung-task reports for
  the device behind the named path.
- The sensor sits in an uninterruptible call.  Check: `ps -o pid,stat,wchan -C
  x2sens` on the node; state `D` and the wait channel names where the call is
  stuck.
- A process named in a `proc/` object is itself stuck in the kernel.  Check: `ps
  -o pid,stat -p <pid>`; that process reads state `D`.

The sensor takes no signal until its call returns.  The other alarms of the node
stand at their last state until then.

#### snf_flow_refused -- Sniffer flow refused by the adapter: latency goes unmeasured
<a href="#snf_flow_refused"></a>
The adapter grants one sniffer flow per device.  When a reader boosts a sniffer,
the sniffer asks the adapter for that flow, and the alarm stands while the adapter
refuses it.  The alarm names `proc.<node>.<x2snf proc>`, the refused sniffer.  It
raises after 5 seconds of refusal and clears 5 seconds after the attach succeeds.
Every `lat-x2_*` and `x2_xlat_*` metric of that interface stays empty meanwhile.

Causes:

- A sniffer started by hand holds the flow on the same interface.  Check: `ps
  -eo pid,lstart,args | grep '[x]2snf'` on the host; a `bin/x2snf -dev:<intf>`
  outside the cluster is this case.
- The adapter or its firmware refuses a sniffer rule on this function.  Check:
  stop the resident with `userproc <name> -stop` and run `bin/x2snf -dev:<intf>`
  by hand; the same `x2snf.flow_refused refused:Y` in its output is this case.

The sniffer retries every second.  Stop the other holder with SIGTERM, and the
next retry attaches the flow and clears the alarm.

#### space_full -- Storage free space critical
<a href="#space_full"></a>
A storage volume is at or above 95% full.  The alarm raises on the first reading
at or above 95% and clears on the first reading below.  The object is the volume's
mount path, as in `space_full@storage.node-0./mnt/data-1/`.  The volume's
`storage_used_bytes`, `storage_avail_bytes` and `storage_total_bytes` metrics carry
the reading, and the `storage` command shows it as `pct`.  The alarm applies only
when the topology sets `envmon`.

Causes:

- Partition retention is larger than the volume can hold.  Check: `part`; the
  partitions committed to this volume keep more history than its size allows, so
  lower it with `part <name> -update -retmb:<mb>`.
- A referenced cut holds history past its retention.  Check: `part -hold`; a cut
  holds the partitions on this volume, and `ret_hold` may stand beside this
  alarm.
- Files outside x2 fill the same filesystem.  Check: `du -sh` of the mount
  path's top directories on the node; most of the space is not under the
  committers' directories.

A commit that fails on a full disk holds the volume readonly, which raises
`storage_degraded`.  `space_full` suppresses `space_low` on the same volume.
`unmounted` suppresses `space_full`.

#### space_low -- Storage free space low
<a href="#space_low"></a>
A storage volume is at or above 80% full.  The alarm raises on the first reading
at or above 80% and clears on the first reading below.  The object is the volume's
mount path.  The volume's `storage_used_bytes` and `storage_total_bytes` metrics
carry the reading, and `storage` shows it as `pct`.  The alarm applies only when
the topology sets `envmon`.

Causes:

- Partition retention is near what the volume can hold.  Check: `part`; lower
  the retention of the partitions on this volume with `part <name> -update
  -retmb:<mb>`.
- A referenced cut holds history.  Check: `part -hold`; a cut holds the
  partitions on this volume.
- Files outside x2 share the filesystem.  Check: `du -sh` of the mount path's
  top directories on the node.

`space_full` replaces this alarm at 95%.  `unmounted` suppresses it.

#### storage_degraded -- Commit volume not committing: readonly or offline
<a href="#storage_degraded"></a>
A commit volume is readonly or offline, so committers stop writing to it.  The
alarm raises the moment a committer reports the volume so and clears the moment it
reports it healthy.  The object is the committer together with the storage key,
such as `x2cmt-0-0.<storage>`, since two committers on a node each report what they
see.  A volume that has not yet been read after startup reads `unknown` and raises
no alarm.

Causes:

- An operator drained or released the volume.  Check: `storage`; `state` reads
  readonly or offline with `by:operator`.
- The volume is absent or does not answer: a directory volume's mount, or an
  nvme volume x2dev did not claim or whose probe failed.  Check: `storage`;
  state offline with reason `volume absent or does not answer`; `unmounted` or
  `sens_stall` stands for a directory volume's path, and x2dev's log line
  `x2dev.vol` names an nvme volume's reason.
- A commit failed, such as a full disk or an I/O error, so the system holds the
  volume readonly.  Check: `storage`; state readonly with `by:commit` and the
  error in `reason`, and `space_full` may stand.
- The volume answers again after it was offline.  Check: `storage`; state
  readonly, waiting for an operator return.
- A return was refused by its write probe.  Check: `storage`; `by:probe` with
  reason `probe: <errno>`.

Fix the cause first.  Then return the volume with `storage <key> -update
-state:online`, which writes a probe and takes the volume online when the write
succeeds.

#### store_dup -- Two volumes hold the same data; storage waits for the operator
<a href="#store_dup"></a>
Two volumes of a node hold a copy of the same partition for the same committer.
The committer has no way to tell which copy the cluster acknowledged records from,
so it opens neither, and the partition's other committers serve it.  The alarm
names the committer and the partition (`objtype` part, `objinst` such as
`x2cmt-0-0./sys/txn/part-1`).  It raises at once and clears 30 seconds after the
committer opens one copy.

`cmt -part` shows the commit errored, and its comment names each copy's path and
the bytes it holds.

Causes:

- The node restarted while one of its disks was unmounted, and the disk came back
  with the copy it held.  Check: `storage`; the volume of the older copy read
  offline across the restart.
- A copy of a partition directory was made by hand onto another volume.  Check:
  the two paths differ only in their volume.

Remove all but one of the copies while the committer is running; it asks for its
copy every ten seconds and opens the one that is left.  A copy that a peer refilled
holds the partition's whole retained history, and the other holds what the
committer had before it lost the volume.

#### sync_slow -- Store syncs blocking: commit device latency high
<a href="#sync_slow"></a>
A committer counts a sync to its commit volume that blocked for 10 seconds or
longer on its `n_sync_slow` counter.  The alarm raises once slow syncs keep
occurring for 10 seconds, and clears after 30 seconds with none.  The object is the
committer process.  While a sync blocks, the committer stops all other work, so clients
of its partitions see delays, and a call past its 60-second heartbeat timeout gets
the committer killed.

Causes:

- The device is too slow for the write load.  Check: `iostat -x 1` on the
  node; the disk reads `%util` near 100 with `w_await` in the hundreds of
  milliseconds.
- The device behind the volume is failing.  Check: `dmesg`; it shows I/O errors
  or resets for that disk.
- A test injected a sync delay.  Check: `fault`; a `store_sync` fault with
  `-delaysec` stands.

The committer logs `x2cmt.sync_slow` with the path and the duration.  The named
committer's `lat-store_sync` metrics carry the latency distribution.

#### test_exer -- Test exercise
<a href="#test_exer"></a>
The alarm exists to exercise the alarm path end to end.  Someone ran `alarm
test_exer@% -update -flag:raised`, and the alarm names `sys.<node>.cmd`, the node
that took the command.  The comptests and `atf_x2` raise it and clear it again.
Clear a leftover with `alarm test_exer@% -update -flag:cleared`.

#### test_flap -- Test flap exercise
<a href="#test_flap"></a>
The alarm exists to exercise the debounce.  Someone ran `alarm test_flap@% -feed
-readings:<string>`, which feeds one reading per character through 2-second
raise and clear windows.  It names `sys.<node>.cmd`, and its `n_flap` counts the
runs the debounce absorbed.  Clear a leftover with `alarm test_flap@% -update
-flag:cleared`.

#### unmounted -- Storage volume not mounted
<a href="#unmounted"></a>
A storage volume that requires a mount has none.  The alarm raises on the first
reading that finds the volume unmounted, and clears on the first reading that finds
it mounted.  The object is the mount path, as in
`unmounted@storage.node-0./mnt/data-1/`.  Only a volume whose storage row requires
a mount can raise it, and the alarm applies only when the topology sets `envmon`.
The committers refuse to commit to an unmounted volume and use another mounted one.

Causes:

- The filesystem was not mounted after a reboot.  Check: `findmnt <path>` on the
  node; it prints no line, and `/etc/fstab` lacks the entry or the mount failed.
- The disk failed or was removed.  Check: `lsblk` and `dmesg` on the node; the
  device is missing or shows I/O errors.

`unmounted` suppresses `space_full` and `space_low` on the same volume.  A
volume that goes offline also raises `storage_degraded`.  After the mount
returns, the volume waits readonly until `storage <key> -update -state:online`
returns it.

#### write_slow -- Store writes blocking: commit device latency high
<a href="#write_slow"></a>
A committer counts a write to its commit volume that blocked for 3 seconds or
longer on its `n_write_slow` counter.  A buffered write blocks when the kernel
throttles dirty pages against a slow device.  The alarm raises once slow writes
keep occurring for 10 seconds, and clears after 30 seconds with none.  The object
is the committer process.  While a write blocks, the committer stops all other work,
so clients of its partitions see delays.

Causes:

- Other work contends for the device, such as a parallel build on a shared host.
  Check: `iostat -x 1` on the node; the disk reads `%util` near 100 with high
  `w_await`.
- The device behind the volume is failing.  Check: `dmesg`; it shows I/O errors
  or resets for that disk.
- A test injected a write delay.  Check: `fault`; a `store_write` fault with
  `-delaysec` stands.

The committer logs `x2cmt.write_slow` with the path and the duration in
milliseconds.  A committer blocked long enough also raises `proc_stall` on a
cluster that spins.
