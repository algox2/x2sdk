// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Source: cpp/lib_ams/metric.cpp
//
// Each X2 module has a database of metrics.  A metric has a unique name (primary
// key), a most recent sample (tlast, vlast, n in metric.sample) and a couple of
// past values (from 1 second, 1 min, 1 hr ago).  METRIC is the umbrella term for
// a GAUGE, which goes up and down, or a COUNTER, which only goes up (x2.MetricType).
// CreateMetric makes a metric.  Updates arrive by UpdateMetric, or by polling a
// source registered with one of the SetSource functions, N times a second (100 by
// default).  A polled update counts when the sampled value differs from the last.
// With lib_ams::_db.enable_metrics TRUE, modified metrics go to the AMS bus in
// PubMetricMsg, and the first update goes in DefMetricMsg.  UndefMetric retires a
// metric whose subject went away: it deletes the row and, if a DefMetricMsg was
// sent, queues an UndefMetricMsg so a subscriber drops the name.
//
// Public metric API for X2 modules and external userprocs.  lib_ams::Init opens
// the prmon ring.  A server module switches publication on when it applies the end
// of the bootstrap on /sys/cmd; a client or userproc applies no /sys/cmd and opts
// in through these calls.
//

#include "include/algo.h"
#include "include/lib_ams_metric.h"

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
lib_ams::FMetric &lib_ams::CreateMetric(strptr name, x2_MetricTypeEnum type, x2_UnitEnum unit, strptr label DFLTVAL("")) {
    lib_ams::FMetric *metric = lib_ams::ind_metric_Find(name);
    if (metric) {
        prerr("lib_ams: metric " << metric->metric << " already registered as " << metric->type);
    } else {
        metric = &metric_Alloc();
        metric->metric = name;
        metric->label = label;
        metric->type = type;
        metric->unit = unit;
        metric->id.proc_id = lib_ams::_db.proc_id;
        // The index comes from a monotone counter, not the table's size: a subscriber resolves
        // an update by index, so a reused index would land one metric's samples on another.
        metric->id.index = lib_ams::_db.metric_index_top++;
        metric_XrefMaybe(*metric);
        zd_metric_pub_Insert(*metric);
    }
    return *metric;
}

// Roll METRIC up into PARENT: PARENT's sample becomes the running sum of its
// children, so every later update of METRIC adds its delta to PARENT, and on up
// the chain.  The child reaches its parent through p_rollup; the parent
// enumerates its children through zd_rollup.
void lib_ams::SetRollup(lib_ams::FMetric &metric, lib_ams::FMetric &parent) {
    metric.p_rollup = &parent;
    zd_rollup_Insert(parent, metric);
}

// Carry a sample delta (DVALUE,DN) from METRIC up its rollup chain.  Each parent
// is the sum of its children, so the same delta applies at every level; TIME
// stamps each ancestor and the changed parent is queued for publish.  Modular
// unsigned arithmetic keeps a falling gauge correct as the delta wraps.
static void PropagateRollup(lib_ams::FMetric &metric, algo::UnTime time, u64 dvalue, u64 dn) {
    if (dvalue || dn) {
        lib_ams::FMetric *parent = metric.p_rollup;
        while (parent) {
            parent->sample.vlast += dvalue;
            parent->sample.n += dn;
            parent->sample.tlast = time;
            lib_ams::zd_metric_pub_Insert(*parent);
            parent = parent->p_rollup;
        }
    }
}

// Update METRIC with TIME,VALUE and increment N by 1.  Add the metric to the
// publish list if the value changed.
void lib_ams::UpdateMetric(lib_ams::FMetric &metric, algo::UnTime time, u64 value) {
    if (value != metric.sample.vlast) {
        u64 dvalue = value - metric.sample.vlast;
        metric.sample.vlast = value;
        metric.sample.tlast = time;
        metric.sample.n++;
        zd_metric_pub_Insert(metric);// no-op if already in list
        PropagateRollup(metric, time, dvalue, 1);
    }
}

