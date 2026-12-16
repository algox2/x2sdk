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
// Target: x2bench (exe) -- X2 pub/sub benchmark tool
// Exceptions: yes
// Source: cpp/x2bench/main.cpp
//

#include "include/algo.h"
#include "include/x2bench.h"
#include "include/gen/atfdb_gen.h"
#include "include/lib_exec.h"
#include "include/lib_ams.h"
#include "include/lib_netio.h"
#include "include/lib_x2cli.h"

#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <stdlib.h>

// Return the first seq of the range CHILD reads from source STREAM in batch
// BATCH_NO, and set NREAD to its length.  A source stream, which no stage writes,
// holds only its backlog: base_eof messages from seq 0, read at CHILD's quota of
// rquota a batch.  The range is the quota until the backlog runs short, then the
// remainder, then nothing.
static u64 GetSourceRange(x2bench::FChild &child, x2bench::FStream &stream, u32 batch_no, u64 &nread) {
    vrfy(stream.eof_known, tempstr()<<"x2bench: no backlog eof for source stream "<<stream.name
         <<" (no reader reported its open eof on ready)");
    u64 ret = u64_Min(stream.base_eof, u64(batch_no) * child.rquota);
    nread = u64_Min(child.rquota, stream.base_eof - ret);
    return ret;
}

// -----------------------------------------------------------------------------
// Begin batch BATCH_NO on CHILD, a participant, at START, the instant every
// participant begins the batch on its own clock.  The directive names every count
// the worker moves: wmsgs for each write stream, rmsgs for each stream it
// follows, and the exact range of every other read.  A batch-offset reader reads
// from each stream the range published OFFSET batches earlier, from the stream's
// base eof (reported on ready) and per-batch write quota (accumulated at
// assignment); a batch outside the write window clamps to an empty range.  A
// reader of a source stream reads its backlog (GetSourceRange).  A producer past
// the last write batch writes nothing.  The same counts set want_pub and
// want_sub, which CheckCount checks the worker's report against.
static void EmitBegin(x2bench::FChild &child, u32 batch_no, algo::UnTime start) {
    child.reported = false;
    child.status_time = start;  // the silence clock starts at the begin (BatchWatchStep)
    child.status_line = "";
    u32 nbatch = x2bench::_db.cur_benchtest && x2bench::_db.cur_benchtest->nbatch > 0
        ? x2bench::_db.cur_benchtest->nbatch : 1;
    x2bench::FStage *stage = child.p_stage;
    bool drain = stage && stage->p_out && !stage->p_in && batch_no >= nbatch;
    u64 wmsgs = drain ? 0 : child.wquota;
    child.want_pub = u64(x2bench::c_stream_N(child)) * wmsgs;
    child.want_sub = 0;
    tempstr head;
    head << "begin" << Keyval("wname", child.wname) << Keyval("batch", batch_no) << Keyval("start", start.value);
    algo::cstring line;
    line << head << Keyval("wmsgs", wmsgs) << Keyval("rmsgs", child.rquota);
    i64 wb = i64(batch_no) - i64(stage ? stage->offset : 0);
    u64 lo = u64(i64_Max(0, i64_Min(wb,     i64(nbatch))));
    u64 hi = u64(i64_Max(0, i64_Min(wb + 1, i64(nbatch))));
    ind_beg(x2bench::child_c_istream_curs, stream, child) {
        bool offset = stage && stage->offset > 0;
        bool source = !offset && stream.writer == "" && !x2bench::FacadeNetprotoQ();
        u64 beg = 0;
        u64 nread = child.rquota;
        if (offset) {
            vrfy(stream.eof_known,
                 tempstr()<<"x2bench: no base eof for stream "<<stream.name
                 <<" (no worker reported its open eof on ready)");
            beg   = stream.base_eof + lo * stream.batch_write;
            nread = (hi - lo) * stream.batch_write;
        } else if (source) {
            beg = GetSourceRange(child, stream, batch_no, nread);
        }
        if (offset || source) {
            x2bench::BusLineAdd(line, head, tempstr() << Keyval("istream", stream.name)
                                << Keyval("beg", beg) << Keyval("end", beg + nread));
        }
        child.want_sub += nread;
    }ind_end;
    if (stage && stage->p_in && stage->p_out) {
        child.want_pub = child.want_sub;
    }
    x2bench::BusPublishLine(line);
}

// -----------------------------------------------------------------------------
// Begin batch BATCH_NO across every participant (every worker assigned to a
// stage this test), at one instant a tenth of a second from now.  The begin
// reaches workers at different moments, and a late copy would count that spread
// as batch time, so each worker holds the start instant and the window opens on
// every worker together.  The margin covers the bus delivery and lies outside the
// window.  A worker that receives the begin after the instant starts at once.
void x2bench::PublishBatch(u32 batch_no) {
    x2bench::_db.batch_no = batch_no;
    x2bench::_db.batch_stall_line = "";  // this batch's own stall comparison
    x2bench::_db.batch_stall_n = 0;
    x2bench::_db.batch_stall_time = algo::CurrUnTime();
    algo::UnTime start = algo::CurrUnTime() + algo::UnDiffSecs(0.1);
    ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
        if (child.p_stage) {
            EmitBegin(child, batch_no, start);
        }
    }ind_end;
}

// TRUE once every joined worker has reconciled its streams for the current test
// and reported ready.  Timing starts then, so a late opener's open latency and a
// spare's close traffic stay out of the measurement.
static bool AllJoinedReadyQ() {
    bool ret = !x2bench::zd_child_joined_EmptyQ();
    ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
        if (!child.ready) {
            ret = false;
        }
    }ind_end;
    return ret;
}

// Ready-barrier deadline.  A worker that dies during reconcile never reports
// ready, and the deadline turns the orchestrator's wait into an immediate failure
// naming the workers still missing.
static void ReadyTimeout() {
    if (x2bench::_db.batch_pending) {
        tempstr missing;
        algo::ListSep ls(",");
        ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
            if (!child.ready) {
                missing << ls << child.wname;
            }
        }ind_end;
        vrfy(0, tempstr() << "x2bench: workers failed to reconcile before deadline"
             << Keyval("missing", missing));
    }
}

// Arm the ready-barrier deadline: ReadyTimeout fires 120s from now unless every
// joined worker reports ready first (MaybeStartBatch disarms it).  The barrier
// covers a plain reconcile (seconds) and a pool respawn on a cluster still
// settling from its restart (tens of seconds; a 30s deadline lost 6 of 8 shm
// workers).  120s covers both and names a hang at a tenth of the citest budget.
void x2bench::ArmReadyDeadline() {
    hook_Set0(x2bench::_db.ready_timeout, ReadyTimeout);
    algo_lib::ThScheduleIn(x2bench::_db.ready_timeout, algo::ToSchedTime(120.0));
}

// TRUE while a batch is open: batch 0 has been published (the ready barrier is
// down) and the test has not finished (NextTest sets the batch number to its
// sentinel).
static bool BatchOpenQ() {
    return !x2bench::_db.batch_pending && x2bench::_db.batch_no != u32(-1);
}

// Report-barrier watchdog (th_batch_watch, armed for the run, fires every 15s).
// The batch barrier (BatchDoneQ) has no deadline, because a batch's duration scales
// with its workload, so the watchdog ends the wait on a gone worker two ways.
// First, the process: each pass reaps every local TCP worker (ProcReapQ) and marks
// it dead (MarkChildDead); a uproc worker's death arrives from the platform
// (OrchestratorOnProcState).  Second, the status cadence, for a death nobody
// reports: a participant silent for three minutes since its begin (EmitBegin) or
// last status line fails the run.  Status lines ride cmd_stream and stall over a
// minute on a loaded env, which a 60s bound reads as twelve deaths.
// The watchdog also records a batch that stopped moving while every worker lives:
// two snapshots of every unreported participant's latest status, a minute apart,
// that are identical.  The record prints each worker's counts and both ring positions.
// Five records in a row (five minutes with no worker moving) fail the run, so a batch
// that a worker still reports on but never finishes ends with an error instead of
// waiting out the caller's timeout.
// Both checks hold only while a batch is open (BatchOpenQ), because between tests
// the reconcile can take two minutes.
static void BatchWatchStep() {
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        if (child.proc.pid > 0 && algo_lib::ProcReapQ(child.proc)) {
            bool signaled = WIFSIGNALED(child.proc.status);
            x2bench::MarkChildDead(child, signaled ? "signal" : "exit", algo::DescribeWaitStatus(child.proc.status));
        }
    }ind_end;
    algo::UnTime now = algo::CurrUnTime();
    tempstr missing;
    algo::ListSep ls(",");
    tempstr snapshot;
    ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
        if (BatchOpenQ() && child.p_stage && !child.reported) {
            algo::strptr last = ch_N(child.status_line) > 0
                ? algo::strptr(child.status_line) : algo::strptr("no status this batch");
            snapshot << Keyval(child.wname, last);
            if (algo::ToSecs(now - child.status_time) > 180.0) {
                missing << ls << child.wname;
            }
        }
    }ind_end;
    bool due = algo::ToSecs(now - x2bench::_db.batch_stall_time) >= 60.0;
    bool stalled = due && ch_N(snapshot) > 0 && snapshot == x2bench::_db.batch_stall_line;
    if (stalled) {
        // the snapshot's first Keyval opens an empty string and carries no separator, so
        // supply one here
        prlog("x2bench.batch_stall"<<Keyval("batch", x2bench::_db.batch_no)<<"  "<<snapshot);
        // the first stall of a batch prints the held gateway conns, which the stuck run's teardown
        // would otherwise take with it
        if (x2bench::_db.batch_stall_n == 0) {
            x2bench::StallConnDump();
        }
    }
    if (due) {
        x2bench::_db.batch_stall_n = stalled ? x2bench::_db.batch_stall_n + 1 : 0;
        x2bench::_db.batch_stall_line = snapshot;
        x2bench::_db.batch_stall_time = now;
    }
    vrfy(ch_N(missing) == 0, tempstr() << "x2bench: worker status went silent mid-batch"
         << Keyval("missing", missing));
    vrfy(x2bench::_db.batch_stall_n < 5, tempstr() << "x2bench.batch_stuck  batch:" << x2bench::_db.batch_no
         << "  comment:'no worker of the open batch moved for five minutes'  " << snapshot);
}

