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
// Target: samp_agg (exe) -- Sample windowing userproc: counts clicks per page per window, resumes from a checkpoint
// Exceptions: yes
// Source: cpp/samp_agg/samp_agg.cpp
//
// samp_agg is Flink's ClickEventCount written as an X2 reader.  Its input is a stream of
// clicks, each naming a page and its time.  Its output is one window message per page per
// window of event time with the count of clicks (windows tumble, slide when -slide_ms is
// below -size_ms, or are sessions with -gap_ms), and a late message for each click that
// arrived after its window closed.  lib_agg counts and decides when a window closes.
// Every output record is a function of the clicks in stream order, because lib_agg's clock
// comes from the clicks' timestamps and nothing here reads the wall clock.  So a restart
// from a checkpoint writes the same records at the same positions as an uninterrupted run,
// and two copies of the reader could co-append one output stream.
// The program runs as a native-api userproc, like samp_ckpt, and lib_x2cli's checkpoint
// sequence reaches it as three hooks: restore one state record, read one input record, and
// publish the state a checkpoint asks for.  The state is the clock (latest event time read
// and the floor sequencing raised) and every pane still held, fired or not.

#include "include/algo.h"
#include "include/samp_agg.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"
#include "include/lib_agg.h"

// Publish PANE as one record of the snapshot being written.
static void PublishPane(lib_agg::FPane &pane) {
    algo::ByteAry out;
    samp_agg::SampAggPaneMsg_FmtByteAry(out, pane.key.start, lib_agg::FiredQ(pane), lib_agg::GetPaneEnd(pane), pane.count, pane.sum, pane.key.group);
    lib_x2cli::CkptPublishSnap((ams::MsgHeader*)out.ary_elems);
}

// h_ckpt_reset hook: empty the aggregation at the start of a resume, so the snapshot is
// restored into nothing.
static void CkptResetCb(samp_agg::FDb &db, lib_x2cli::FCkpt &) {
    lib_agg::ClearAgg(*db.p_agg);
}

// h_ckpt_state hook: restore one record of the snapshot, the latest event time or a pane.
static void CkptStateCb(samp_agg::FDb &db, ams::MsgHeader &msg) {
    lib_agg::FAgg &agg = *db.p_agg;
    ams::SampAggClockMsg *clock = ams::SampAggClockMsg_Castdown(msg);
    ams::SampAggPaneMsg *pane = ams::SampAggPaneMsg_Castdown(msg);
    if (clock) {
        lib_agg::RestoreClock(agg, clock->max_event_time, clock->clock_floor);
    } else if (pane) {
        lib_agg::Panekey key;
        key.start = pane->start;
        key.group = ams::page_Getary(*pane);
        lib_agg::Panestate state(pane->fired ? lib_agg_Panestate_fired : lib_agg_Panestate_open);
        lib_agg::RestorePane(agg, key, pane->end, state, pane->count, pane->sum);
    }
}

// h_ckpt_snap hook: write the reader's state as the checkpoint's snapshot.  The fire list
// is empty here because every input is settled before the next is read.
static void SnapCb(samp_agg::FDb &db, lib_x2cli::FCkptstream &) {
    lib_agg::FAgg &agg = *db.p_agg;
    algo::ByteAry out;
    samp_agg::SampAggClockMsg_FmtByteAry(out, agg.max_event_time, agg.clock_floor);
    lib_x2cli::CkptPublishSnap((ams::MsgHeader*)out.ary_elems);
    ind_beg(lib_agg::agg_bh_open_curs, pane, agg) {
        PublishPane(pane);
    }ind_end;
    ind_beg(lib_agg::agg_bh_fired_curs, pane, agg) {
        PublishPane(pane);
    }ind_end;
    prlog("samp_agg.ckpt"
          <<Keyval("max_event_time", agg.max_event_time)
          <<Keyval("clock_floor", agg.clock_floor)
          <<Keyval("npane", lib_agg::ind_pane_N(agg)));
}