// Push METRIC's TIME,VALUE unconditionally, republishing even when VALUE repeats
// the recorded value.  UpdateMetric skips a repeat, which suits a level or a
// counter.  A producer that snapshots a window once a pass can recompute the same
// value in two windows, and a skipped republish freezes tlast, which a monitor
// reads as a stopped producer.  TouchMetric always advances tlast and publishes.
void lib_ams::TouchMetric(lib_ams::FMetric &metric, algo::UnTime time, u64 value) {
    u64 dvalue = value - metric.sample.vlast;
    metric.sample.vlast = value;
    metric.sample.tlast = time;
    metric.sample.n++;
    zd_metric_pub_Insert(metric);// no-op if already in list
    PropagateRollup(metric, time, dvalue, 1);
}

// Update METRIC with TIME,VALUE and N (absolute value).  Add the metric to the
// publish list if the value or count changed.
void lib_ams::UpdateMetricN(lib_ams::FMetric &metric, algo::UnTime time, u64 value, u64 n) {
    if (value != metric.sample.vlast || n != metric.sample.n) {
        u64 dvalue = value - metric.sample.vlast;
        u64 dn = n - metric.sample.n;
        metric.sample.vlast = value;
        metric.sample.tlast = time;
        metric.sample.n = n;
        zd_metric_pub_Insert(metric);// no-op if already in list
        PropagateRollup(metric, time, dvalue, dn);
    }
}

// Update metric by polling latest value
void lib_ams::UpdateMetric(lib_ams::FMetric &metric) {
    algo::UnTime t = algo::CurrUnTime();
    switch(metric.source) {
    case x2_MetricSource_none:
    case x2_MetricSource_push:
    case x2_MetricSource_status: {
        bh_metric_poll_Remove(metric);
    }break;
    case x2_MetricSource_u32: {
        if (metric.arg2) {
            UpdateMetricN(metric,t,*(u32*)metric.arg,*(u32*)metric.arg2);
        } else {
            UpdateMetric(metric,t,*(u32*)metric.arg);
        }
    }break;
    case x2_MetricSource_u64: {
        if (metric.arg2) {
            UpdateMetricN(metric,t,*(u64*)metric.arg,*(u64*)metric.arg2);
        } else {
            UpdateMetric(metric,t,*(u64*)metric.arg);
        }
    }break;
    case x2_MetricSource_u32fun: {
        // metric.arg is a pointer to a function returning u32
        u32 (*f)();
        (void*&)f = (void*)metric.arg;
        UpdateMetric(metric,t,f());
    }break;
    case x2_MetricSource_i32fun: {
        // metric.arg is a pointer to a function returning i32
        i32 (*f)();
        (void*&)f = (void*)metric.arg;
        UpdateMetric(metric,t,f());
    }break;
    case x2_MetricSource_u64fun: {
        // metric.arg is a pointer to a function returning u64
        u64 (*f)(lib_ams::FMetric &metric);
        (void*&)f = (void*)metric.arg;
        UpdateMetric(metric,t,f(metric));
    }break;
    case x2_MetricSource_u64fd: {
        // Sample a system file containing an ascii u64; metric.arg is an fd.
        int fd=int(metric.arg);
        lseek(fd,0,SEEK_SET);
        char buf[1024];
        int n=read(fd,buf,sizeof(buf));
        u64 ret;
        u64_ReadStrptrMaybe(ret,algo::strptr(buf,i32_Max(n,0)));
        UpdateMetric(metric,t,ret);
    }break;
    case x2_MetricSource_dispatch: {
        // sum count and cycles across every source memory location (rollup)
        u64 n=0;
        u64 value=0;
        ind_beg(lib_ams::metric_src_curs,src,metric) {
            n += *(u64*)src.arg;
            value += *(u64*)src.arg2;
        }ind_end;
        UpdateMetricN(metric, t, value, n);
    }break;
    case x2_MetricSource_step: {
        UpdateMetricN(metric, t, *(u64*)metric.arg2, *(u64*)metric.arg);
    }break;
    case x2_MetricSource_alloc: {
        u64 alloc = *(u64*)metric.arg;
        u64 del = *(u64*)metric.arg2;
        UpdateMetricN(metric, t, alloc-del, alloc);
    } break;
    }
}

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
void lib_ams::zd_metric_pub_Step() {
    bool more = true;
    while (more) {
        lib_ams::FMetric *metric = lib_ams::zd_metric_pub_First();
        lib_ams::FShm *prmon = lib_ams::_db.c_shm_prmon;
        if (!metric) {
            more = false;
        } else if (!lib_ams::_db.enable_metrics || !prmon) {
            zd_metric_pub_RemoveFirst();
        } else if (!metric->def_sent && !lib_ams::DefMetricFitQ(*prmon, metric->metric, metric->label)) {
            zd_metric_pub_RemoveFirst();
        } else if (!metric->def_sent) {
            metric->def_sent = lib_ams::DefMetricMsg_FmtShm(*prmon,metric->id,metric->type,metric->unit,metric->source,metric->boost,metric->metric,metric->label) != NULL;
            more = metric->def_sent;
        } else if (metric->sample.n == 0) {
            zd_metric_pub_RemoveFirst();// announced; nothing to publish until it moves
        } else if (lib_ams::PubMetricMsg_FmtShm(*prmon,metric->id,metric->sample.tlast,metric->sample.vlast,metric->sample.n)) {
            lib_ams::zd_metric_pub_RemoveFirst();
        } else {
            more = false;
        }
    }
}