// Release the per-test ready barrier: once every worker has reported ready,
// publish batch 0 (timing starts here, excluding the reconcile/open latency).
void x2bench::MaybeStartBatch() {
    if (x2bench::_db.batch_pending && AllJoinedReadyQ()) {
        x2bench::_db.batch_pending = false;
        bh_timehook_Remove(x2bench::_db.ready_timeout);
        x2bench::PublishBatch(0);
    }
}

// -----------------------------------------------------------------------------
// Carry REASON into ACC, which holds the reject reason a batch, or a whole run,
// is remembered by.  Success means no reject has been seen yet, so only it is
// replaced.  The first reject is kept, because a closed partition refuses every
// later publish and a session without write rights is refused while it holds the
// path open, so the last reason says only that the worker kept publishing.
void x2bench::FoldReason(x2::Reason &acc, x2::Reason reason) {
    if (acc.value == x2_Reason_Success) {
        acc = reason;
    }
}

// -----------------------------------------------------------------------------
// Return how unequally the workers of one role finished a batch: 1 less SHORTEST
// over LONGEST, the least and greatest batch time among them.  0 says every
// worker finished together, and a figure near 1 says some finished almost at
// once while another took the whole batch.  No worker of the role gives 0.
static double SkewGet(double shortest, double longest) {
    return longest > 0 && shortest <= longest ? 1 - shortest / longest : 0;
}

// -----------------------------------------------------------------------------
// End-of-batch trigger.  Sum what every participant wrote and read this batch,
// emit the batch report, and either advance to the next batch or initiate
// shutdown.
static void EndBatch() {
    // Elapsed comes from the workers' own clocks (txt/x2/timestamps.md): the span from
    // the first begin to the last finish.  PUB counts writes once per record; SUB counts received wire bytes per delivery.
    u64 pub_bytes = 0, pub_msgs = 0, sub_bytes = 0, sub_msgs = 0, want_sub = 0;
    double pub_short = 1e30, pub_long = 0, sub_short = 1e30, sub_long = 0;
    // Sum each writer's share of batch time that the platform parked it, per cause
    // (pubcredit, full out buffer), and take the spread; a fair platform holds every
    // writer back by the same share.
    double credit_sum = 0, out_sum = 0, wait_lo = 1e30, wait_hi = 0;
    double lat_p50 = 0, lat_p99 = 0, lat_p999 = 0, lat_max = 0;
    u64 lat_nmsg = 0;
    u64 lat_nneg = 0;
    u32 nwriter = 0;
    u32 cur_reject = 0;
    u64 cur_ack = 0;
    x2::Reason cur_reason;
    algo::UnTime beg, end;
    beg.value = INT64_MAX;
    // Only this batch's reports count: a refused batch ends before every participant
    // has reported, and a worker that has not still holds its previous report.
    ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
        if (child.p_stage && child.reported) {
            pub_bytes  += child.batch_rep.pub_bytes;
            pub_msgs   += child.batch_rep.pub_msgs;
            sub_bytes  += child.batch_rep.sub_bytes;
            sub_msgs   += child.batch_rep.sub_msgs;
            want_sub   += child.want_sub;
            cur_reject += child.batch_rep.n_reject;
            cur_ack    += child.batch_rep.n_ack;
            x2bench::FoldReason(cur_reason, child.batch_rep.reason);
            beg.value = u64_Min(beg.value, child.batch_rep.tbeg.value);
            end.value = u64_Max(end.value, child.batch_rep.time.value);
            algo::UnTime tbeg = child.batch_rep.tbeg;
            algo::UnTime tend = child.batch_rep.time;
            double took = tend.value > tbeg.value ? ToSecs(tend - tbeg) : 0;
            if (child.batch_rep.pub_msgs > 0) {
                pub_short = double_Min(took, pub_short);
                pub_long = double_Max(took, pub_long);
                double credit = took > 0 ? child.batch_rep.wait_credit / took : 0;
                double out = took > 0 ? child.batch_rep.wait_out / took : 0;
                credit_sum += credit;
                out_sum += out;
                wait_lo = double_Min(credit + out, wait_lo);
                wait_hi = double_Max(credit + out, wait_hi);
                nwriter++;
            }
            if (child.batch_rep.sub_msgs > 0) {
                sub_short = double_Min(took, sub_short);
                sub_long = double_Max(took, sub_long);
            }
            // Quantiles from several readers do not merge, so the batch takes the worst
            // reader's: a latency figure is a ceiling, and the slowest reader would breach it.
            if (child.batch_rep.lat_nmsg > 0) {
                lat_p50   = double_Max(child.batch_rep.lat_p50_usec, lat_p50);
                lat_p99   = double_Max(child.batch_rep.lat_p99_usec, lat_p99);
                lat_p999  = double_Max(child.batch_rep.lat_p999_usec, lat_p999);
                lat_max   = double_Max(child.batch_rep.lat_max_usec, lat_max);
            }
            lat_nmsg += child.batch_rep.lat_nmsg;
            lat_nneg += child.batch_rep.lat_nneg;
        }
    }ind_end;
    // A batch-offset flow spends its first OFFSET batches building a backlog while no
    // reader has a range.  The flag marks such a batch as a ramp.
    bool readers = x2bench::_db.cur_benchtest && x2bench::_db.cur_benchtest->nsub > 0;
    report::x2bench_batch &batch_report = x2bench::_db.batch_report;
    batch_report.batch       = x2bench::_db.batch_no;
    batch_report.ramp        = readers && want_sub == 0;
    batch_report.dur_sec     = end.value > beg.value ? ToSecs(end - beg) : 0;
    batch_report.pub_mb_sec  = batch_report.dur_sec > 0 ? pub_bytes / 1e6 / batch_report.dur_sec : 0;
    batch_report.pub_msg_sec = batch_report.dur_sec > 0 ? u64(pub_msgs / batch_report.dur_sec) : 0;
    batch_report.sub_mb_sec  = batch_report.dur_sec > 0 ? sub_bytes / 1e6 / batch_report.dur_sec : 0;
    batch_report.sub_msg_sec = batch_report.dur_sec > 0 ? u64(sub_msgs / batch_report.dur_sec) : 0;
    batch_report.n_reject   = cur_reject;
    batch_report.pub_skew   = SkewGet(pub_short, pub_long);
    batch_report.sub_skew   = SkewGet(sub_short, sub_long);
    batch_report.pub_wait_credit = nwriter > 0 ? credit_sum / nwriter : 0;
    batch_report.pub_wait_out    = nwriter > 0 ? out_sum / nwriter : 0;
    batch_report.pub_wait_spread = nwriter > 0 ? wait_hi - wait_lo : 0;
    batch_report.lat_nmsg        = lat_nmsg;
    batch_report.lat_p50_usec    = lat_p50;
    batch_report.lat_p99_usec    = lat_p99;
    batch_report.lat_p999_usec   = lat_p999;
    batch_report.lat_max_usec    = lat_max;
    batch_report.lat_nneg        = lat_nneg;
    // The batch line is a progress reading with rates; totals print once in the run's
    // report.  It goes to the terminal and every cmd_stream observer; -nbatch sets it.
    tempstr line;
    line << x2bench::_db.cmdline.wname << " " << batch_report;
    prlog(line);
    x2bench::BusPublishLine(line);
    // a batch that saw rejects names the first reason on a line of its own; a clean
    // batch says nothing
    if (cur_reject > 0) {
        prlog("x2bench.reject"<<Keyval("batch", x2bench::_db.batch_no)<<Keyval("n_reject", cur_reject)<<Keyval("reason", cur_reason));
    }

    // Sum this batch into the test's run total.  Each side's rate is its total over the
    // seconds of batches in which that side moved anything, since an offset flow writes
    // first and reads last.
    if (x2bench::FBenchtest *test = x2bench::_db.cur_benchtest) {
        test->run.dur_sec   += batch_report.dur_sec;
        test->run.pub_bytes += pub_bytes;
        test->run.pub_msgs  += pub_msgs;
        test->run.pub_sec   += pub_msgs > 0 ? batch_report.dur_sec : 0;
        test->run.sub_bytes += sub_bytes;
        test->run.sub_msgs  += sub_msgs;
        test->run.sub_sec   += sub_msgs > 0 ? batch_report.dur_sec : 0;
        test->run.n_reject  += cur_reject;
        test->run.n_ack     += cur_ack;
        test->run.pub_skew  = double_Max(batch_report.pub_skew, test->run.pub_skew);
        test->run.sub_skew  = double_Max(batch_report.sub_skew, test->run.sub_skew);
        test->run.pub_wait_spread = double_Max(batch_report.pub_wait_spread, test->run.pub_wait_spread);
        test->run.lat_p50_usec  = double_Max(batch_report.lat_p50_usec, test->run.lat_p50_usec);
        test->run.lat_p99_usec  = double_Max(batch_report.lat_p99_usec, test->run.lat_p99_usec);
        test->run.lat_p999_usec = double_Max(batch_report.lat_p999_usec, test->run.lat_p999_usec);
        test->run.lat_max_usec  = double_Max(batch_report.lat_max_usec, test->run.lat_max_usec);
        test->run.lat_nmsg     += lat_nmsg;
        test->run.lat_nneg     += lat_nneg;
    }

    // The batch count is the benchtest's nbatch plus the flow's largest reader batch
    // offset, the drain batches that consume the last published range.
    u32 pack = x2bench::_db.cur_benchtest && x2bench::_db.cur_benchtest->nbatch > 0
        ? x2bench::_db.cur_benchtest->nbatch : 1;
    pack += x2bench::_db.max_offset;
    // A refused batch finishes the test at once, and FinishTest ends the run on
    // the refusal.
    if (cur_reject == 0 && x2bench::_db.batch_no + 1 < pack) {
        x2bench::PublishBatch(x2bench::_db.batch_no + 1);
    } else {
        // Last batch of this test, or a refused one: finalize it and advance to
        // the next (or, when the queue empties, quit the pool and exit).
        x2bench::FinishTest();
    }
}

