// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: lib_ams (lib) -- Library for AMS middleware, supporting file format & messaging
// Exceptions: NO
// Header: include/lib_ams_metric.h
//
// A process on the AMS bus publishes its counters and gauges on a ring the
// monitor reads, and this is the API for defining and refreshing them.  It is
// separate from include/lib_ams.h because a metric is described in the x2
// protocol -- its type, unit, source, id and sample are x2 ctypes -- so a tree
// that carries lib_ams without x2 carries lib_ams.h and not this header.

#pragma once
#include "include/lib_ams.h"

namespace lib_ams { // update-hdr srcfile:"cpp/lib_ams/(lathist|metric)\.cpp"
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_ams/lathist.cpp
    //

    // Close LAT's live window: freeze its p50, p90, p99, p99.9 and p99.99, exact min
    // and max, sum and count, publish each as one reading of its metric, add the
    // window to the totals since start, and start an empty window.  The quantile walk
    // is O(nbucket), run once a window.  A window with no samples keeps the previous
    // summary, so a metric holds its last value through a quiet spell.
    void LathistSnapshot(lib_ams::FLathist &lat);

    // Record latency DT into LAT, N times.  N is how many messages share DT, as the
    // messages of one record share its delivery.  The cost is a shift, a bucket map
    // and a few adds, with no divide, float or clock read.  The caller supplies the
    // measured duration.  A window closes off this path, in LathistSnapshot.
    void RecordLatency(lib_ams::FLathist &lat, algo::UnDiff dt, u32 n = 1);

    // Close the current window of every histogram this process holds.
    void LathistSnapshotAll();

    // Return the summary of LAT's last closed window as a report.lathist row, in
    // microseconds.  The quantiles are bucket values, good to the histogram's
    // accuracy; the min, max and average are exact.  A tail quantile needs samples: the
    // p99.99 of a window under ten thousand samples is its max.  Every tool that prints a
    // latency summary prints this row.
    report::lathist GetLathistReport(lib_ams::FLathist &lat);

    // Create the latency histogram NAME, lat-<kind>, and return it, so the caller
    // records into it without a lookup.  ACCURACY is the target relative error; finer
    // accuracy costs more buckets.  NAME holds no dot, since a metric's name is its
    // last dotted part and the parts before it name the object that reports it.  The
    // histogram publishes nothing until LathistDefMetric defines its metrics, which a
    // process off any cluster never does.  Call once per histogram at init.
    lib_ams::FLathist &LathistCreate(strptr name, double accuracy = 0.05);

    // Define the metrics of histogram LAT under this process's metric owner, so its
    // distribution reaches x2mon with no per-message metric traffic: p50, p90, p99,
    // p999, p9999, min and max (ns) over the last closed window, sum and count over
    // that window, and one total since start (the sum of every recorded latency, with
    // the samples as its count).  The quantiles and the total carry the label tuple of
    // one Prometheus summary, x2_latency_seconds with proc and lathist; a quantile
    // series names its quantile through the quantile key, and the total's nsecsample
    // unit exports it as the summary's sum and count.  The min, max, window sum and
    // window count carry no tuple, since a summary's sum and count are cumulative and a
    // per-window figure under those names would skew every rate.  BOOST marks every
    // metric boostable, for a process whose readers' boosts say that somebody watches.
    // Quantiles are per process and do not aggregate.
    void LathistDefMetric(lib_ams::FLathist &lat, bool boost = false);

    // -------------------------------------------------------------------
    // cpp/lib_ams/metric.cpp
    //

    // Create the metric NAME, or find the existing one, and return it.  NAME is the
    // process-unique metric name.  TYPE is counter or gauge, and UNIT says what the
    // value counts.  LABEL is the metric's label tuple, printed: its head is the
    // Prometheus family, and each attribute a label; empty leaves the metric off the
    // page.  SetSource attaches the data source later.
    //
    // A new metric is announced to x2mon at once: the row is queued for the publish
    // step, which sends its definition and nothing more while the metric holds no
    // sample.  A reader subscribes only to a metric x2mon has heard of, and a
    // Prometheus counter is expected on the page at zero from its creation.  The step
    // runs between passes, so the definition reflects the row after the SetSource that
    // follows this call in the same pass.
    lib_ams::FMetric &CreateMetric(strptr name, x2_MetricTypeEnum type, x2_UnitEnum unit, strptr label = "");