// Return TRUE when the definition of a metric named NAME with the label tuple LABEL fits in a
// message of SHM, the ring to the monitor.  The publish step drops a definition that does not
// fit, and a gateway that publishes a client's metric (x2gw::UserIn_UGDefMetricMsg) refuses
// one at once, both by this one test.
bool lib_ams::DefMetricFitQ(lib_ams::FShm &shm, algo::strptr name, algo::strptr label) {
    return ssizeof(x2::DefMetricMsg) + ch_N(name) + ch_N(label) <= shm.max_msg_size;
}

// Announce METRIC's retirement and delete its row.  A subscriber learns a metric
// exists only from a DefMetricMsg it already received, so the retirement is sent
// first.  It is formatted through GetAllocQueue, so a full ring queues it on
// zd_outmsg and zd_outshm_Step carries it onto prmon as budget allows.  A metric
// whose definition was never sent has no subscriber to tell.
void lib_ams::UndefMetric(lib_ams::FMetric &metric) {
    if (metric.def_sent && lib_ams::_db.c_shm_prmon) {
        x2::UndefMetricMsg_FmtAlloc(lib_ams::GetAllocQueue(*lib_ams::_db.c_shm_prmon), metric.id);
    }
    lib_ams::metric_Delete(metric);
}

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
void lib_ams::bh_metric_poll_Step() {
    FMetric *metric = bh_metric_poll_First();
    metric->next_poll = GetNextPoll(*metric);
    bh_metric_poll_Reheap(*metric);
    UpdateMetric(*metric);
}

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
void lib_ams::TracefldToMetric(void *tracerec, algo::strptr str) {
    algo::Tuple tuple;
    Tuple_ReadStrptrMaybe(tuple, str);
    u64 *field = (u64*)tracerec;
    tempstr owner(MetricOwner()); // current proc
    algo::strptr ns = Pathcomp(tuple.head.value,".LL"); // lib_x2.trace -> lib_x2
    algo::tempstr myns(Pathcomp(tempstr()<<lib_ams::_db.proc_id, "-LL")); // x2cmt-0-0 -> x2cmt
    for (int i=0; i<attrs_N(tuple); i++) {
        algo::Attr &attr=attrs_qFind(tuple,i);
        algo::Attr *next=attrs_Find(tuple,i+1);
        u64 *arg = field + i;
        u64 *arg2 = NULL;
        x2_MetricTypeEnum type = x2_MetricType_counter;
        x2_MetricSourceEnum source = x2_MetricSource_u64;
        x2_UnitEnum unit = x2_Unit_;
        tempstr suffix;
        tempstr label;
        if (StartsWithQ(attr.name,"dispatch_") && next && EndsWithQ(next->name,"_cycles")) { // DISPATCH
            // dispatch_<Dispatch>_<Msg>: every linked module that dispatches the message sums into
            // the one metric.  The label tuple is x2_dispatch with proc, dispatch and msg.
            suffix << Pathcomp(attr.name,"_LR");
            label << "x2_dispatch" << Keyval("proc", owner) << Keyval("dispatch", Pathcomp(attr.name,"_LR_RL")) << Keyval("msg", Pathcomp(attr.name,"_RR"));
            source = x2_MetricSource_dispatch;
            unit = x2_Unit_clocks;
            arg2 = arg+1;
            i++;// skip next
        } else if (StartsWithQ(attr.name,"step_") && next && EndsWithQ(next->name,"_cycles")) { // STEP
            // step_<name>: the label tuple is x2_step with proc, ns and step; ns scopes the step's
            // field name, since a process links several namespaces.
            suffix << Pathcomp(attr.name,"_LR");
            label << "x2_step" << Keyval("proc", owner) << Keyval("ns", ns) << Keyval("step", suffix);
            source = x2_MetricSource_step;
            unit = x2_Unit_clocks;
            arg2 = arg+1;
            i++;// skip next
        } else if (StartsWithQ(attr.name,"alloc_") && next && StartsWithQ(next->name,"del_")) { // POOL
            // alloc__db_abc -> abc: the label tuple is x2_pool with proc, ns and pool.  The value
            // is the live count and the count is the allocations.
            suffix << Pathcomp(attr.name,"_LR_LR_LR");
            label << "x2_pool" << Keyval("proc", owner) << Keyval("ns", ns) << Keyval("pool", suffix);
            type = x2_MetricType_gauge;
            source = x2_MetricSource_alloc;
            arg2 = arg+1;
            i++;// skip next
        } else if (EndsWithQ(attr.name,"_n_read_byte") && next && EndsWithQ(next->name,"_n_read_msg")) { // FBUF IN
            // <fbuf>_n_read_byte: bytes through a traced read buffer.  The label tuple is x2_fbuf
            // with proc, ns and fbuf.  The unit is bytemsg: bytes with a count of messages.
            suffix << attr.name;
            label << "x2_fbuf" << Keyval("proc", owner) << Keyval("ns", ns) << Keyval("fbuf", Pathcomp(attr.name,"_RL_RL_RL"));
            unit = x2_Unit_bytemsg;
            arg2 = arg+1;
            i++;// skip next
        } else if (EndsWithQ(attr.name,"_n_write_byte") && next && EndsWithQ(next->name,"_n_write_msg")) { // FBUF OUT
            suffix << attr.name;
            label << "x2_fbuf" << Keyval("proc", owner) << Keyval("ns", ns) << Keyval("fbuf", Pathcomp(attr.name,"_RL_RL_RL"));
            unit = x2_Unit_bytemsg;
            arg2 = arg+1;
            i++;// skip next
        } else { // COUNTER
            // A plain trace counter is its own family, x2_<ns>_<field>, with the process as its
            // only label, because the namespace is part of what is counted.
            suffix << attr.name;
            label << "x2_" << ns << "_" << attr.name << Keyval("proc", owner);
        }
        // A dispatch metric belongs to the process: every linked module adds to the one metric
        // <owner>.<Dispatch>_<Msg>.  Every other trace metric keeps the module namespace prefix.
        tempstr name = tempstr() << owner << ".";
        if (source != x2_MetricSource_dispatch && ns != myns) {
            name << ns<<"-";
        }
        name << suffix;
        lib_ams::FMetric *metric = lib_ams::ind_metric_Find(name);
        if (metric && source == x2_MetricSource_dispatch) {
            // additional source location for an already-registered rolled-up metric
            lib_ams::FMetricsrc &src = src_Alloc(*metric);
            src.arg = (u64)arg;
            src.arg2 = (u64)arg2;
        } else if (metric) {
            // duplicate detected
            prerr("lib_ams: metric "<<name<<" already registered when processing tracefld "<<tuple.head.value<<"."<<attr.name);
        } else {
            metric = &CreateMetric(name, type, unit, label);
            SetSource(*metric,source,arg,arg2);
            if (source == x2_MetricSource_dispatch) {
                lib_ams::FMetricsrc &src = src_Alloc(*metric);
                src.arg = (u64)arg;
                src.arg2 = (u64)arg2;
            }
        }
    }
}