// Map "child-N" → child by wname.  Linear search since N is small.
static x2bench::FChild* FindChild(algo::strptr wname) {
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        if (child.wname == wname) {
            return &child;
        }
    }ind_end;
    return NULL;
}

// Map a userproc name → child.  Linear search since N is small.
static x2bench::FChild* FindChildByUproc(algo::strptr uproc) {
    x2bench::FChild *ret = NULL;
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        if (child.uproc == uproc) {
            ret = &child;
        }
    }ind_end;
    return ret;
}

// TRUE once every intended worker has either joined or been reported dead.  Both
// are per-worker facts (zd_child_joined, child.dead), read off the roster so the
// barrier can name the missing worker.
static bool PoolAccountedQ() {
    bool ret = true;
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        if (!x2bench::zd_child_joined_InLlistQ(child) && !child.dead) {
            ret = false;
        }
    }ind_end;
    return ret;
}

// Record that CHILD, a worker of this run, is gone, and settle whichever barrier
// waits on it.  BY names what took it away (exit, signal, hbtimeout) and REASON
// says why.  The call prints x2bench.worker_dead.  The platform reports a uproc
// worker offline (OrchestratorOnProcState) and the watchdog reaps a TCP worker
// (BatchWatchStep); both reach here.  While the pool forms, a dead worker never
// joins, so once every intended worker has joined or died the hello barrier is
// released.  In a ready pool every barrier waits on every joined worker, so the
// death of one ends the run, naming it; otherwise the run would wait for its next
// report forever.  A departure the orchestrator asked for (child.quit) never
// reaches here.
void x2bench::MarkChildDead(x2bench::FChild &child, algo::strptr by, algo::strptr reason) {
    child.dead = true;
    prlog("x2bench.worker_dead"<<Keyval("wname", child.wname)
          <<Keyval("uproc", child.uproc)
          <<Keyval("by", by)
          <<Keyval("reason", reason));
    if (x2bench::_db.pool_state == x2bench_Poolstate_forming && PoolAccountedQ()) {
        bh_timehook_Remove(x2bench::_db.hello_timeout);
        x2bench::ReleasePool();
    }
    bool needed = x2bench::_db.pool_state == x2bench_Poolstate_ready && x2bench::zd_child_joined_InLlistQ(child);
    vrfy(!needed, tempstr() << "x2bench: a worker of the run died, and every barrier waits on it"
         << Keyval("wname", child.wname) << Keyval("uproc", child.uproc)
         << Keyval("by", by) << Keyval("reason", reason));
}

// One of the pool's uprocs changed service state, as the platform reported it on
// cmd_stream.
// An unexpected death is acted on.  A worker whose exec fails (a missing binary,
// so bash exits 127) never says hello, and this record names the cause where the
// hello deadline would show only a short count.  It also settles the barrier,
// since a dead worker never joins.
// A departure the orchestrator asked for (child.quit, set by the teardown) is not
// news: the platform reports a commanded stop as it reports a crash.  It is the
// teardown's barrier instead, since the last stopped worker's departure is what
// the next pool's spawn waits for.
// A report is matched to the incarnation it names, because a pool's names outlive
// its workers.  A teardown whose deadline expires with one departure unreported
// leaves a late report that, read by name, says the fresh worker of that name is
// dead.  The proc key tells them apart, since the predecessor's slot is still in
// its release quarantine when the successor is created, so a report naming an
// incarnation this child never had is a predecessor's.
void x2bench::OrchestratorOnProcState(x2::ProcStateMsg &msg) {
    algo::strptr uproc = msg.nickname;
    algo::strptr proc = proc_Getary(msg);
    x2bench::FChild *child = ch_N(uproc) ? FindChildByUproc(uproc) : NULL;
    bool offline = msg.state == x2_Procstate_value_offline;
    if (!child) {
        verblog("x2bench.notify_unknown"<<Keyval("nickname", uproc)<<Keyval("state", msg.state));
    } else if (!offline) {
        // the incarnation this child answers for from here on
        child->incarnation = proc;
        verblog("x2bench.worker_proc"<<Keyval("wname", child->wname)
                <<Keyval("uproc", child->uproc)<<Keyval("state", msg.state));
    } else if (ch_N(child->incarnation) > 0 && strptr(child->incarnation) != proc) {
        verblog("x2bench.notify_stale"<<Keyval("uproc", uproc)<<Keyval("proc", proc)
                <<Keyval("incarnation", child->incarnation));
    } else if (child->quit) {
        verblog("x2bench.worker_quit"<<Keyval("wname", child->wname)<<Keyval("uproc", child->uproc));
        child->quit = false;
        bool stopping = x2bench::_db.pool_state == x2bench_Poolstate_teardown || x2bench::_db.pool_state == x2bench_Poolstate_end;
        if (stopping && !x2bench::PoolStoppingQ()) {
            x2bench::PoolStopDone();
        }
    } else {
        x2bench::MarkChildDead(*child, msg.by, msg.reason);
    }
}

// TRUE once the current batch's completion barrier is met.  child.reported
// (reset each batch) is the per-worker fact: a double report is dropped by the
// fresh-report guard, and a worker that never reports keeps its flag false and is
// named by the still-open batch.  Every participant gates, because PUB and SUB sum
// every participant's report; a batch ended on the readers alone would sum a
// producer's report of the previous batch, and this batch's report would arrive
// after the next begin, fail the freshness test and go uncounted.  A begin resets
// a worker's counters, so it must not reach a worker still moving the last
// batch's quota.
static bool BatchDoneQ() {
    bool ret = true;
    ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
        if (child.p_stage && !child.reported) {
            ret = false;
        }
    }ind_end;
    return ret;
}

// Build and spawn the worker pool the current test wants (its placement table,
// PlaceBuild), then the hello barrier.  Arm the deadline after the spawn, because
// on a remote gateway the per-worker userproc round trips can outlast it.
static void PoolSpawn() {
    // The pool is role-less stem cells, which an open directive assigns per test.
    x2bench::Main_Cmd();
    x2bench::SpawnPool();
    x2bench::_db.pool_state = x2bench_Poolstate_forming;
    x2bench::ArmHelloDeadline();
}