// h_ckpt_input hook: read one record and emit what it caused.
//
// With -delay_ms every record moves the clock first: a record sequenced at T says no later
// click is stamped below T less the delay, and a time marker says only that.  So the clock
// moves while clicks stop, which closes the last window of a page that went quiet.
//
// A click too late for its window is emitted as a late message.  Then every window the
// record fired is emitted in firing order: windows the clock just passed, or the click's
// own window firing again within the allowed lateness.
//
// A checkpoint every ckpt_every records is counted by the input position the checkpoint
// library keeps, so it falls at the same record in every run.
static void CkptInputCb(samp_agg::FDb &db, ams::MsgHeader &msg) {
    ams::SampAggClickMsg *click = ams::SampAggClickMsg_Castdown(msg);
    lib_agg::FAgg &agg = *db.p_agg;
    if (db.cmdline.delay_ms > 0) {
        lib_agg::AdvanceClock(agg, lib_x2cli::_db.c_ckpt->seq_time - algo::UnDiffMsecs(db.cmdline.delay_ms));
    }
    if (click) {
        algo::strptr page = ams::page_Getary(*click);
        if (!lib_agg::AddRecord(agg, page, click->time, 1)) {
            algo::ByteAry out;
            samp_agg::SampAggLateMsg_FmtByteAry(out, click->time, page);
            lib_x2cli::CkptEmit(samp_agg::_db.c_out, (ams::MsgHeader*)out.ary_elems);
        }
    }
    ind_beg(lib_agg::agg_zd_fire_curs, pane, agg) {
        algo::ByteAry out;
        samp_agg::SampAggWindowMsg_FmtByteAry(out, pane.key.start, lib_agg::GetPaneEnd(pane), pane.count, pane.key.group);
        lib_x2cli::CkptEmit(samp_agg::_db.c_out, (ams::MsgHeader*)out.ary_elems);
    }ind_end;
    lib_agg::Settle(agg);
    u32 every = db.cmdline.ckpt_every;
    u64 pos = lib_x2cli::_db.c_ckpt->c_cur->resume.value;
    if (every > 0 && pos % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// h_auth_ok hook: resume, which for a checkpointed client is one call.
static void AuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Userproc entry point: create the aggregation from the command line, declare the reader's
// streams, bring up the native-api client, and let MainLoop drive the sequence until killed.
void samp_agg::Main() {
    command::samp_agg &cmd = _db.cmdline;
    u32 slide_ms = cmd.slide_ms ? cmd.slide_ms : cmd.size_ms;
    algo::UnDiff bound = algo::UnDiffMsecs(cmd.bound_ms);
    algo::UnDiff lateness = algo::UnDiffMsecs(cmd.lateness_ms);
    _db.p_agg = cmd.gap_ms
        ? &lib_agg::CreateSessionAgg("clicks", algo::UnDiffMsecs(cmd.gap_ms), bound, lateness)
        : &lib_agg::CreateAgg("clicks", algo::UnDiffMsecs(cmd.size_ms), algo::UnDiffMsecs(slide_ms), bound, lateness);
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_agg";
    lib_x2cli::_db.cmdline.quiet = true;
    lib_x2cli::_db.cmdline.conn_max_retry = cmd.conn_max_retry;
    lib_x2cli::_db.cmdline.conn_backoff = cmd.conn_backoff;
    // a reader started outside a userproc names its login, because its cut's seals need a principal
    lib_x2cli::SetCred(cmd.user, cmd.r, cmd.token);
    lib_x2cli::CkptInit(cmd.cut, cmd.snap);
    samp_agg::_db.c_out = ch_N(cmd.out) > 0 ? &lib_x2cli::CkptAddOutput(cmd.out) : NULL;
    lib_x2cli::CkptAddInput(cmd.in);
    lib_x2cli::h_ckpt_reset_Set2(_db, CkptResetCb);
    lib_x2cli::h_ckpt_state_Set2(_db, CkptStateCb);
    lib_x2cli::h_ckpt_input_Set2(_db, CkptInputCb);
    lib_x2cli::h_ckpt_snap_Set2(_db, SnapCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(cmd.proc);
    lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    samp_agg::MainLoop();
}