// Define one metric of TYPE per field of a record of u64 fields, each named by its field
// and read from it.  REC points at the record, SIZE is its size, and STR is the record
// printed as a tuple, such as `atfunit.Rec  rec_first:0  rec_second:0`, whose
// attributes name the fields in memory order.  The caller's schema makes every field a u64;
// the size check catches a tuple that does not print one attribute per u64 of SIZE, not a
// field of another type that padding hides.  A record that fails the check, or whose tuple
// does not read, defines nothing and is refused by name (lib_ams.record_metric), since its
// fields would read the wrong memory.  Each metric is <owner>.<field>, as MetricDef names it.
void lib_ams::RecordToMetric(void *rec, u32 size, algo::strptr str, x2_MetricTypeEnum type) {
    algo::Tuple tuple;
    bool read = Tuple_ReadStrptrMaybe(tuple, str);
    u64 *field = (u64*)rec;
    if (!read || u32(attrs_N(tuple)) * sizeof(u64) != size) {
        prerr("lib_ams.record_metric" << Keyval("record", tuple.head.value) << Keyval("n_attr", attrs_N(tuple))
              << Keyval("size", size) << Keyval("comment", "a metric record is u64 fields only, each printed as one attribute"));
        algo_lib::_db.exit_code++;
    } else {
        for (int i = 0; i < attrs_N(tuple); i++) {
            lib_ams::SetSource(lib_ams::MetricDef(attrs_qFind(tuple, i).name, type, x2_Unit_), field[i]);
        }
    }
}