// Fail the run unless REP, CHILD's report of the current batch, moved exactly what
// the batch assigned it: want_pub messages written and want_sub read (EmitBegin).
// A worker that sent short, read short, or read a message twice measured
// something other than the batch.  A refused batch whose count came up short
// fails here at once, because its readers wait for records the refused writer
// never sent.  A worker of an ack:Y class must also hold a Success ack for every
// publish; a publish the gateway refused counts as answered (n_reject), so the
// reject gate names the gateway's reason, and one whose connection dropped is
// n_ack_lost and fails here with a line that says so.
static void CheckCount(x2bench::FChild &child, report::x2bench &rep) {
    vrfy(rep.pub_msgs == child.want_pub && rep.sub_msgs == child.want_sub,
         tempstr() << "x2bench: a worker moved other than its assigned count"
         << Keyval("wname", child.wname) << Keyval("batch", rep.batch)
         << Keyval("want_pub", child.want_pub) << Keyval("pub_msgs", rep.pub_msgs)
         << Keyval("want_sub", child.want_sub) << Keyval("sub_msgs", rep.sub_msgs));
    x2bench::FPlace *place = x2bench::ind_place_Find(child.place);
    bool ack = place && place->ack;
    vrfy(!ack || rep.n_ack_lost == 0,
         tempstr() << "x2bench: a gateway connection dropped with acked publishes in flight, and their acks cannot arrive"
         << Keyval("wname", child.wname) << Keyval("batch", rep.batch)
         << Keyval("n_ack_lost", rep.n_ack_lost));
}

// Bus message handler, fired from bus.cpp::In_Seqmsg for each Record on
// cmd_stream when running as the orchestrator.  Each line is
// `<wname> report.x2bench  role:pub|sub  ...` (a per-batch worker report) or an
// echoed begin/quit directive (wname "begin"/"quit", matching no child and
// verblogged; the quit echo is the pool teardown barrier).  Every participant's
// report counts toward the batch's PUB and SUB, and the batch ends once every
// participant has reported (BatchDoneQ).
void x2bench::OrchestratorOnBusLine(algo::strptr line) {
    algo::strptr wname = algo::Pathcomp(line, " LL");
    algo::strptr rest  = algo::Pathcomp(line, " LR");
    x2bench::FChild *child = wname == "" ? NULL : FindChild(wname);
    report::x2bench rep;
    if (wname == "" || rest == "") {
        verblog("x2bench.busshort"<<Keyval("line", line));
    } else if (wname == x2bench::_db.cmdline.wname) {
        // our own lines echoed back: the claim's committed echo advances the single-run
        // machine; aggregates (report.x2bench_batch / _run / cmderr) are for observers
        if (rest == "claim") {
            x2bench::ClaimEcho();
        }
    } else if (!child) {
        // a line under a wname of no worker of ours: a concurrent run's claim engages the
        // single-run machine; everything else is noise
        if (rest == "claim") {
            x2bench::ClaimForeign(wname);
        } else {
            // the line can be an open directive, which holds tokens: log its verb alone
            verblog("x2bench.unknown_worker"<<Keyval("wname", wname)<<Keyval("verb", algo::Pathcomp(rest, " LL")));
        }
    } else if (rest == "hello") {
        // Worker joined.  Membership in zd_child_joined is the join fact, so a re-hello is
        // a no-op.  Hold the first batch until all intended workers (child_N) join.
        if (!x2bench::zd_child_joined_InLlistQ(*child)) {
            x2bench::zd_child_joined_Insert(*child);
        }
        verblog("x2bench.worker_join"<<Keyval("wname", wname)
                <<Keyval("joined", x2bench::zd_child_joined_N())<<Keyval("intended", x2bench::child_N()));
        if (x2bench::_db.pool_state == x2bench_Poolstate_forming
            && x2bench::zd_child_joined_N() == x2bench::child_N()) {
            bh_timehook_Remove(x2bench::_db.hello_timeout);
            x2bench::PoolReady();
        }
    } else if (algo::StartsWithQ(rest, "ready")) {
        // Worker reconciled its open streams.  child.ready is the per-worker fact (cleared
        // in AssignWork); once every participant is ready, timing starts (MaybeStartBatch).
        // A batch-offset reader's base comes from the stream's assigned writer (p_writer)
        // alone: its write-open seals a residual tail and returns the first seq.  Other
        // openers observe a moving eof, so their pairs are bookkeeping, except a source
        // stream's first reader, whose eof is the backlog cap (ArmTraf).  A ready over many
        // streams arrives in lines under 16 KB, all but the last more:Y.
        algo::Tuple ready_tuple;
        Tuple_ReadStrptr(ready_tuple, rest, false);
        x2bench::FStream *stream = NULL;
        u32 gen(0);
        bool more = false;
        ind_beg(algo::Tuple_attrs_curs, attr, ready_tuple) {
            if (attr.name == "gen") {
                gen = u32(algo::ParseSize(attr.value));
            } else if (attr.name == "more") {
                more = attr.value == "Y";
            } else if (attr.name == "stream") {
                stream = x2bench::ind_stream_Find(attr.value);
            } else if (attr.name == "eof" && stream && (stream->writer == child->wname || (stream->writer == "" && !stream->eof_known))) {
                stream->base_eof  = algo::ParseSize(attr.value);
                stream->eof_known = true;
            }
        }ind_end;
        // Count the ready only when it answers the directive last sent; an earlier set's
        // ready would satisfy the barrier while this set's opens are in flight.
        if (more) {
            // a leading chunk: the eofs above are taken, the barrier waits for the last
        } else if (gen == child->open_gen) {
            child->ready = true;
            verblog("x2bench.worker_ready"<<Keyval("wname", wname)<<Keyval("batch", x2bench::_db.batch_no));
            x2bench::MaybeStartBatch();
        } else {
            // Report a rejected ready, or a campaign that never prints this cannot be told from
            // one where the race never arose.
            prlog("x2bench.stale_ready"<<Keyval("wname", wname)
                  <<Keyval("gen", gen)<<Keyval("want_gen", child->open_gen));
        }
    } else if (algo::StartsWithQ(rest, "status")) {
        // Mid-batch status: liveness evidence first (status_time, read by BatchWatchStep),
        // then the latest line for the stall record.  The heartbeat stays off the console.
        child->status_time = algo::CurrUnTime();
        child->status_line = rest;
        verblog("x2bench.worker_status"<<Keyval("wname", wname)<<Keyval("rest", rest));
    } else if (algo::StartsWithQ(rest, "fatal")) {
        // A fatal gateway error (In_GUErrorMsg) means no report completes a barrier.  End
        // the run now, naming the worker and the gateway's reason.
        vrfy(0, tempstr() << "x2bench: worker failed"<<Keyval("wname", wname)<<Keyval("err", rest));
    } else if (report::x2bench_ReadStrptrMaybe(rep, rest)) {
        // A participant's report marks its child reported and is checked against the count
        // the batch assigned.  A second or stale report fails the freshness test and is
        // dropped; a worker that never reports names the open batch.
        bool participant = child->p_stage != NULL;
        bool fresh = rep.batch == x2bench::_db.batch_no && !child->reported;
        if (participant && fresh) {
            child->reported = true;
            child->batch_rep = rep;
            CheckCount(*child, rep);
            verblog(Keyval(child->child, rep));
            // A native writer counts a publish when it sends it, so a refusal returns as a
            // reject beside a full count.  End the batch on the reject, or the barrier waits forever.
            if (BatchDoneQ() || rep.n_reject > 0) {
                EndBatch();
            }
        } else if (participant) {
            verblog("x2bench.stale_report"<<Keyval("wname", wname)<<Keyval("rep_batch", rep.batch)<<Keyval("cur_batch", x2bench::_db.batch_no));
        } else {
            verblog(Keyval(child->child, rep));
        }
    } else {
        verblog("x2bench.bustext"<<Keyval("child", wname)<<Keyval("text", rest));
    }
}





// -----------------------------------------------------------------------------
// Load FNAME's atfdb.benchhost rows into x2bench.FDb.benchhost, one per row.  The
// orchestrator reads <initdir>/data/atfdb/benchhost.ssim of the instance x2cfg
// describes (GuessGw has read it).  A missing file leaves the table empty, and every
// socket worker runs on this host.  A line that is not an atfdb.benchhost row stops the run, naming the
// file and the line.
void x2bench::LoadBenchhost(algo::strptr fname) {
    ind_beg(algo::FileLine_curs, line, fname) {
        atfdb::Benchhost benchhost;
        if (ch_N(Trimmed(line)) > 0) {
            bool ok = atfdb::Benchhost_ReadStrptrMaybe(benchhost, line);
            ok = ok && x2bench::benchhost_InsertMaybe(benchhost) != NULL;
            vrfy(ok, tempstr()<<"x2bench.bad_benchhost"<<Keyval("file",fname)<<Keyval("line",line)
                 <<Keyval("comment",algo_lib::_db.errtext));
        }
    }ind_end;
}