    // Roll METRIC up into PARENT: PARENT's sample becomes the running sum of its
    // children, so every later update of METRIC adds its delta to PARENT, and on up
    // the chain.  The child reaches its parent through p_rollup; the parent
    // enumerates its children through zd_rollup.
    void SetRollup(lib_ams::FMetric &metric, lib_ams::FMetric &parent);

    // Update METRIC with TIME,VALUE and increment N by 1.  Add the metric to the
    // publish list if the value changed.
    void UpdateMetric(lib_ams::FMetric &metric, algo::UnTime time, u64 value);

    // Push METRIC's TIME,VALUE unconditionally, republishing even when VALUE repeats
    // the recorded value.  UpdateMetric skips a repeat, which suits a level or a
    // counter.  A producer that snapshots a window once a pass can recompute the same
    // value in two windows, and a skipped republish freezes tlast, which a monitor
    // reads as a stopped producer.  TouchMetric always advances tlast and publishes.
    void TouchMetric(lib_ams::FMetric &metric, algo::UnTime time, u64 value);

    // Update METRIC with TIME,VALUE and N (absolute value).  Add the metric to the
    // publish list if the value or count changed.
    void UpdateMetricN(lib_ams::FMetric &metric, algo::UnTime time, u64 value, u64 n);

    // Update metric by polling latest value
    void UpdateMetric(lib_ams::FMetric &metric);

    // Callback step, idle band, every pass while zd_metric_pub holds a row: read each
    // metric row on the publish queue and write a x2.DefMetricMsg for each row not yet
    // announced, then a x2.PubMetricMsg for each row that holds a sample, into the prmon
    // ring.  A row with no sample leaves after its definition.
    //
    // Arming: UpdateMetric and UpdateMetricN insert a row when its value or count
    // changed, and PropagateRollup inserts each rollup ancestor.  MetricSetEnable queues
    // every metric that holds a sample when it turns publication on.
    //
    // Quantum: the whole queue per call, bounded by the ring's room, up to two messages
    // per row.  The target is _db.c_shm_prmon.  While enable_metrics is unset or no prmon
    // ring is open, the list drains without sending and the samples are discarded.
    //
    // A message counts as sent only when the ring accepted it, because x2mon drops every
    // sample of a metric whose definition it never received.  A refused message stays at
    // the head.  A definition longer than the ring's largest message leaves unsent.
    //
    // The step never holds the loop awake, because a stopped monitor would put every
    // producer at a full core.  zd_outshm holds the loop awake until the ring takes its
    // queued messages; a ring with no budget parks the writer in signaled mode.
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_metric_pub_Step(); // dmmeta.fstep:lib_ams.FDb.zd_metric_pub

    // Return TRUE when the definition of a metric named NAME with the label tuple LABEL fits in a
    // message of SHM, the ring to the monitor.  The publish step drops a definition that does not
    // fit, and a gateway that publishes a client's metric (x2gw::UserIn_UGDefMetricMsg) refuses
    // one at once, both by this one test.
    bool DefMetricFitQ(lib_ams::FShm &shm, algo::strptr name, algo::strptr label);

    // Announce METRIC's retirement and delete its row.  A subscriber learns a metric
    // exists only from a DefMetricMsg it already received, so the retirement is sent
    // first.  It is formatted through GetAllocQueue, so a full ring queues it on
    // zd_outmsg and zd_outshm_Step carries it onto prmon as budget allows.  A metric
    // whose definition was never sent has no subscriber to tell.
    void UndefMetric(lib_ams::FMetric &metric);

    // TimeHookOnce step, idle band, on deadline: read one metric's source (a memory
    // location, a function, an fd, or the sum over several locations) and write that
    // metric's sample, its rollup ancestors' samples, and the publish queue.
    //
    // Arming: SetSource and SetPollDelay arm a row by reheaping it with next_poll set
    // to now; a poll_delay of zero disarms it; TracefldToMetric registers most rows,
    // one per counter of a linked library's _db.trace.  The deadline is each metric's
    // poll_delay, 10ms (1s for a file source), rounded onto the process's 10ms poll
    // grid, so one wake polls every metric due at a point.  InitMetric starts the grid
    // at the process's own clock, so two processes on one host do not wake together.
    //
    // Quantum: one metric per firing.  The step takes the earliest-due metric off the
    // heap, pushes next_poll forward by GetPollDelay (boost_delay while boost_expire
    // is ahead of the clock, else poll_delay), reheaps it, and samples through
    // UpdateMetric.  The enclosing Call keeps firing while the head is due against the
    // clock the pass entered with, so one pass polls each due metric at most once and
    // a stall's catch-up burst is bounded by the number of metrics.
    //     (user-implemented function, prototype is in amc-generated header)
    // void bh_metric_poll_Step(); // dmmeta.fstep:lib_ams.FDb.bh_metric_poll