// close fd
void lib_ams::arg_Cleanup(lib_ams::FMetric &metric) {
    if (metric.source == x2_MetricSource_u64fd) {
        close(int(metric.arg));
        metric.source = x2_MetricSource_none;
    }
}

// Attach source value ARG, an opaque pointer, of type TYPE, to METRIC.
//   u32, u64: ARG points at the value in memory.  ARG2, if given, points at the
//     counter of updates; otherwise a change of *ARG counts one update.
//   u32fun, i32fun, u64fun: ARG points at a function returning that type.
//   u64fd: ARG is the file descriptor from which an ascii u64 is parsed.
//   dispatch, step: ARG is the counter of updates, ARG2 the CPU clocks spent.
//   alloc: ARG points at the number of allocations, ARG2 at the deletions.
// A file-backed source polls once a second; every other source polls at 100Hz
// before any boost.
algo::SchedTime lib_ams::GetSourcePollDelay(x2::MetricSource source) {
    algo::SchedTime delay = algo::ToSchedTime(0.01);
    if (source == x2_MetricSource_u64fd) {
        delay = algo::ToSchedTime(1.0);
    } else if (source == x2_MetricSource_none || source == x2_MetricSource_push || source == x2_MetricSource_status) {
        delay = algo::SchedTime(0);
    }
    return delay;
}

// Polling is enabled if the value requires it.
void lib_ams::SetSource(lib_ams::FMetric &metric, x2::MetricSource type, void *arg, void *arg2 DFLTVAL(NULL)) {
    arg_Cleanup(metric);// close old fd
    metric.poll_delay = GetSourcePollDelay(type);
    metric.boost_delay = algo::SchedTime(0);
    metric.boost_expire = algo::SchedTime(0);
    if (type == x2_MetricSource_step || type == x2_MetricSource_dispatch) {
        // Per-step and dispatch timings are sampled in CPU clocks; the display path
        // converts clocks to ns (x2_Unit_nsec means the value is already ns).
        metric.unit = x2_Unit_clocks;
    }
    if (metric.poll_delay.value == 0) {
        bh_metric_poll_Remove(metric);
    } else {
        metric.next_poll = algo_lib::_db.clock;
        bh_metric_poll_Reheap(metric);
    }
    metric.source = type;
    metric.arg = (u64)arg;
    metric.arg2 = (u64)arg2;
}

// Set the poll delay of METRIC to DELAY seconds.  A zero or negative DELAY
// disables polling; UpdateMetric still runs to calculate the rate.
void lib_ams::SetPollDelay(lib_ams::FMetric &metric, double delay) {
    metric.poll_delay = algo::ToSchedTime(delay);
    if (delay <= 0) {
        bh_metric_poll_Remove(metric);
    } else {
        metric.next_poll = algo_lib::_db.clock;
        bh_metric_poll_Reheap(metric);
    }
}