// Append to ARGS the argv prefix that runs a command on BENCHHOST: every ssh to a bench
// host starts here.  BatchMode makes a host that asks for a password fail at once, since
// nobody is at the terminal to answer; ConnectTimeout bounds a host that never answers.
static void BenchhostSshArgs(x2bench::FBenchhost &benchhost, algo::StringAry &args) {
    ary_Alloc(args) = "ssh";
    ary_Alloc(args) = "-o";
    ary_Alloc(args) = "BatchMode=yes";
    ary_Alloc(args) = "-o";
    ary_Alloc(args) = "ConnectTimeout=10";
    // -knownhosts names the cluster's own file of host keys, so a worker host whose
    // key the file lacks or contradicts refuses the login, and ssh writes no key
    if (ch_N(x2bench::_db.cmdline.knownhosts) > 0) {
        ary_Alloc(args) = "-o";
        ary_Alloc(args) = tempstr() << "UserKnownHostsFile=" << x2bench::_db.cmdline.knownhosts;
        ary_Alloc(args) = "-o";
        ary_Alloc(args) = "StrictHostKeyChecking=yes";
    }
    ary_Alloc(args) = benchhost.benchhost;
}

// Return what the command of bash words COMMAND prints on BENCHHOST, run there over
// ssh within 30 seconds through lib_x2cli::ChildRun, trimmed.  A failure stops the run with a named error: a time
// limit (status 124), a missing program (127), an ssh failure (255) or a signal with
// x2bench.benchhost_query, and a failed COMMAND with ERROR and its REMEDY, so each
// query names its own cause.
static tempstr BenchhostEval(x2bench::FBenchhost &benchhost, algo::strptr command, algo::strptr error, algo::strptr remedy) {
    algo::StringAry args;
    ary_Alloc(args) = "timeout";
    ary_Alloc(args) = "30";
    BenchhostSshArgs(benchhost, args);
    ary_Alloc(args) = command;
    tempstr line;
    ind_beg(algo::StringAry_ary_curs, arg, args) {
        line << (ch_N(line) ? " " : "") << strptr_ToBash(arg);
    }ind_end;
    // every child goes through ChildRun (badline x2cli_child); the orchestrator holds no
    // gateway session yet (ResolveBenchhostAll)
    command::bash_proc bash;
    bash.cmd.c = line;
    // the query reads nothing: a terminal's stdin would stop it (SIGTTIN, since timeout
    // runs it in its own process group), and a pipe would lose the orchestrator's input
    bash.proc.fstdin = "</dev/null";
    algo::cstring out;
    int wait_status = lib_x2cli::ChildRun(bash, &out);
    tempstr ret(Trimmed(out));
    // a child killed by a signal reads as -1
    int status = WIFEXITED(wait_status) ? WEXITSTATUS(wait_status) : -1;
    vrfy(status != 124 && status != 127 && status != 255 && status != -1,
         tempstr()<<"x2bench.benchhost_query"<<Keyval("benchhost",benchhost.benchhost)
         <<Keyval("command",command)<<Keyval("status",status)
         <<Keyval("comment",status == 124 ? "the host did not answer within 30 seconds"
                  : status == 127 ? "a program is missing: timeout or ssh here, or the queried command on the host"
                  : status == -1 ? "a signal killed the query"
                  : "ssh to the host failed; check that x2bench can ssh to it with no password"));
    vrfy(status == 0, tempstr()<<error<<Keyval("benchhost",benchhost.benchhost)
         <<Keyval("command",command)<<Keyval("status",status)<<Keyval("comment",remedy));
    return ret;
}

// Read from BENCHHOST, whose row names an image, the facts its workers' podman line
// needs and only the host knows: the release directory as an absolute path (reldir),
// the uid:gid that owns it (owner), which the instance check of lib_x2cli requires of
// the worker, and the uverbs device of each function of vfpci (uverbs), as the kernel
// lists it in the function's sysfs directory.  The orchestrator reads them once, before
// it opens its gateway session (ResolveBenchhostAll).  A row naming no namespace, a stack this release lacks, a dir
// missing on the host, or a function with no single uverbs device stops the run with a
// named error.
static void ResolveBenchhost(x2bench::FBenchhost &benchhost) {
    vrfy(ch_N(benchhost.netns), tempstr()<<"x2bench.benchhost_nonetns"<<Keyval("benchhost",benchhost.benchhost)
         <<Keyval("comment","the row names no namespace, and the worker would land on podman's default network; rebuild it with x2rel"));
    vrfy(!ch_N(benchhost.netstack) || x2bench::ind_netstack_Find(benchhost.netstack),
         tempstr()<<"x2bench.benchhost_nonetstack"<<Keyval("benchhost",benchhost.benchhost)
         <<Keyval("netstack",benchhost.netstack)
         <<Keyval("comment","the release names no such x2db.netstack row; rebuild it with x2rel"));
    tempstr dir(ch_N(benchhost.dir) ? algo::strptr(benchhost.dir) : algo::strptr("."));
    algo::strptr nodir("the row's dir is missing on the host; deploy the release there or fix the row");
    benchhost.reldir = BenchhostEval(benchhost, tempstr() << "realpath -e -- " << strptr_ToBash(dir), "x2bench.benchhost_nodir", nodir);
    // the resolved path, since the row's dir is often a link, and a link's own owner is not the release's
    benchhost.owner  = BenchhostEval(benchhost, tempstr() << "stat -c %u:%g -- " << strptr_ToBash(benchhost.reldir), "x2bench.benchhost_nodir", nodir);
    algo::strptr noverbs("the function has no single uverbs device; check that bmstart made it and its driver is bound");
    ary_RemoveAll(benchhost.uverbs);
    ind_beg(algo::Sep_curs, pci, benchhost.vfpci, ',') if (ch_N(pci)) {
        // a function with no verbs device has no infiniband_verbs directory, and ls fails
        tempstr name(BenchhostEval(benchhost, tempstr() << "ls -- "
                                   << strptr_ToBash(tempstr() << "/sys/bus/pci/devices/" << pci << "/infiniband_verbs"),
                                   "x2bench.benchhost_noverbs", noverbs));
        vrfy(StartsWithQ(name, "uverbs") && FindChar(name, '\n') == -1,
             tempstr()<<"x2bench.benchhost_noverbs"<<Keyval("benchhost",benchhost.benchhost)
             <<Keyval("pci",pci)<<Keyval("found",name)
             <<Keyval("comment",noverbs));
        ary_Alloc(benchhost.uverbs) = name;
    }ind_end;
}

// Read the host facts (ResolveBenchhost) of every bench host whose row names an image
// and that a worker of this run can reach.  SpawnPool deals a pool's socket workers
// round-robin from the first row, and no pool holds more than FDb.pool_size workers, so
// the run reaches the first pool_size rows at most.  The orchestrator calls this before
// it opens its gateway session: while the session is open it never waits on a remote
// host, since a wait of seconds on ssh leaves the session unread, and the gateway
// disconnects a client it has not heard for 10 seconds.
static void ResolveBenchhostAll() {
    u32 n_reach = u32_Min(x2bench::_db.pool_size, u32(x2bench::benchhost_N()));
    for (u32 i = 0; i < n_reach; i++) {
        x2bench::FBenchhost &benchhost = x2bench::benchhost_qFind(i);
        if (ch_N(benchhost.imgtag)) {
            ResolveBenchhost(benchhost);
        }
    }
}