    // Create metrics from trace fields.  STR is a tuple of the calling process's
    // _db.trace that supplies the metric names, such as `x2txn.trace
    // dispatch_Shm_PubMsg:0 dispatch_Shm_PubMsg_cycles:0`.  TRACEREC points at the
    // tracerec, a struct of u64 counters.  A process makes one call per amc-based
    // library linked with it.  A field ending in "_cycles" has CPU cycles as its unit;
    // "del_" or "alloc_" at the start marks a malloc/del counter; "_bytes" at the end
    // marks a byte count.  Dispatch metrics roll up across modules: every linked
    // library that dispatches the same message shares one process-level metric whose
    // value sums the contributing memory locations, each recorded as an FMetricsrc on
    // metric.src.
    void TracefldToMetric(void *tracerec, algo::strptr str);

    // Define one metric of TYPE per field of a record of u64 fields, each named by its field
    // and read from it.  REC points at the record, SIZE is its size, and STR is the record
    // printed as a tuple, such as `atfunit.Rec  rec_first:0  rec_second:0`, whose
    // attributes name the fields in memory order.  The caller's schema makes every field a u64;
    // the size check catches a tuple that does not print one attribute per u64 of SIZE, not a
    // field of another type that padding hides.  A record that fails the check, or whose tuple
    // does not read, defines nothing and is refused by name (lib_ams.record_metric), since its
    // fields would read the wrong memory.  Each metric is <owner>.<field>, as MetricDef names it.
    void RecordToMetric(void *rec, u32 size, algo::strptr str, x2_MetricTypeEnum type);

    // close fd
    //     (user-implemented function, prototype is in amc-generated header)
    // void arg_Cleanup(lib_ams::FMetric &metric); // dmmeta.ffunc:lib_ams.FMetric.arg.Cleanup

    // Attach source value ARG, an opaque pointer, of type TYPE, to METRIC.
    // u32, u64: ARG points at the value in memory.  ARG2, if given, points at the
    // counter of updates; otherwise a change of *ARG counts one update.
    // u32fun, i32fun, u64fun: ARG points at a function returning that type.
    // u64fd: ARG is the file descriptor from which an ascii u64 is parsed.
    // dispatch, step: ARG is the counter of updates, ARG2 the CPU clocks spent.
    // alloc: ARG points at the number of allocations, ARG2 at the deletions.
    // A file-backed source polls once a second; every other source polls at 100Hz
    // before any boost.
    algo::SchedTime GetSourcePollDelay(x2::MetricSource source);

    // Polling is enabled if the value requires it.
    void SetSource(lib_ams::FMetric &metric, x2::MetricSource type, void *arg, void *arg2 = NULL);

    // Set the poll delay of METRIC to DELAY seconds.  A zero or negative DELAY
    // disables polling; UpdateMetric still runs to calculate the rate.
    void SetPollDelay(lib_ams::FMetric &metric, double delay);

    // Return the interval of METRIC's next poll: its boosted delay while a boost
    // stands on it, otherwise its base poll_delay.
    algo::SchedTime GetPollDelay(lib_ams::FMetric &metric);

    // Return the time METRIC is next due: one poll interval after the current clock,
    // rounded down onto this process's poll grid and kept after the current clock.
    // Without the grid a late poll would push its deadline later by the same amount,
    // the deadlines of about 130 sniffer metrics would spread across the 10ms period,
    // and the loop would wake once per metric.  The grid's points are the fastest
    // interval any polled source is sampled at, and every interval is a whole number
    // of points.  The grid starts at the process's own origin (InitMetric).
    algo::SchedTime GetNextPoll(lib_ams::FMetric &metric);

    // Ask that METRIC be sampled MULT times its base rate for SEC seconds, then fall
    // back to base on its own.  A reader knows only how much faster it wants a metric,
    // so the multiplier travels the whole path from the keypress to this call, and
    // dividing poll_delay by it honors it.  A MULT of 1 or less asks for the base rate
    // or slower, which lapsing the boost already gives, and still lapses a standing
    // boost.  Three cases refuse the boost:
    // - a metric this process pushes has poll_delay zero and nothing to give;
    // - a metric the catalog marks not boostable (x2db.metric_name boost:N, copied
    // onto the row at creation), because faster sampling costs real CPU or I/O or
    // rereads a value that cannot change faster;
    // - a metric already at its source's own cadence: the result is clamped to it.
    // A metric its producer pushes at a declared interval (SetPushDelay) is boosted
    // against that interval, unclamped and unscheduled; the producer reads boost_delay
    // and boost_expire to decide how often to push.
    void BoostMetric(lib_ams::FMetric &metric, u32 mult, double sec);