// Return the interval of METRIC's next poll: its boosted delay while a boost
// stands on it, otherwise its base poll_delay.
algo::SchedTime lib_ams::GetPollDelay(lib_ams::FMetric &metric) {
    algo::SchedTime delay = metric.poll_delay;
    if (metric.boost_expire.value > algo_lib::_db.clock.value) {
        delay = metric.boost_delay;
    }
    return delay;
}

// Return the time METRIC is next due: one poll interval after the current clock,
// rounded down onto this process's poll grid and kept after the current clock.
// Without the grid a late poll would push its deadline later by the same amount,
// the deadlines of about 130 sniffer metrics would spread across the 10ms period,
// and the loop would wake once per metric.  The grid's points are the fastest
// interval any polled source is sampled at, and every interval is a whole number
// of points.  The grid starts at the process's own origin (InitMetric).
algo::SchedTime lib_ams::GetNextPoll(lib_ams::FMetric &metric) {
    u64 now = algo_lib::_db.clock.value;
    u64 due = now + GetPollDelay(metric).value;
    u64 tick = GetSourcePollDelay(x2_MetricSource_u64).value;
    u64 origin = lib_ams::_db.poll_origin.value;
    if (due > origin) {
        u64 grid = origin + (due - origin) / tick * tick;
        due = grid > now ? grid : grid + tick;
    }
    return algo::SchedTime(due);
}

// Ask that METRIC be sampled MULT times its base rate for SEC seconds, then fall
// back to base on its own.  A reader knows only how much faster it wants a metric,
// so the multiplier travels the whole path from the keypress to this call, and
// dividing poll_delay by it honors it.  A MULT of 1 or less asks for the base rate
// or slower, which lapsing the boost already gives, and still lapses a standing
// boost.  Three cases refuse the boost:
//   - a metric this process pushes has poll_delay zero and nothing to give;
//   - a metric the catalog marks not boostable (x2db.metric_name boost:N, copied
//     onto the row at creation), because faster sampling costs real CPU or I/O or
//     rereads a value that cannot change faster;
//   - a metric already at its source's own cadence: the result is clamped to it.
// A metric its producer pushes at a declared interval (SetPushDelay) is boosted
// against that interval, unclamped and unscheduled; the producer reads boost_delay
// and boost_expire to decide how often to push.
void lib_ams::BoostMetric(lib_ams::FMetric &metric, u32 mult, double sec) {
    bool polled = metric.poll_delay.value != 0;
    algo::SchedTime base = polled ? metric.poll_delay : metric.push_delay;
    if (base.value != 0 && (metric.boost || mult <= 1)) {
        if (mult <= 1) {
            metric.boost_expire = algo::SchedTime(0);
        } else {
            algo::SchedTime floor = GetSourcePollDelay(metric.source);
            u64 want = base.value / mult;
            f64 sec_capped = sec < 10.0 ? sec : 10.0;// a boost never outlives a lapsed renewal by more than this
            metric.boost_delay = algo::SchedTime(u64_Max(floor.value, want));
            metric.boost_expire = algo::CurrSchedTime() + algo::ToSchedTime(sec_capped);
        }
        if (polled) {
            metric.next_poll = algo_lib::_db.clock;
            bh_metric_poll_Reheap(metric);
        }
    }
}

// Declare that the producer pushes METRIC once every DELAY seconds, the interval a
// boost on METRIC divides, and mark its source push.  A metric pushed once per
// measurement window, such as a sniffer's latency gauge, has no poll interval, so
// a reader's boost would be refused without a declared one.  Such a producer
// pushes nothing for a window that measured nothing, so with the push source
// silence means no reading; with any other source silence means no change.
void lib_ams::SetPushDelay(lib_ams::FMetric &metric, double delay) {
    SetSource(metric, x2_MetricSource_push, NULL);
    metric.push_delay = algo::ToSchedTime(delay);
}