// Append to CMD the bash words of `sudo -n podman run` that run worker CMDLINE, named
// WNAME, in the image BENCHHOST's row names: the row's network namespace, slice, CPUs,
// memory node and podman options, the uverbs device of each virtual function the row
// names with rdma_cm, and the environment of the row's network stack
// (lib_netio::NetstackEnvSet), the same x2db rows x2sup gives the gateways.  The worker
// gets its own functions' devices and none of the gateways' on the same host, whatever
// RDMA namespace mode the host runs.  It runs as the owner of the release, which it sees
// at the same path and runs in, under the host's account tables.  Every word is a literal: the row's own fields, the
// instance's netstack rows, and the release path, owner and devices ResolveBenchhost
// read from the host.  The worker reads its stdin through podman, so it still ends when the
// orchestrator does; its stdout goes to the host journal under the container's name,
// which keeps a stack library's own prints off the ssh session.
static void PodmanCmd(x2bench::FBenchhost &benchhost, algo::strptr wname, algo::strptr cmdline, cstring &cmd) {
    x2bench::FNetstack *netstack = x2bench::ind_netstack_Find(benchhost.netstack);
    // a worker of an earlier pool may still be exiting under the same name
    cmd << "sudo -n podman run --rm -i --attach=stdin --attach=stderr --log-driver=journald --replace";
    cmd << " --name=" << strptr_ToBash(wname);
    cmd << " --user=" << strptr_ToBash(benchhost.owner);
    if (ch_N(benchhost.slice)) {
        cmd << " --cgroup-parent=" << strptr_ToBash(benchhost.slice);
    }
    if (ch_N(benchhost.cpuset)) {
        cmd << " --cpuset-cpus=" << strptr_ToBash(benchhost.cpuset);
    }
    if (ch_N(benchhost.mems)) {
        cmd << " --cpuset-mems=" << strptr_ToBash(benchhost.mems);
    }
    // host is the host's namespace, where the load generators' function stays (x2rdb.devintfvf netns)
    if (benchhost.netns == "host") {
        cmd << " --network=host";
    } else {
        cmd << " --network=" << strptr_ToBash(tempstr() << "ns:/run/netns/" << benchhost.netns);
    }
    ind_beg(algo::Word_curs, word, benchhost.runopt) {
        cmd << " " << strptr_ToBash(word);
    }ind_end;
    ind_beg(algo::StringAry_ary_curs,name,benchhost.uverbs) {
        cmd << " --device=" << strptr_ToBash(tempstr() << "/dev/infiniband/" << name);
    }ind_end;
    if (ary_N(benchhost.uverbs) > 0) {
        cmd << " --device=/dev/infiniband/rdma_cm";
    }
    cmd << " --volume=" << strptr_ToBash(tempstr() << benchhost.reldir << ":" << benchhost.reldir);
    cmd << " --workdir=" << strptr_ToBash(benchhost.reldir);
    // the host's account tables, so the worker judges the release's owner and group
    // (lib_x2cli's instance check) as it would on the host; the image lists no owner
    cmd << " --volume=/etc/passwd:/etc/passwd:ro --volume=/etc/group:/etc/group:ro";
    algo::Tuple env;
    if (netstack) {
        lib_netio::NetstackEnvPreload(env, "", netstack->preload);
        // the stack's internal thread runs on the container's CPUs, as x2sup puts a
        // gateway's on the node's pool (x2sup::NetstackApply)
        algo::I32RangeAry cpus;
        vrfy(algo::I32RangeAry_ReadStrptrMaybe(cpus, benchhost.cpuset),
             tempstr()<<"x2bench.benchhost_badcpuset"<<Keyval("benchhost",benchhost.benchhost)
             <<Keyval("cpuset",benchhost.cpuset)<<Keyval("comment","the row's cpuset is no CPU list; rebuild it with x2rel"));
        lib_netio::NetstackEnvThreadCpu(env, netstack->threadcpuvar, cpus);
        ind_beg(x2bench::netstack_c_netstackvar_curs, var, *netstack) {
            lib_netio::NetstackEnvSet(env, name_Get(var), var.value);
        }ind_end;
        ind_beg(x2bench::netstack_c_toponetstackvar_curs, var, *netstack) {
            if (topo_Get(var) == benchhost.topo) {
                lib_netio::NetstackEnvSet(env, name_Get(var), var.value);
            }
        }ind_end;
    }
    ind_beg(algo::Tuple_attrs_curs, attr, env) {
        cmd << " -e " << strptr_ToBash(tempstr() << attr.name << "=" << attr.value);
    }ind_end;
    cmd << " --entrypoint=/bin/bash " << strptr_ToBash(benchhost.imgtag);
    cmd << " -c " << strptr_ToBash(tempstr() << "exec " << cmdline);
}

// Spawn a child x2bench in PROC over a stdin pipe the orchestrator holds open for
// liveness and writes nothing to.  The command goes in the argv, `bash -c <command>`,
// after `ssh <options> <user>@<host>` on a BENCHHOST, with the options of every ssh to
// a bench host (BenchhostSshArgs), so starting a worker never waits on the host: a
// command written to the pipe can wait, once it outgrows the pipe's free space, until
// ssh reaches the host and reads it, with the gateway session unread.  The command is
// the worker's cmdline with `exec`, prefixed `cd <dir> &&` when the host names a
// directory, so x2bench owns stdin.  A host whose row names an image gets instead
// `exec sudo -n podman run` of the worker in that image (PodmanCmd), from the host's
// facts the run read before its gateway session opened (ResolveBenchhostAll), and the
// container reads the same stdin.  When the orchestrator exits, proc.to_stdin closes,
// ssh forwards the EOF, and the remote x2bench force-exits (lib_ams exit_on_fdin_eof).
// ProcStart creates the pipes (fstdin/fstdout="|") without CLOEXEC on the parent
// side, so mark them CLOEXEC; otherwise the next forked child inherits this
// child's write end and pins its stdin open.  CAPTURE pipes the child's stdout
// back (proc.from_stdout) for the caller; workers leave it inherited so the
// orchestrator never drains an unread pipe.
static void SpawnChild(algo_lib::FProc &proc, x2bench::FBenchhost *benchhost, algo::strptr wname, algo::strptr cmdline, bool capture) {
    tempstr cmd;
    if (benchhost && ch_N(benchhost->dir)) {
        cmd << "cd " << strptr_ToBash(benchhost->dir) << " && ";
    }
    // A host whose row names an image runs each worker in a container of it; x2bench's
    // libraries come from the image, since the host's operating system lacks some
    if (benchhost && ch_N(benchhost->imgtag)) {
        // the host's facts were read before the gateway session opened (ResolveBenchhostAll)
        vrfy(ch_N(benchhost->reldir), tempstr()<<"x2bench.benchhost_unresolved"<<Keyval("benchhost",benchhost->benchhost)
             <<Keyval("wname",wname)<<Keyval("comment","the run did not read this host's facts before its first worker; a defect of x2bench"));
        cmd << "exec ";
        PodmanCmd(*benchhost, wname, cmdline, cmd);
    } else {
        cmd << "exec " << cmdline;
    }
    if (benchhost) {
        BenchhostSshArgs(*benchhost, proc.args);
    }
    ary_Alloc(proc.args) = "bash";
    ary_Alloc(proc.args) = "-c";
    // ssh joins its words into one line that the host's login shell parses, which may be
    // any POSIX shell, so there the command goes quoted for sh; a local bash takes the word
    // as it is
    tempstr word;
    if (benchhost) {
        algo::strptr_PrintSh(cmd, word);
    } else {
        word = cmd;
    }
    ary_Alloc(proc.args) = word;
    proc.fstdin = "|";
    if (capture) {
        proc.fstdout = "|";
    }
    algo_lib::ProcStart(proc); // ignore:x2cli_child the worker runs beside the loop
    (void)fcntl(proc.to_stdin.value, F_SETFD, FD_CLOEXEC);
    if (capture) {
        (void)fcntl(proc.from_stdout.value, F_SETFD, FD_CLOEXEC);
    }
}

// Spawn one worker CHILD as a -t:native-api uproc attached to its data gateway.
// The verb routes to the office, which forwards it to the x2sup supervising the
// -parent attach point; x2sup execs the binary and wires it a shm bridge to that
// gateway, so child.spawn_cmd carries no -gw.
// The userproc name is child.uproc, in userproc name shape (an identifier not
// starting with x2): worker x2bench-749-4 spawns as bench_749_4.  The wname stays
// proc-id-shaped, since role detection and directive routing parse it.  The name
// names the place in the pool and is the same in every generation, because a
// userproc's slot is a field of its proc id and a fresh name per worker per
// generation spends the finite field; `userproc -del` gives the reservation back.
// A stable prefix also gives the metrics something to plot across a run.
// The verb goes out on the orchestrator's own bus connection (SendCmd) with
// -session:self, so when the orchestrator dies its gateway deletes the session
// and the x2sup kills the worker, as stdin EOF does for a TCP worker.  Sending
// without a round trip keeps the pool's spawn latency at one pipeline even over a
// high-latency gateway; the hello barrier is the spawn ack.
static void SpawnUproc(x2bench::FChild &child) {
    x2bench::FGwport &gwport = *child.p_gwport;
    x2bench::FProc *gwproc = x2bench::ind_proc_Find(proc_Get(gwport));
    vrfy(gwproc, tempstr() << "x2bench: gwport has no proc"<<Keyval("gwport", gwport.gwport));
    ams::ProcId wid;
    vrfy(ams::ProcId_ReadStrptrMaybe(wid, child.wname),
         tempstr() << "x2bench: bad wname"<<Keyval("wname", child.wname));
    child.uproc = tempstr() << "bench_" << nodeidx_Get(wid) << "_" << procidx_Get(wid);
    tempstr verb;
    verb << "userproc " << strptr_ToSsimWord(child.uproc)
         << " -create -cmd:" << algo::strptr_ToSsim(child.spawn_cmd);
    // The worker is a full X2 client over the gateway shm bridge.  The pool round-robins
    // gwports, so attach this worker to exactly its assigned gateway.
    verb << " -t:native-api -parent:" << Pathcomp(proc_Get(gwport), ".LR");
    // The band rides the verb, so a worker that reads claims the hold on what it
    // reads; one that only publishes claims nothing, whatever its band says.
    if (ch_N(x2bench::_db.cmdline.backpressure)) {
        verb << " -backpressure:" << strptr_ToSsim(x2bench::_db.cmdline.backpressure);
    }
    verb << " -session:self";
    x2bench::SendCmd(verb);
    verblog("x2bench.spawn_uproc"<<Keyval("wname", child.wname)<<Keyval("uproc", child.uproc)
            <<Keyval("gwport", gwport.gwport)
            <<Keyval("netproto", x2bench::_db.cmdline.netproto)
            <<Keyval("attach", x2bench::_db.pool_attach));
}