    // Declare that the producer pushes METRIC once every DELAY seconds, the interval a
    // boost on METRIC divides, and mark its source push.  A metric pushed once per
    // measurement window, such as a sniffer's latency gauge, has no poll interval, so
    // a reader's boost would be refused without a declared one.  Such a producer
    // pushes nothing for a window that measured nothing, so with the push source
    // silence means no reading; with any other source silence means no change.
    void SetPushDelay(lib_ams::FMetric &metric, double delay);
    void SetSourceFile(lib_ams::FMetric &metric, algo::strptr arg);
    void SetSource(lib_ams::FMetric &metric, u32 &arg);
    void SetSource(lib_ams::FMetric &metric, u64 &arg);
    void SetSource(lib_ams::FMetric &metric, u32 (*arg)());
    void SetSource(lib_ams::FMetric &metric, i32 (*arg)());
    void SetSource(lib_ams::FMetric &metric, u64 (*arg)(lib_ams::FMetric &metric));
    void RemoveSource(lib_ams::FMetric &metric);

    // Open the prmon ring if it exists and is not open yet, and enroll the substrate
    // traces (algo_lib, lib_ams) as metrics the first time.  Opt-in, since it starts
    // 100Hz polling and a short-lived process that relies on natural exit must not
    // call it.  Long-running modules call this from lib_x2::Init; userprocs go
    // through MetricStdEnable/MetricDef, which call it on every definition.  A flag
    // guards the enrollment, since a node with no monitor never gets a ring and a
    // second enrollment would double a dispatch metric's count.  The first call starts
    // this process's poll grid at the current time (GetNextPoll).
    void InitMetric();

    // Turn metric publication on or off for this process, as ENABLE says.  A metric
    // created or sampled while publication was off left the queue unsent, and one
    // whose value never moves again, such as the polled clock rate or a level pushed
    // once at startup, would never be announced.  So turning publication on queues
    // every metric, and the first publication carries the table as it stands.
    void MetricSetEnable(bool enable);

    // Open the prmon ring (if not already) and turn on metric publication for this
    // process.  A client/userproc applies no /sys/cmd, so it opts in here.
    void MetricEnable();

    // Surface the amc-generated trace counters described by (TRACEREC,STR) as
    // metrics, and enable publication.  Opt-in: nothing registers until called.
    void MetricStdEnable(void *tracerec, algo::strptr str);

    // Return the identity this process's metrics are stored under: the nickname (a
    // userproc's name, handed down in the `-proc:` spec) when one is set, the proc id
    // otherwise.  A userproc's metrics are then queryable by its creator's name
    // (`metric meng.%`).
    tempstr MetricOwner();

    // Define a custom metric NAME of TYPE measured in UNIT, enable publication, and
    // return the metric.  The stored key is <owner>.NAME (MetricOwner), as for every
    // other metric, so the `metric` command finds it.  Refresh with
    // MetricSet/MetricInc, or bind a source with SetSource.  LABEL is the metric's
    // label tuple, printed: its head is the Prometheus family and each attribute a
    // label; empty leaves the metric off the page.  BOOST marks the metric boostable,
    // meaning faster sampling is worth its cost.  A userproc has no metric-name
    // catalog, so its author states it here; the mark travels once, in the definition.
    lib_ams::FMetric &MetricDef(strptr name, x2_MetricTypeEnum type, x2_UnitEnum unit, bool boost = false, strptr label = "");

    // Apply the boost MSG carries to every metric it names that this process owns.  A
    // boost addressed to another process is ignored.  An id that names no metric
    // here, as one that already retired, counts in n_boost_unknown, since the request
    // came off a lossy control lane.
    void ApplyBoostMsg(x2::BoostMetricMsg &msg);

    // Set METRIC's current value (published on the next pub step).
    void MetricSet(lib_ams::FMetric &metric, u64 value);

    // Add DELTA to METRIC's current value.
    void MetricInc(lib_ams::FMetric &metric, u64 delta = 1);
}