void lib_ams::SetSourceFile(lib_ams::FMetric &metric, algo::strptr arg) {
    algo::Fildes fildes=OpenRead(Zeroterm(tempstr()<<arg),algo::FileFlags());
    SetSource(metric
              ,ValidQ(fildes) ? x2_MetricSource_u64fd : x2_MetricSource_none
              ,(void*)(u64)fildes.value);
}

void lib_ams::SetSource(lib_ams::FMetric &metric, u32 &arg) {
    SetSource(metric,x2_MetricSource_u32, &arg);
}

void lib_ams::SetSource(lib_ams::FMetric &metric, u64 &arg) {
    SetSource(metric, x2_MetricSource_u64, &arg);
}

void lib_ams::SetSource(lib_ams::FMetric &metric, u32 (*arg)()) {
    SetSource(metric, x2_MetricSource_u32fun, (void*)arg);
}

void lib_ams::SetSource(lib_ams::FMetric &metric, i32 (*arg)()) {
    SetSource(metric, x2_MetricSource_i32fun, (void*)arg);
}

void lib_ams::SetSource(lib_ams::FMetric &metric, u64 (*arg)(lib_ams::FMetric &metric)) {
    SetSource(metric, x2_MetricSource_u64fun, (void*)arg);
}

void lib_ams::RemoveSource(lib_ams::FMetric &metric) {
    SetSource(metric, x2_MetricSource_none, NULL);
}

// Open this process's prmon ring for writing metric samples, if one exists;
// idempotent.  The node's supervisor makes the ring for a module and x2sup for a
// userproc, so a missing segment means the node has no monitor, and opening one
// here would make a ring nobody drains.  GetOrCreate+ShmOpen maps the existing
// ring on a server and on a client.  A process with no file prefix runs its
// segments in private memory and keeps making its own.  The substrate's
// amc-generated tracflds register as metrics elsewhere; each layer above enrolls
// its own trace through TracefldToMetric.
static void MetricOpenRing() {
    ams::GrpId grp_id(lib_ams::_db.proc_id, ams_Grptype_prmon, 0);
    bool exists = lib_ams::_db.file_prefix == "" || lib_ams::ShmExistsQ(grp_id);
    if (!lib_ams::_db.c_shm_prmon && exists) {
        lib_ams::FShm *prmon = lib_ams::ind_shm_GetOrCreate(grp_id);
        ams::ShmFlags wflags;
        write_Set(wflags, true);
        signaled_Set(wflags, lib_ams::_db.signaled);
        bool mapped = false;
        if (prmon) {
            mapped = lib_ams::ShmOpen(*prmon, wflags);
        }
        if (mapped) {
            lib_ams::_db.c_shm_prmon = prmon;
        }
    }
}

// Open the prmon ring if it exists and is not open yet, and enroll the substrate
// traces (algo_lib, lib_ams) as metrics the first time.  Opt-in, since it starts
// 100Hz polling and a short-lived process that relies on natural exit must not
// call it.  Long-running modules call this from lib_x2::Init; userprocs go
// through MetricStdEnable/MetricDef, which call it on every definition.  A flag
// guards the enrollment, since a node with no monitor never gets a ring and a
// second enrollment would double a dispatch metric's count.  The first call starts
// this process's poll grid at the current time (GetNextPoll).
void lib_ams::InitMetric() {
    MetricOpenRing();
    if (!lib_ams::_db.metric_init) {
        lib_ams::_db.metric_init = true;
        lib_ams::_db.poll_origin = algo::CurrSchedTime();
        lib_ams::TracefldToMetric(&algo_lib::_db.trace, tempstr()<<algo_lib::_db.trace);
        lib_ams::TracefldToMetric(&lib_ams::_db.trace, tempstr()<<lib_ams::_db.trace);
        // The clock that step and dispatch cycles count in, polled once a second so a reader
        // turns cycles into time.  Its tuple is x2_proc_cpu_hz with proc.
        tempstr owner(MetricOwner());
        lib_ams::FMetric &hz = CreateMetric(tempstr() << owner << ".cpu_hz", x2_MetricType_gauge, x2_Unit_hz, tempstr() << "x2_proc_cpu_hz" << Keyval("proc", owner));
        SetSource(hz, algo_lib::_db.cpu_hz);
        SetPollDelay(hz, 1.0);
    }
}