// Orchestrator (proc x2bench-0-0, runs on the dev box): connects once to the
// control-plane gateway (GuessGw, as x2cli does), builds the test queue (every
// matching benchtest, or one synthetic test from the cmdline), and drives
// cmd_stream in MainLoop.  Both ends subscribe cmd_stream from its live eof.  Once
// subscribed, the first test is kicked (StartQueue), which builds a worker pool
// placed as that test's stages ask; the test starts once every worker hellos
// (PoolReady).  A later test reuses the pool while it covers the placement and
// otherwise tears it down and respawns (RebuildPool).
void x2bench::RunOrchestrator() {
    _db.orchestrator = true;

    // Scope this run's identities: cmd_stream is shared, and a killed run's pool can
    // outlive its orchestrator.  Pools with equal worker names steal each other's
    // workers, so the free nodeidx axis carries a run number: x2bench-<run>-0 is this
    // orchestrator and -1..N its workers.
    u32 run = 1 + u32((u64(getpid()) ^ u64(algo::CurrUnTime().value / 1000)) % 1023);
    _db.cmdline.wname = tempstr() << "x2bench-" << run << "-0";

    // Control-plane gateway, resolved as x2cli does: try gw #1 on the node (usually
    // the control gw), fall back to gw #0 if that's empty.
    _db.cmdline.gw = lib_x2cli::GuessGw(_db.cmdline.gw, lib_x2cli::TlsQ(_db.cmdline.tlsconf), "0-1", "ctrl");
    _db.cmdline.gw = lib_x2cli::GuessGw(_db.cmdline.gw, lib_x2cli::TlsQ(_db.cmdline.tlsconf), "0-0", "ctrl");

    // First contact: the addressed cluster names itself, and an unreachable
    // gateway stops the run here.
    x2bench::ProbeCluster();

    // Benchcap env key: -name, defaulting to the name the addressed cluster gave.
    // -mode:capture writes under it and -mode:cmp gates against it; CI gates against a
    // reference env.
    x2bench::ResolveCapname();

    // Worker hosts: the ones the local instance names, when that instance is the
    // addressed cluster; -local keeps every worker on this host, and so does a
    // run that addresses another cluster than the local instance.
    if (!_db.cmdline.local) {
        lib_x2cli::LoadLocalPortVar();
        lib_x2cli::FVar *local_env = lib_x2cli::ind_var_Find("x2env");
        lib_x2cli::FVar *initdir = lib_x2cli::ind_var_Find("initdir");
        if (local_env && local_env->value == _db.clustername) {
            if (initdir) {
                x2bench::LoadBenchhost(algo::DirFileJoin(initdir->value, "data/atfdb/benchhost.ssim"));
                // a container worker's stack settings come from the instance, as the
                // gateways' do (x2sup), never from this run's -in; the tables' finput
                // rows exist so that acr_in x2bench ships these rows in each release
                x2bench::toponetstackvar_RemoveAll();
                x2bench::netstackvar_RemoveAll();
                x2bench::netstack_RemoveAll();
                const char *files[] = {"data/x2db/netstack.ssim", "data/x2db/netstackvar.ssim", "data/x2db/toponetstackvar.ssim"};
                for (const char *file : files) {
                    vrfy(x2bench::LoadTuplesFile(algo::DirFileJoin(initdir->value, file), false),
                         tempstr()<<"x2bench.instance_netstack"<<Keyval("file",file)
                         <<Keyval("initdir",initdir->value)<<Keyval("comment",algo_lib::DetachBadTags()));
                }
            }
        } else {
            prlog("x2bench.benchhost_foreign"<<Keyval("cluster",_db.clustername)
                  <<Keyval("local_env",local_env ? algo::strptr(local_env->value) : algo::strptr(""))
                  <<Keyval("comment","the local instance is not the addressed cluster; every socket worker stays on this host"));
        }
    }
    if (x2bench::benchhost_N() > 0) {
        prlog("x2bench.benchhost"<<Keyval("n_host",x2bench::benchhost_N())
              <<Keyval("comment","the instance names worker hosts; spawning socket workers there"));
    }

    Main_Gwport();

    // Build the test queue: every matching benchtest in driver mode, or one
    // synthetic test mirroring the cmdline for a single run.
    x2bench::BuildQueue();
    // An empty selection is a misconfiguration in every mode; a cmp with no baselines
    // failed in BuildQueue, so this catches capture and run.
    vrfy(!x2bench::zd_active_benchtest_EmptyQ(),
         tempstr() << "x2bench: nothing to run"<<Keyval("benchtest", _db.cmdline.benchtest.expr));

    // The largest test's worker count says whether there is anything to spawn; each
    // pool is sized by the test that builds it (Main_Cmd).
    ind_beg(x2bench::_db_zd_active_benchtest_curs, test, x2bench::_db) {
        _db.pool_size = u32_Max(_db.pool_size, test.nworker);
    }ind_end;

    x2bench::CreateCmdStream();  // ensure cmd_stream exists before connecting

    if (_db.pool_size == 0) {
        prlog("x2bench.no_worker"<<Keyval("comment","no workers to spawn; nothing to do"));
    } else {
        x2bench::DeleteBenchCut();
        ResolveBenchhostAll();
        BusBeginConnect(_db.cmdline.gw);
        hook_Set0(_db.th_batch_watch, BatchWatchStep);
        algo_lib::ThScheduleRecur(_db.th_batch_watch, algo::ToSchedTime(15.0));
        prlog("x2bench.run"
              <<Keyval("cmd_stream", _db.cmdline.cmd_stream)
              <<Keyval("n_workers",  _db.pool_size)
              <<Keyval("n_tests",    x2bench::zd_active_benchtest_N()));

        // StartQueue builds the first pool only once this process has subscribed cmd_stream
        // from its live eof, so every worker's hello is counted.
        _db.start_time = algo::CurrUnTime();
    }
}

// Stop this run's worker pool: one del per uproc member, addressed by the uproc
// name.  A TCP member dies with the stdin pipe this process holds, which closing
// its child record closes.  Addressing the platform, not the worker, makes one
// request enough: a directive on the shared command stream is addressed by wname
// and a late one would reach a successor that reuses the name, while a del names a
// userproc the platform holds, and the platform stops exactly the incarnation
// running under it.  Every worker understands the del, because the platform ends
// the worker's main loop (lib_ams::Terminate) instead of killing it.  Recording
// the request on the child keeps its departure from reading as a death.
void x2bench::StopPool() {
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        if (child.uproc != "") {
            child.quit = true;
            x2bench::SendCmd(tempstr() << "userproc " << strptr_ToSsimWord(child.uproc) << " -del");
        }
    }ind_end;
}

// TRUE while a worker this teardown asked to stop has not yet been reported
// gone.  The child rows record the request, so the answer is a question about
// them.
bool x2bench::PoolStoppingQ() {
    bool ret = false;
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        if (child.quit) {
            ret = true;
            break;
        }
    }ind_end;
    return ret;
}

// The old pool is gone (or its deadline passed): drop what is left of it, then spawn
// the new one, which must start from an empty child table, or, at the run's end
// (pool_state end), exit the main loop, so every worker that reported its departure
// is gone before the run ends; a worker that missed the deadline is left behind.
void x2bench::PoolStopDone() {
    algo_lib::bh_timehook_Remove(x2bench::_db.stop_timeout);
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        x2bench::c_stream_RemoveAll(child);
        x2bench::c_istream_RemoveAll(child);
    }ind_end;
    x2bench::child_RemoveAll();
    if (x2bench::_db.pool_state == x2bench_Poolstate_end) {
        algo_lib::ReqExitMainLoop();
    } else {
        PoolSpawn();
    }
}

