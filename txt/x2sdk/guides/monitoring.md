## Monitoring a cluster
<a href="#monitoring-a-cluster"></a>

Every X2 process counts what it does and measures how long it takes.  The
monitor of each node, x2mon, collects those metrics and the node's alarms, and
serves them three ways: to `x2cli`, to a Prometheus scraper at each gateway's
`GET /metrics`, and to the browser console
([Serving and using the UI](/txt/x2sdk/guides/ui.md#metrics)).  This guide says how to read each,
how a metric becomes Prometheus series, what each latency histogram times, and
where the alarms are.  The [metric table](#metric-table) at the end lists every
metric the catalog defines.  [Tuning a cluster](/txt/x2sdk/guides/tuning.md)
says which metrics show the effect of each setting, and
[Deploying a cluster on AWS](/txt/x2sdk/guides/deploy.md#reach-the-metrics-and-alarms)
says where a deployed sample cluster serves them.

### Reading metrics with x2cli
<a href="#reading-metrics-with-x2cli"></a>

`metric` lists the metrics of the whole cluster; a name pattern narrows it
([metric](/txt/protocol/x2cmd/metric.md)):

```bash
echo 'metric %deliver_bytes' | x2cli -r
```

Each row carries these columns:

| Column   | Value |
| -------- | ----- |
| `from`   | the monitor that served the row, one per node |
| `metric` | the key: the object the metric describes, then the metric name |
| `unit`   | the unit of `vlast` |
| `tlast`  | when the value last changed |
| `vlast`  | the value: a counter's total since start, or a gauge's reading |
| `n`      | the number of updates, or the messages of a byte counter |
| `rate`   | a counter's movement over the last completed second |

The object in a key is a process (`x2gw-0-0`), a node (`node-0`), a block
device (`node-0.disk-nvme1n1`), a storage volume, a partition
(`x2txn-0-0./sys/txn/part-0`), a gateway port (`x2gw-0-3.x2-ctrl-0`) or a
fabric group.  `vlast` prints sizes and times in readable units; `-n` prints
plain numbers, and `-ssim` prints one tuple per row.  A byte counter (unit
`bytemsg`) carries two totals, so its `rate` is bytes per second and the
messages are in `n`.  A gauge has no rate.  A process publishes a value when it
changes, so `tlast` tells how fresh the value is.

### Reading metrics with Prometheus
<a href="#reading-metrics-with-prometheus"></a>

Each gateway answers `GET /metrics` on its HTTP port with the metrics of its own
node, in the Prometheus exposition format.  Scrape one gateway of every node:
a node whose gateways are down is then one missing target, and the other nodes
still report.  `gwport` lists the ports; on the AWS samples the HTTP port of
each node's ctrl gateway is 21063 on the p clusters and 21003 on `aws-amd64-4`
([Reach the metrics and alarms](/txt/x2sdk/guides/deploy.md#reach-the-metrics-and-alarms)).

```bash
echo 'gwport %http%' | x2cli -r
```

A scrape configuration names one target per node and reads the token from a
file, so the token stays off every command line
([Access to the full page](#access-to-the-full-page)):

```yaml
scrape_configs:
  - job_name: x2
    authorization:
      credentials_file: /etc/prometheus/x2-metrics.token
    static_configs:
      - targets: ['<node 0 address>:21063', '<node 1 address>:21063', '<node 2 address>:21063', '<node 3 address>:21063']
```

`prometheus` prints the same exposition for the whole cluster at a terminal
([prometheus](/txt/protocol/x2cmd/prometheus.md)):

```bash
echo 'prometheus' | x2cli -r
```

The kit deploys no Prometheus, Grafana or alert rules; point your own scraper
at the gateways.  No series carries an alarm: read alarms as
[Alarms](#alarms) says.

Coming soon: a monitoring kit that deploys a scraper, dashboards and alert rules.

### Series names
<a href="#series-names"></a>

A metric reaches Prometheus when it has a family, the `Prometheus family` of the
[metric table](#metric-table), and the labels of its row.  The monitor adds the
label `x2node`, the node the series came from, to every series.  The family
becomes series by the metric's type and unit:

| Metric                         | Series |
| ------------------------------ | ------ |
| counter                        | `<family>_total` |
| gauge                          | `<family>` |
| unit `bytemsg`                 | `<family>_bytes_total` and `<family>_msgs_total` |
| unit `clocks` (step, dispatch) | `<family>_calls_total` and `<family>_seconds_total` |
| a record pool (`pool`)         | `<family>_objects`, a gauge, and `<family>_allocs_total` |
| a latency histogram (`lat`)    | the summary `<family>`, with `_sum` and `_count` |

A value in nanoseconds exports in seconds.  So the gateway's `deliver_bytes`
becomes two series:

```
x2_gw_deliver_bytes_total{x2node="node-0",proc="x2gw-0-0"} <bytes>
x2_gw_deliver_msgs_total{x2node="node-0",proc="x2gw-0-0"} <messages>
```

A row whose family reads x2cli only has none and shows in `metric` alone.  Beside the
catalog, each process exports the counters of its own code, as
`x2_<namespace>_<counter>_total` with the label `proc`; `metric` shows them as
`<process>.<counter>`, or `<process>.<namespace>-<counter>` for a library's,
mostly `n_<event>`.  They name the code's internal
events and serve diagnosis; the catalog holds the metrics an operator watches.

### Access to the full page
<a href="#access-to-the-full-page"></a>

A request with no token is served as `anon`, and sees the totals alone: no
metric that a process reports per stream, and none that a client publishes.
`metric` and `prometheus` both gate them on `r` on `/sys/cap/metric`.  The `ui`
principal, the console's, holds that right; give a scraper a principal of its
own that holds it too, as root:

```bash
x2cli -r <<'EOF'
user metrics -create
acl /sys/cap/metric -addperm:metrics:+r
token -create -user:metrics -perm:r
EOF
```

`token -create -perm:r` mints a token that reads and neither writes nor
creates.  `user -create` prints the user's first token too, which `token <id>
-del` revokes.
Write the read token into the file the scrape configuration names, readable by
the scraper alone.  The token is a bearer credential, and the HTTP port sends it
in cleartext: scrape from inside the cluster's network, or serve TLS
([Serve TLS and make the users](/txt/x2sdk/guides/deploy.md#serve-tls-and-make-the-users))
and scrape the HTTPS port with the cluster's `ca.crt`.

### Latency histograms
<a href="#latency-histograms"></a>

The catalog row `lat` stands for every latency histogram.  A process closes a
histogram's window once a second and publishes its summary: the quantiles p50,
p90, p99, p99.9 and p99.99, the min and max, the window's sum and count, and a
total since start.  A window with no samples keeps the last summary.  In
`metric` a histogram reads `<process>.lat-<histogram>-<figure>`, as
`x2cmt-0-0.lat-store_sync-p99`; in Prometheus each one is the summary
`x2_latency_seconds` with the labels `proc` and `lathist`, one series per
quantile and the total as `_sum` and `_count`.  The min, max and window figures
show in `metric` alone.  Quantiles are per process and do not add up across
processes, and the p99.99 of a window under ten thousand samples is its max.

| Histogram        | Process | Times |
| ---------------- | ------- | ----- |
| `gw_arrive`      | x2gw    | a record's arrival at a gateway read, from its sequencing |
| `gw_deliver`     | x2gw    | a record's write to a native client, from its sequencing |
| `rx_arrive`      | x2txn   | a live record's save in the txn's cache, from its sequencing |
| `store_write`    | x2cmt   | one write to a partition store |
| `store_sync`     | x2cmt   | one sync of a store to its drive |
| `store_read`     | x2cmt   | one in-place read from a store |
| `store_pace`     | x2cmt   | one start of writeback |
| `store_ring`     | x2cmt   | one read through the drive ring of an NVMe volume |
| `store_open`     | x2cmt   | a store's open, its tail replay included |
| `store_rotate`   | x2cmt   | a store rotation, while it blocks the committer |
| `store_hold`     | x2cmt   | a record held for want of its store, until the wake |
| `store_snaphold` | x2cmt   | a record held for a store's snapshot, until it lands |
| `x2_ack`         | x2snf   | a native publish on the wire, to its ack |
| `x2_seq`         | x2snf   | a native write, to the delivery of each of its messages |
| `x2_committed`   | x2snf   | a record's sequencing, to its delivery on the wire |
| `kafka_req`      | x2snf   | a Kafka request, to its response |
| `kafka_prod`     | x2snf   | a Kafka produce, to its response, per partition |
| `kafka_fetch`    | x2snf   | a Kafka produce, to the fetch of each record it wrote |

The three that start at sequencing read the time the appender stamped on the
record, on its own node's clock, so on another node they include the offset
between the two clocks; the gauge `clock_maxerror_ns` gives each node's bound.
A store write, read or writeback start of 3 seconds or more also counts on the
committer's `n_write_slow`, `n_read_slow` or `n_pace_slow`, and a sync of 10
seconds or more on `n_sync_slow`.  The `x2snf` histograms come from the
sniffer, on a node that runs one.  A
histogram with no sample yet shows no series.

### Alarms
<a href="#alarms"></a>

An alarm names a condition and the object it stands on.  `alarm` lists the
active alarms of the cluster, and `-all` adds the cleared and shelved ones
([alarm](/txt/protocol/x2cmd/alarm.md)):

```bash
echo 'alarm' | x2cli -r
```

`GET /api/v1/alarm` answers the same list over HTTP, and the console's health
page ([Cluster health and alarms](/txt/x2sdk/guides/ui.md#cluster-health-and-alarms)) shows it with the worst active severity; an alarm's own page there charts
the metric that raised it.  [X2 alarm codes](/txt/x2/alarm-code.md) explains
each code: what you see, what it means for your data and clients, and what to
do.  [X2 Alarms](/txt/x2/alarm.md) explains severity, the windows that decide
when an alarm raises and clears, and shelving.

Coming soon: troubleshooting a cluster from its node logs, the reason a
request was refused, and what to collect for support.

### Metric table
<a href="#metric-table"></a>
| Metric                         | Type    | Unit    | Prometheus family                      | Labels |
| ------------------------------ | ------- | ------- | -------------------------------------- | ------ |
| `append_bytes`                 | counter | bytemsg | `x2_txn_append`                        | proc, x2node |
| `bw_in_allowance_exceeded`     | counter |         | `x2_intf_bw_in_allowance_exceeded`     | intf, x2node |
| `bw_out_allowance_exceeded`    | counter |         | `x2_intf_bw_out_allowance_exceeded`    | intf, x2node |
| `clock_maxerror_ns`            | gauge   | nsec    | `x2_node_clock_maxerror_ns`            | x2node |
| `cmt_lag`                      | gauge   |         | `x2_cmt_lag`                           | part, proc, x2node |
| `cmt_read_bytes`               | counter | byte    | `x2_cmt_read_bytes`                    | proc, x2node |
| `cmt_write_bytes`              | counter | byte    | `x2_cmt_write_bytes`                   | proc, x2node |
| `commit_error`                 | counter |         | `x2_cmt_commit_error`                  | proc, x2node |
| `conn_congested`               | gauge   |         | x2cli only                             |  |
| `conn_read_byte`               | counter | bytemsg | x2cli only                             |  |
| `conn_write_byte`              | counter | bytemsg | x2cli only                             |  |
| `conntrack_allowance_exceeded` | counter |         | `x2_intf_conntrack_allowance_exceeded` | intf, x2node |
| `cpu_hz`                       | gauge   | hz      | `x2_proc_cpu_hz`                       | proc, x2node |
| `data_bytes`                   | gauge   | byte    | `x2_proc_data_bytes`                   | proc, x2node |
| `dedup_cut`                    | gauge   | sec     | `x2_dedup_cut`                         | part, proc, stream, x2node |
| `deliver_bytes`                | counter | bytemsg | `x2_gw_deliver`                        | proc, x2node |
| `disk_online`                  | gauge   |         | `x2_disk_online`                       | disk, x2node |
| `disk_read_bytes`              | counter | byte    | `x2_disk_read_bytes`                   | disk, x2node |
| `disk_write_bytes`             | counter | byte    | `x2_disk_write_bytes`                  | disk, x2node |
| `dispatch`                     | counter | clocks  | `x2_dispatch`                          | dispatch, msg, proc, x2node |
| `elect_reach`                  | gauge   |         | `x2_mon_elect_reach`                   | proc, x2node |
| `fbuf`                         | counter | bytemsg | `x2_fbuf`                              | fbuf, ns, proc, x2node |
| `gw_conn_active`               | gauge   |         | `x2_gw_conn_active`                    | port, proc, x2node |
| `gw_conn_congested`            | gauge   |         | `x2_gw_conn_congested`                 | port, proc, x2node |
| `gw_conn_fetch`                | gauge   |         | `x2_gw_conn_fetch`                     | port, proc, x2node |
| `gw_conn_probe`                | counter |         | `x2_gw_conn_probe`                     | port, proc, x2node |
| `gw_conn_produce`              | gauge   |         | `x2_gw_conn_produce`                   | port, proc, x2node |
| `gw_conn_read_byte`            | counter | bytemsg | `x2_gw_conn_read`                      | port, proc, x2node |
| `gw_conn_refuse`               | counter |         | `x2_gw_conn_refuse`                    | port, proc, x2node |
| `gw_conn_write_byte`           | counter | bytemsg | `x2_gw_conn_write`                     | port, proc, x2node |
| `gw_produce_refused`           | counter |         | `x2_gw_produce_refused`                | proc, reason, x2node |
| `hugetlb_bytes`                | gauge   | byte    | `x2_proc_hugetlb_bytes`                | proc, x2node |
| `intf_rx_bytes`                | counter | byte    | `x2_intf_rx_bytes`                     | intf, x2node |
| `intf_tx_bytes`                | counter | byte    | `x2_intf_tx_bytes`                     | intf, x2node |
| `lat`                          | gauge   | nsec    | `x2_latency_seconds`                   | lathist, proc, quantile, x2node |
| `linklocal_allowance_exceeded` | counter |         | `x2_intf_linklocal_allowance_exceeded` | intf, x2node |
| `locked_bytes`                 | gauge   | byte    | `x2_proc_locked_bytes`                 | proc, x2node |
| `mc_rx_bytes`                  | counter | byte    | `x2_intf_mc_rx_bytes`                  | intf, x2node |
| `mc_rx_packets`                | counter |         | `x2_intf_mc_rx_packets`                | intf, x2node |
| `mc_tx_bytes`                  | counter | byte    | `x2_intf_mc_tx_bytes`                  | intf, x2node |
| `mc_tx_packets`                | counter |         | `x2_intf_mc_tx_packets`                | intf, x2node |
| `mem_avail_bytes`              | gauge   | byte    | `x2_node_mem_avail_bytes`              | x2node |
| `mem_total_bytes`              | gauge   | byte    | `x2_node_mem_total_bytes`              | x2node |
| `mem_used_bytes`               | gauge   | byte    | `x2_node_mem_used_bytes`               | x2node |
| `n_fd`                         | gauge   |         | `x2_proc_n_fd`                         | proc, x2node |
| `node_online`                  | gauge   |         | `x2_node_online`                       | peer, proc, x2node |
| `nonvoluntary_ctxt_switches`   | counter |         | `x2_proc_nonvoluntary_ctxt_switches`   | proc, x2node |
| `nvme_media_errors`            | counter |         | `x2_nvme_media_errors`                 |  |
| `nvme_probe`                   | gauge   | nsec    | `x2_nvme_probe_nsec`                   |  |
| `nvme_spare`                   | gauge   |         | `x2_nvme_spare_percent`                |  |
| `nvme_temp`                    | gauge   |         | `x2_nvme_temperature_kelvin`           |  |
| `nvme_used`                    | gauge   |         | `x2_nvme_used_percent`                 |  |
| `nvme_warning`                 | gauge   |         | `x2_nvme_critical_warning`             |  |
| `peer_rx_bytes`                | counter | byte    | `x2_peer_rx_bytes`                     | peer, peerzone, proc, x2node |
| `pool`                         | gauge   |         | `x2_pool`                              | ns, pool, proc, x2node |
| `pps_allowance_exceeded`       | counter |         | `x2_intf_pps_allowance_exceeded`       | intf, x2node |
| `read_fly`                     | gauge   |         | `x2_read_fly`                          | part, proc, x2node |
| `records_lost`                 | gauge   |         | `x2_records_lost`                      | part, proc, stream, x2node |
| `ret_forfeit`                  | gauge   |         | `x2_ret_forfeit`                       | part, proc, x2node |
| `ret_hold`                     | gauge   |         | `x2_ret_hold`                          | part, proc, x2node |
| `rx_buff_alloc_err`            | counter |         | `x2_intf_rx_buff_alloc_err`            | intf, x2node |
| `rx_bytes`                     | counter | byte    | `x2_grp_rx_bytes`                      | grp, grptype, proc, x2node |
| `rx_discards_phy`              | counter |         | `x2_intf_rx_discards_phy`              | intf, x2node |
| `rx_out_of_buffer`             | counter |         | `x2_intf_rx_out_of_buffer`             | intf, x2node |
| `rx_oversize_pkts_sw_drop`     | counter |         | `x2_intf_rx_oversize_pkts_sw_drop`     | intf, x2node |
| `rx_packets`                   | counter |         | `x2_intf_rx_packets`                   | intf, x2node |
| `seg_read`                     | counter |         | `x2_cmt_seg_read`                      | proc, x2node |
| `settled`                      | gauge   |         | `x2_mon_settled`                       | proc, x2node |
| `size`                         | gauge   | byte    | `x2_disk_size_bytes`                   | disk, x2node |
| `step`                         | counter | clocks  | `x2_step`                              | ns, proc, step, x2node |
| `storage_alert`                | gauge   |         | `x2_storage_alert`                     | proc, storage, x2node |
| `storage_avail_bytes`          | gauge   | byte    | `x2_storage_avail_bytes`               | storage, x2node |
| `storage_online`               | gauge   |         | `x2_storage_online`                    | proc, storage, x2node |
| `storage_total_bytes`          | gauge   | byte    | `x2_storage_total_bytes`               | storage, x2node |
| `storage_used_bytes`           | gauge   | byte    | `x2_storage_used_bytes`                | storage, x2node |
| `store_devreq`                 | gauge   |         | `x2_store_devreq`                      |  |
| `store_dup`                    | gauge   |         | `x2_store_dup`                         | part, proc, x2node |
| `tx_bytes`                     | counter | byte    | `x2_grp_tx_bytes`                      | grp, grptype, proc, x2node |
| `tx_packets`                   | counter |         | `x2_intf_tx_packets`                   | intf, x2node |
| `tx_queue_dropped`             | counter |         | `x2_intf_tx_queue_dropped`             | intf, x2node |
| `vm_bytes`                     | gauge   | byte    | `x2_proc_vm_bytes`                     | proc, x2node |
| `vmrss_bytes`                  | gauge   | byte    | `x2_proc_vmrss_bytes`                  | proc, x2node |
| `voluntary_ctxt_switches`      | counter |         | `x2_proc_voluntary_ctxt_switches`      | proc, x2node |

- `append_bytes`: Bytes an appender sequenced, the fabric ingest whatever transport carried the record in; n counts its messages
- `bw_in_allowance_exceeded`: AWS ENA inbound bandwidth cap exceeded; NIC counter via ethtool ioctl
- `bw_out_allowance_exceeded`: AWS ENA outbound bandwidth cap exceeded; NIC counter via ethtool ioctl
- `clock_maxerror_ns`: Kernel maximum error of the node system clock; ntp_adjtime
- `cmt_lag`: Positions between a partition's end and its slowest committer's next write; the appender publishes it at each commit heartbeat
- `cmt_read_bytes`: Bytes a committer served from its store to fetch cursors; n counts the refills
- `cmt_write_bytes`: Bytes a committer wrote to its store; n counts the writes
- `commit_error`: Commits refused for want of a mounted volume; in-memory x2cmt counter
- `conn_congested`: 1 while a connection's out buffer is past its high-water mark
- `conn_read_byte`: Bytes read from one gateway connection
- `conn_write_byte`: Bytes written to one gateway connection
- `conntrack_allowance_exceeded`: AWS ENA conntrack cap exceeded; NIC counter via ethtool ioctl
- `cpu_hz`: The clock rate step and dispatch cycles count in; lib_ams polls it once a second
- `data_bytes`: Private writable address space; x2sens reads VmData and VmStk from /proc/<pid>/status
- `dedup_cut`: Seconds a dedup window falls short of its declared window; 0 while it holds it whole
- `deliver_bytes`: Bytes of the records a gateway wrote to its readers; n counts their messages
- `disk_online`: 1 while the block device is present; pushed by x2mon off each x2sens disk answer
- `disk_read_bytes`: Bytes read from the block device; x2sens parses /proc/diskstats
- `disk_write_bytes`: Bytes written to the block device; x2sens parses /proc/diskstats
- `dispatch`: Cycles spent dispatching one message type; n counts the calls; lib_ams registers it from the dispatch trace fields
- `elect_reach`: Electors this monitor reaches, itself included; pushed every pass
- `fbuf`: Bytes through one traced buffer; n counts its messages; lib_ams registers it from the fbuf trace fields
- `gw_conn_active`: Connections the gateway or port holds; n counts every one accepted since start
- `gw_conn_congested`: Port/process rollup: connections whose out buffer is past its high-water mark
- `gw_conn_fetch`: Port/process rollup: fetches the port's client sessions hold open
- `gw_conn_probe`: Connections that ended without ever having a session; n counts every one accepted
- `gw_conn_produce`: Port/process rollup: produces the port's client sessions have queued
- `gw_conn_read_byte`: Bytes read over a gateway's or port's connections; rollup of conn_read_byte
- `gw_conn_refuse`: Connections refused at the conn cap; n counts every one accepted since start
- `gw_conn_write_byte`: Bytes written over a gateway's or port's connections; rollup of conn_write_byte
- `gw_produce_refused`: Produces a gateway refused, by reason
- `hugetlb_bytes`: HugetlbPages of the process; x2sens reads /proc/<pid>/status
- `intf_rx_bytes`: Unicast bytes the network interface received; mlx5 vport counter
- `intf_tx_bytes`: Unicast bytes the network interface sent; mlx5 vport counter
- `lat`: A latency summary's series: quantile gauges and total sum and count; lib_ams registers them per histogram
- `linklocal_allowance_exceeded`: AWS ENA link-local cap exceeded; NIC counter via ethtool ioctl
- `locked_bytes`: VmLck of the process; x2sens reads /proc/<pid>/status
- `mc_rx_bytes`: Multicast bytes the network interface received; mlx5 vport counter, Ethernet or RDMA
- `mc_rx_packets`: Multicast packets the network interface received; mlx5 vport counter, Ethernet or RDMA
- `mc_tx_bytes`: Multicast bytes the network interface sent; mlx5 vport counter, Ethernet or RDMA
- `mc_tx_packets`: Multicast packets the network interface sent; mlx5 vport counter, Ethernet or RDMA
- `mem_avail_bytes`: MemAvailable of the node; x2sens reads /proc/meminfo
- `mem_total_bytes`: Total node memory; x2sens calls sysinfo
- `mem_used_bytes`: Node memory in use, total less free; x2sens calls sysinfo
- `n_fd`: Open file descriptors; x2sens counts /proc/<pid>/fd
- `node_online`: 1 while a supervisor records the peer node up; pushed on state change by x2sup
- `nonvoluntary_ctxt_switches`: Nonvoluntary context switches; x2sens reads /proc/<pid>/status
- `nvme_media_errors`: Unrecovered data integrity errors an SPDK drive reports
- `nvme_probe`: Time of x2dev's last write, flush and read-back probe of a volume
- `nvme_spare`: Spare capacity left on an SPDK drive, percent
- `nvme_temp`: Composite temperature of an SPDK drive in kelvin; x2dev reads the health log
- `nvme_used`: Share of an SPDK drive's rated endurance used, percent
- `nvme_warning`: Critical warning bits of an SPDK drive; nonzero is a drive reporting a fault
- `peer_rx_bytes`: Bytes a txn received over the fabric from one node; n counts datagrams
- `pool`: Records live in one FDb pool, with allocations as its count; lib_ams registers it from the alloc/del trace fields
- `pps_allowance_exceeded`: AWS ENA packets/sec cap exceeded; NIC counter via ethtool ioctl
- `read_fly`: Store reads in flight on the committer's ring, sampled each flush tick
- `records_lost`: Positions of a stream that every committer of its partition told a reader it lacks, above the stream's retention floor; 0 once they read again
- `ret_forfeit`: 1 while the partition floor passes a live committer that lagged past cmtfloormb
- `ret_hold`: 1 while a referenced cut's hold keeps the partition's store over its retention budget
- `rx_buff_alloc_err`: rx buffer allocation failures (mlx5); NIC counter via ethtool ioctl
- `rx_bytes`: Bytes a member received on a group, or its ring read offset; n counts a fabric group's datagrams
- `rx_discards_phy`: PHY-level rx discards (mlx5); NIC counter via ethtool ioctl
- `rx_out_of_buffer`: NIC rx ring overflow (mlx5); NIC counter via ethtool ioctl
- `rx_oversize_pkts_sw_drop`: rx oversize packet sw drops (mlx5); NIC counter via ethtool ioctl
- `rx_packets`: Unicast packets the network interface received; mlx5 vport counter
- `seg_read`: Store segment data reads at the serve (companion of read_bytes); in-memory x2cmt counter
- `settled`: 1 once the monitor dropped its shelving mode; an alarm raised and cleared before that is silent. Pushed once
- `size`: Disk size in bytes, pushed by x2mon off each x2sens disk answer
- `step`: Cycles one step spent; n counts its runs; lib_ams registers it from the step trace fields
- `storage_alert`: 1 while the volume is non-online; x2sens calls statvfs
- `storage_avail_bytes`: statvfs f_bavail on a storage mount
- `storage_online`: 1 while the volume commits; x2sens calls statvfs
- `storage_total_bytes`: statvfs f_blocks on a storage mount
- `storage_used_bytes`: statvfs f_blocks-f_bfree on a storage mount
- `store_devreq`: Store requests in flight to x2dev; absent with no x2dev ring or DMA region
- `store_dup`: 1 while two volumes of the node hold a store of the partition and the committer opens neither
- `tx_bytes`: Bytes a member sent on a group, or a ring's write offset; n counts a fabric group's messages
- `tx_packets`: Unicast packets the network interface sent; mlx5 vport counter
- `tx_queue_dropped`: tx queue drops (mlx5); NIC counter via ethtool ioctl
- `vm_bytes`: Virtual memory size; x2sens reads /proc/<pid>/status
- `vmrss_bytes`: Resident set size; x2sens reads /proc/<pid>/status
- `voluntary_ctxt_switches`: Voluntary context switches; x2sens reads /proc/<pid>/status