// -----------------------------------------------------------------------------

// Turn metric publication on or off for this process, as ENABLE says.  A metric
// created or sampled while publication was off left the queue unsent, and one
// whose value never moves again, such as the polled clock rate or a level pushed
// once at startup, would never be announced.  So turning publication on queues
// every metric, and the first publication carries the table as it stands.
void lib_ams::MetricSetEnable(bool enable) {
    bool was = lib_ams::_db.enable_metrics;
    lib_ams::_db.enable_metrics = enable;
    if (enable && !was) {
        ind_beg(lib_ams::_db_ind_metric_curs, metric, lib_ams::_db) {
            zd_metric_pub_Insert(metric);
        }ind_end;
    }
}

// Open the prmon ring (if not already) and turn on metric publication for this
// process.  A client/userproc applies no /sys/cmd, so it opts in here.
void lib_ams::MetricEnable() {
    lib_ams::InitMetric();
    MetricSetEnable(true);
}

// Surface the amc-generated trace counters described by (TRACEREC,STR) as
// metrics, and enable publication.  Opt-in: nothing registers until called.
void lib_ams::MetricStdEnable(void *tracerec, algo::strptr str) {
    MetricEnable();
    TracefldToMetric(tracerec, str);
}

// Return the identity this process's metrics are stored under: the nickname (a
// userproc's name, handed down in the `-proc:` spec) when one is set, the proc id
// otherwise.  A userproc's metrics are then queryable by its creator's name
// (`metric meng.%`).
tempstr lib_ams::MetricOwner() {
    tempstr ret;
    if (ch_N(lib_ams::_db.nickname)) {
        ret << lib_ams::_db.nickname;
    } else {
        ret << lib_ams::_db.proc_id;
    }
    return ret;
}

// Define a custom metric NAME of TYPE measured in UNIT, enable publication, and
// return the metric.  The stored key is <owner>.NAME (MetricOwner), as for every
// other metric, so the `metric` command finds it.  Refresh with
// MetricSet/MetricInc, or bind a source with SetSource.  LABEL is the metric's
// label tuple, printed: its head is the Prometheus family and each attribute a
// label; empty leaves the metric off the page.  BOOST marks the metric boostable,
// meaning faster sampling is worth its cost.  A userproc has no metric-name
// catalog, so its author states it here; the mark travels once, in the definition.
lib_ams::FMetric &lib_ams::MetricDef(strptr name, x2_MetricTypeEnum type, x2_UnitEnum unit, bool boost DFLTVAL(false), strptr label DFLTVAL("")) {
    MetricEnable();
    lib_ams::FMetric &metric = CreateMetric(tempstr() << MetricOwner() << "." << name, type, unit, label);
    metric.boost = boost;
    return metric;
}

// Apply the boost MSG carries to every metric it names that this process owns.  A
// boost addressed to another process is ignored.  An id that names no metric
// here, as one that already retired, counts in n_boost_unknown, since the request
// came off a lossy control lane.
void lib_ams::ApplyBoostMsg(x2::BoostMetricMsg &msg) {
    if (msg.target_proc == lib_ams::_db.proc_id) {
        algo::aryptr<x2::MetricId> ids = metric_id_Getary(msg);
        for (int i = 0; i < ids.n_elems; i++) {
            lib_ams::FMetric *metric = lib_ams::ind_metric_id_Find(ids.elems[i]);
            if (metric) {
                lib_ams::BoostMetric(*metric, msg.mult, msg.boostsec);
            } else {
                lib_ams::_db.trace.n_boost_unknown++;
            }
        }
    }
}

// Set METRIC's current value (published on the next pub step).
void lib_ams::MetricSet(lib_ams::FMetric &metric, u64 value) {
    UpdateMetric(metric, algo::CurrUnTime(), value);
}

// Add DELTA to METRIC's current value.
void lib_ams::MetricInc(lib_ams::FMetric &metric, u64 delta DFLTVAL(1)) {
    UpdateMetric(metric, algo::CurrUnTime(), metric.sample.vlast + delta);
}