// The pool this teardown asked to stop did not all report gone in time.  A worker
// still alive under a reused wname would answer its successor's directives, so
// print a line and go on without it (PoolStopDone): between tests the run spawns
// the next pool, at the run's end it exits, because waiting here would turn a
// supervisor's silence into a hang.
void x2bench::PoolStopTimeout() {
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        if (child.quit) {
            prlog("x2bench.worker_stop_late"<<Keyval("wname", child.wname)
                  <<Keyval("uproc", child.uproc)
                  <<Keyval("comment","asked to stop, no departure reported; going on without it"));
        }
    }ind_end;
    x2bench::PoolStopDone();
}

// Tear down the worker pool (if any) and rebuild it placed as the current test's
// stages ask (PlaceBuild).  A worker cannot re-attach (a TCP worker dials its
// gateway at spawn, a shm worker is a uproc on its gateway's node), so a test
// wanting workers the pool does not hold is a pool boundary.  The pending test
// holds in cd_benchtest_start until the new pool reports ready.  The old pool
// must be gone before the new spawn, because directives are addressed by wname
// and a worker still alive would answer its successor's.  So the spawn waits for
// every stopped worker's departure (OrchestratorOnProcState), and a deadline
// releases the wait if a supervisor goes quiet.  With no pool yet the spawn
// proceeds directly.
void x2bench::RebuildPool() {
    if (x2bench::child_N() > 0) {
        prlog("x2bench.pool"
              <<Keyval("comment","the pool does not cover the test's placement; tearing down the worker pool and respawning"));
    }
    x2bench::c_roster_RemoveAll();
    x2bench::PoolStopWait(x2bench_Poolstate_teardown);
}

// Stop the worker pool (StopPool), enter POOL_STATE, teardown before a respawn or
// end at the run's end, and wait for every stopped worker's departure, which its
// supervisor reports (OrchestratorOnProcState), for up to 10 seconds
// (PoolStopTimeout); PoolStopDone then spawns or exits as POOL_STATE says.  A pool
// with no uproc worker has no departure to wait for: a TCP pool dies with the stdin
// pipes its child rows hold, and a startup has no pool at all.
void x2bench::PoolStopWait(x2bench_PoolstateEnum pool_state) {
    x2bench::StopPool();
    _db.pool_state = pool_state;
    if (x2bench::PoolStoppingQ()) {
        hook_Set0(x2bench::_db.stop_timeout, x2bench::PoolStopTimeout);
        algo_lib::ThScheduleIn(x2bench::_db.stop_timeout, algo::ToSchedTime(10.0));
    } else {
        x2bench::PoolStopDone();
    }
}

// Spawn the worker pool, once the orchestrator has subscribed cmd_stream.  A
// worker with an shm twin is a uproc on its gateway's x2sup; any other is a socket
// worker, dealt round-robin over the instance's worker hosts or run on this host,
// and this process holds its stdin so it dies when the run ends.
void x2bench::SpawnPool() {
    u32 n_host = u32(x2bench::benchhost_N());
    u32 worker_no = 0;
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        if (child.wname != "" && ch_N(child.spawn_cmd)) {
            child.spawn_time = algo::CurrUnTime();
            if (child.p_gwport && GwportShmQ(*child.p_gwport)) {
                SpawnUproc(child);
            } else {
                child.p_benchhost = n_host > 0 ? &x2bench::benchhost_qFind(worker_no % n_host) : NULL;
                SpawnChild(child.proc, child.p_benchhost, child.wname, child.spawn_cmd, false);
                verblog("x2bench.spawn_child"<<Keyval("wname", child.wname)<<Keyval("pid", child.proc.pid)
                        <<Keyval("host", child.p_benchhost ? strptr(child.p_benchhost->benchhost) : strptr()));
                worker_no++;
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------
// Role is implicit in the command line: the -benchtest driver and proc
// x2bench-0-0 are the orchestrator (dev box, connects to the control gateway and
// drives), and every other proc is a worker.  Both run the lib_x2cli MainLoop; a
// TCP worker exits on stdin EOF and a uproc worker is reaped by x2sup.
// -mode:list and -mode:baseline are local: they read the ssim database and exit.
static void MainRole() {
    vrfy(x2bench::_db.cmdline.cmd_stream != "", "x2bench: -cmd_stream is required");
    x2bench::_db.ack_deadline = lib_x2prot::CmdDeadline();
    // Role and logical identity come from -wname (x2bench-0-0 orchestrator,
    // x2bench-1-N worker); -proc, when set, is the x2sup-injected shm bridge spec.
    ams::ProcId pid;
    vrfy(ams::ProcId_ReadStrptrMaybe(pid, x2bench::_db.cmdline.wname),
         tempstr() << "x2bench: bad wname"<<Keyval("wname", x2bench::_db.cmdline.wname));
    bool list = x2bench::_db.cmdline.mode == command_x2bench_mode_list;
    bool baseline = x2bench::_db.cmdline.mode == command_x2bench_mode_baseline;
    bool orchestrator = x2bench::_db.cmdline.benchtest.expr != "" || (nodeidx_Get(pid) == 0 && procidx_Get(pid) == 0);
    if (list) {
        x2bench::ListTest();
    } else if (baseline) {
        x2bench::RunBaseline();
    } else {
        if (orchestrator) {
            x2bench::RunOrchestrator();
        } else {
            // A worker paces on the cycle counter, so a P-state rate would offer a load other than
            // the one the run reports; the orchestrator and the local modes pace nothing.
            algo_lib::RequireKernelCpuHz(lib_x2prot::GetTscFreqPath(), algo_lib::dev_envvar_X2TSCFREQKHZ);
            x2bench::RunWorker();
            // The orchestrator's stdin pipe holds a TCP worker alive: at its exit stdin EOFs and
            // lib_ams force-exits the worker.  A uproc worker (-proc set) has no such pipe,
            // because x2sup owns its lifetime.
            if (x2bench::_db.cmdline.proc == "") {
                lib_ams::_db.exit_on_fdin_eof = true;
                lib_ams::BeginReadStdin();
            }
        }
        // revoke the run's otlp write tokens however the loop ends, a vrfy throw included
        try {
            x2bench::MainLoop();
        } catch (...) {
            if (orchestrator) {
                x2bench::OtlpRevoke();
            }
            throw;
        }
        if (orchestrator) {
            x2bench::OtlpRevoke();
        }
        // Say why the loop ended, since a worker that exits clean when the orchestrator
        // goes away looks like one that stopped reporting.  Omit wname, a per-run number a
        // golden cannot hold.  Reap the batch's clients as a process group, or an orphan
        // keeps publishing into the cluster.
        x2bench::NatsKillClients();
        prlog("x2bench.loop_end"
              <<Keyval("watch_stdin",lib_ams::_db.exit_on_fdin_eof)
              <<Keyval("exit_code",algo_lib::_db.exit_code));
        // An orchestrator with no connection ended because its gateway went away and its
        // retry budget is spent, which costs the whole run.  Keep `session_bound:N` in the
        // text, because `atfdb.stopclass orchconn` matches on it.
        if (x2bench::_db.orchestrator && !lib_x2cli::_db.cur_conn) {
            prlog("x2bench.exit_reason"
                  <<Keyval("gone","connection lost and the retry budget is spent")
                  <<Keyval("session_bound",false)
                  <<Keyval("conn_retry",lib_x2cli::_db.conn_retry)
                  <<Keyval("conn_max_retry",lib_x2cli::_db.cmdline.conn_max_retry)
                  <<Keyval("exit_code",algo_lib::_db.exit_code));
        }
    }
}

// Refuse NETPROTO, the protocol of the command line or of a benchtest row, unless the data
// plane speaks it: x2 natively, or a facade x2bench has a client for (nats, otlp).
void x2bench::CheckNetproto(algo::strptr netproto) {
    vrfy(netproto == dev_Netproto_netproto_x2 || netproto == dev_Netproto_netproto_nats
         || netproto == dev_Netproto_netproto_otlp,
         tempstr() << "x2bench.netproto" << Keyval("netproto", netproto)
         << Keyval("comment", "x2bench drives x2, nats or otlp; another netproto has no data plane"));
}

// Run x2bench in the role the command line names (MainRole).
void x2bench::Main() {
    // a gateway socket whose peer is gone answers EPIPE, which ends the run with a
    // named error (x2bench.disconnected), never a silent SIGPIPE death
    algo_lib::BlockSigpipe();
    algo_lib::DieWithParent();
    x2bench::LoadBenchcapopt();
    x2bench::CheckNetproto(_db.cmdline.netproto);
    MainRole();
}
