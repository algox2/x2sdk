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
// Source: cpp/x2bench/worker.cpp
//
// The worker moves one test's traffic as the orchestrator directs it on
// cmd_stream.  Every impl of the worker repeats this part, so it decides nothing
// the orchestrator can decide.  An `open` names the worker's streams, the message
// size and the pace; the worker closes every stream it held, opens the named ones
// through lib_x2cli, and answers `ready` with each stream's eof.  A `begin` names
// every count of one batch: messages per write stream, messages per follow reader,
// and the exact range of each other reader.  The worker moves those counts, syncs
// its writes, and answers with `report.x2bench`.  One FTraf holds one stream.  A
// writer sends from the send step (cd_traf_send_Step); a reader's records arrive
// through OnTrafRecord.  A relay releases one write onto its outputs per read.

#include "include/algo.h"
#include "include/x2bench.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// -----------------------------------------------------------------------------
// Seconds until PACE next allows a message, drawn fresh at NOW so a late send's
// jitter never accumulates into drift.  steady and poisson keep no memory between
// calls; onoff's phase is a function of elapsed time; opra's bursts are a renewal
// process whose progress lives on PACE itself (bursting, burst_beg, phase_end) and
// moves here as each phase ends.
double x2bench::NextInterval(x2bench::Pace &pace, algo::SchedTime now) {
    double secs = 1.0 / double_Max(pace.rate, 1e-9);
    if (pace.shape == atfdb_Benchprofile_shape_poisson) {
        double u = double_Max(algo::double_WeakRandom(1.0), 1e-12);
        secs = -log(u) / double_Max(pace.rate, 1e-9);
    } else if (pace.shape == atfdb_Benchprofile_shape_onoff) {
        double elapsed = algo::ElapsedSecs(pace.phase_beg, now);
        double phase   = pace.period > 0 ? fmod(elapsed, pace.period) : 0;
        double on_dur  = pace.duty * pace.period;
        double quiet_rate = pace.quiet * pace.rate;
        if (phase < on_dur) {
            secs = 1.0 / double_Max(pace.peak, 1e-9);
        } else if (quiet_rate > 0) {
            secs = 1.0 / quiet_rate;
        } else {
            // a quiet floor of exactly zero waits out the silence left
            secs = double_Max(pace.period - phase, 1e-9);
        }
    } else if (pace.shape == atfdb_Benchprofile_shape_opra) {
        if (now.value >= pace.phase_end.value) {
            pace.bursting = !pace.bursting;
            if (pace.bursting) {
                double dur = double_Max(pace.period * pace.duty, 1e-6) * (0.5 + algo::double_WeakRandom(1.0));
                pace.burst_beg = now;
                pace.phase_end = now + algo::ToSchedTime(dur);
            } else {
                double mean_gap = double_Max(pace.period * (1.0 - pace.duty), 1e-6);
                double u = double_Max(algo::double_WeakRandom(1.0), 1e-12);
                pace.phase_end = now + algo::ToSchedTime(-log(u) * mean_gap);
            }
        }
        double quiet_rate = pace.quiet * pace.rate;
        if (pace.bursting) {
            double span     = algo::ElapsedSecs(pace.burst_beg, pace.phase_end);
            double progress = span > 0 ? double_Min(algo::ElapsedSecs(pace.burst_beg, now) / span, 1.0) : 1.0;
            secs = 1.0 / double_Max(pace.peak * (1.0 - (1.0 - pace.decay) * progress), 1e-9);
        } else if (quiet_rate > 0) {
            secs = 1.0 / quiet_rate;
        } else {
            // the silent floor waits exactly to the burst already scheduled
            secs = double_Max(algo::ElapsedSecs(now, pace.phase_end), 1e-9);
        }
    }
    return secs;
}

// Return the deadline after PREV for a schedule paced by PACE, as of NOW.  The
// next deadline is measured from the previous one, so the schedule holds its pace
// whatever the wake latency.  A deadline measured from the wake would add the
// latency (tens to hundreds of microseconds) to every interval: 50K msg/s over
// twenty trafs, 400us apart, read 25K on a loaded host.  A late wake instead finds
// the next deadline near and sends what the pass owes until the schedule is ahead
// of the clock.  The debt is bounded at 10ms, so a hold of a full out buffer or a
// batch barrier is not repaid as one burst; past the bound the schedule restarts
// from NOW.
algo::SchedTime x2bench::PaceNextDeadline(x2bench::Pace &pace, algo::SchedTime prev, algo::SchedTime now) {
    algo::SchedTime base = prev;
    if (base.value + algo::ToSchedTime(0.010).value < now.value) {
        base = now;
    }
    return base + algo::ToSchedTime(NextInterval(pace, now));
}

// True when PACE sits in a silent phase at NOW: an onoff profile between its on
// phases, or an opra profile between bursts, with a quiet floor of exactly zero.
// A profile with a nonzero floor is never silent, and steady and poisson have no
// phases.  A schedule may carry debt and a traf wakes late, so a message owed by a
// deadline in an on phase could land in the silence the profile promised; a send
// is gated on this test as well as the deadline, and the caller forfeits the owed
// message and moves the deadline to the phase end.
bool x2bench::PaceSilentQ(x2bench::Pace &pace, algo::SchedTime now) {
    bool ret = false;
    if (pace.rate > 0 && pace.quiet * pace.rate <= 0) {
        if (pace.shape == atfdb_Benchprofile_shape_onoff) {
            double elapsed = algo::ElapsedSecs(pace.phase_beg, now);
            double phase   = pace.period > 0 ? fmod(elapsed, pace.period) : 0;
            ret = phase >= pace.duty * pace.period;
        } else if (pace.shape == atfdb_Benchprofile_shape_opra) {
            ret = !pace.bursting && now.value < pace.phase_end.value;
        }
    }
    return ret;
}

// Move PACE's deadline NEXT_SEND to the end of the silent phase NOW sits in,
// forfeiting the message the passed deadline owed, when the phase is silent
// (PaceSilentQ); leave it alone otherwise.  Return whether a message was
// forfeited, so both send paths count the same event.
bool x2bench::PaceForfeitSilent(x2bench::Pace &pace, algo::SchedTime &next_send, algo::SchedTime now) {
    bool ret = next_send.value <= now.value && PaceSilentQ(pace, now);
    if (ret) {
        next_send = now + algo::ToSchedTime(NextInterval(pace, now));
        x2bench::_db.n_pace_forfeit++;
        verblog("x2bench.pace_forfeit" << Keyval("n", x2bench::_db.n_pace_forfeit)
                << Keyval("phase_end_in", algo::ElapsedSecs(now, next_send)));
    }
    return ret;
}

// -----------------------------------------------------------------------------
// Return the wire bytes of one publish: the Seqmsg, or under -ack the UGPubMsg,
// then its TrafMsg and Record headers, and the payload.
static u32 GetPubBytes() {
    u32 head = x2bench::_db.cmdline.ack ? u32(sizeof(x2::UGPubMsg)) : u32(sizeof(x2::Seqmsg));
    return u32(head + sizeof(x2::TrafMsg) + sizeof(x2::RawMsg) + x2bench::_db.msg_size);
}

// Return the connection TRAF's stream goes out on: the one held by the gateway the
// library placed the stream on.  NULL while that gateway has no authenticated
// connection or the stream is not open on it; the re-open's answer ends that wait
// (TrafBind).
static lib_x2cli::FConn *TrafConn(x2bench::FTraf &traf) {
    return lib_x2cli::StreamConn(traf.pub_id.stream_id);
}

// True while CONN cannot take another publish: its unflushed out bytes exceed
// 4MB, or there is no connection.  The connection's outflow drain resumes the
// writers it held (x2bench::WorkerOutflow).
static bool OutFullQ(lib_x2cli::FConn *conn) {
    return !conn || lib_x2cli::out_N(*conn) > (1<<22);
}

// True while the gateway has not granted CONN, the connection TRAF publishes on,
// room for another publish to TRAF's partition (lib_x2cli::PubRoomQ).  Several
// trafs share a connection across partitions, and a traf sending past a held
// partition's grant would fill the out buffer and stall every traf on the
// connection.  So the traf waits at its grant and the others keep sending.  A
// worker without flow control (-pubcredit:N) holds no grant and never waits here.
static bool CreditFullQ(lib_x2cli::FConn *conn, x2bench::FTraf &traf) {
    return conn && !lib_x2cli::PubRoomQ(*conn, traf.pub_id.stream_id, GetPubBytes());
}

// True while TRAF is paced and its next scheduled send lies in the future.  Pacing
// offers a shape and a rate as the load under test and asks nothing of the
// platform's state; whether the platform keeps up is what the run measures.
static bool PaceFullQ(x2bench::FTraf &traf) {
    return traf.pace.rate > 0 && traf.next_send.value > algo::CurrSchedTime().value;
}

// -----------------------------------------------------------------------------
// Fill the payload every publish of the current test carries: MSG_SIZE bytes of a
// letter pattern, built once per open so a publish copies it.  The pattern keeps a
// compressing store from reading the records as free.
static void BuildPayload(u32 msg_size) {
    ary_RemoveAll(x2bench::_db.payload);
    algo::aryptr<u8> bytes = ary_AllocN(x2bench::_db.payload, msg_size);
    for (u32 i = 0; i < msg_size; i++) {
        bytes.elems[i] = u8('a' + (i % 26));
    }
}

// Publish one TrafMsg{Record{payload}} of TRAF on CONN, the connection its stream
// goes out on, which the caller found to have room.  The message is a bare Seqmsg
// at the next seq of the traf's write handle, so the gateway rejects a duplicate or
// a gap.  Under -ack it is a UGPubMsg on the same handle, which the gateway answers
// with a GUAckMsg once the appender placed it; the batch then owes one ack
// (n_ack_pending).  The TrafMsg carries the send time, by which a live-edge reader
// times the message.  The message is built in place in the reused _db.msgbuf, and
// the lengths are fixed bottom-up once the payload is in.  PubWrite counts the
// publish against the pubcredit and refuses it once the client holds no write role
// on the stream; a refused publish owes no ack and still counts, so the traf
// reaches the end of its batch.
static void PubOne(lib_x2cli::FConn &conn, x2bench::FTraf &traf) {
    algo::ByteAry &buf = x2bench::_db.msgbuf;
    ary_RemoveAll(buf);
    ary_Reserve(buf, i64(GetPubBytes()));
    algo::UnTime now = algo::CurrUnTime();
    x2::Traftime tt;
    tt.x2traf = now;
    bool ack = x2bench::_db.cmdline.ack;
    x2::SeqmsgId id = ack ? traf.pub_id : lib_x2cli::Postincr(traf.pub_id);
    // the reserve above keeps every header pointer valid while the next appends
    x2::UGPubMsg *ugpub  = NULL;
    x2::Seqmsg   *seqmsg = NULL;
    if (ack) {
        ugpub = x2::UGPubMsg_FmtAlloc(ary_GetAllocAppend(buf), lib_ams::_db.proc_id, x2bench::NextRequestId(), id.stream_id, now, algo::memptr());
    } else {
        seqmsg = x2::Seqmsg_FmtAlloc(ary_GetAllocAppend(buf), id.stream_id, id.seq, lib_ams::_db.proc_id, now, NULL);
    }
    x2::TrafMsg *trafmsg = x2::TrafMsg_FmtAlloc(ary_GetAllocAppend(buf), traf.sid, lib_ams::_db.proc_id, traf.next_seq++, traf.tot_bytes + x2bench::_db.msg_size, tt, NULL);
    x2::RawMsg  *record  = x2::RawMsg_FmtAlloc(ary_GetAllocAppend(buf), algo::memptr());
    ary_Addary(buf, ary_Getary(x2bench::_db.payload));
    record->length  = u32(sizeof(x2::RawMsg) + x2bench::_db.msg_size);
    trafmsg->length = u32(sizeof(x2::TrafMsg) + record->length);
    if (ugpub) {
        ugpub->length = u32(ary_N(buf));
    } else {
        seqmsg->length = u32(ary_N(buf));
    }
    bool written = lib_x2cli::PubWrite(conn, id.stream_id, ary_Getary(buf));
    if (x2bench::FBatch *batch = ack && written ? x2bench::zd_batch_First() : NULL) {
        batch->n_ack_pending++;
    }
    traf.tot_msgs++;
    traf.tot_bytes += x2bench::_db.msg_size;
    if (traf.pace.rate > 0) {
        traf.next_send = x2bench::PaceNextDeadline(traf.pace, traf.next_send, algo::CurrSchedTime());
    }
}

// -----------------------------------------------------------------------------
// Writer TRAF's th_pace deadline passed: rejoin the send list.
static void TrafPaceExpire(x2bench::FTraf &traf) {
    x2bench::cd_traf_send_Insert(traf);
}

// Reader TRAF's th_pace deadline passed: fetch what its pace owes now.
static void ReadPaceExpire(x2bench::FTraf &traf) {
    x2bench::FetchPaced(traf);
}

// Park TRAF until its pace deadline: arm th_pace for the remaining wait, and when
// it fires let a writer rejoin the send list, or a reader fetch what it is owed.
// The platform's timer heap then sleeps this worker to the deadline instead of a
// step re-checking the pace every pass.  ThScheduleIn re-arms unconditionally, so
// a second call on a parked traf moves nothing.  The park is never shorter than a
// millisecond, because a wake costs a timer expiry, a pass and a socket write: 40
// publishers offering 500K msg/s (80us apart per traf) saturated two four-core
// hosts at 170K, where the same hosts publish 800K unpaced.  A millisecond park
// lets the schedule fall behind, and the wake sends every message owed in one pass
// (PubOne measures each deadline from the last), so the load stays the offered
// rate.
static void ArmTrafPace(x2bench::FTraf &traf) {
    algo::SchedTime now   = algo::CurrSchedTime();
    algo::SchedTime delay = traf.next_send.value > now.value ? traf.next_send - now : algo::SchedTime();
    algo::SchedTime quantum = algo::ToSchedTime(0.001);
    if (delay.value < quantum.value) {
        delay = quantum;
    }
    algo_lib::hook_Set1(traf.th_pace, traf, traf.write ? TrafPaceExpire : ReadPaceExpire);
    algo_lib::ThScheduleIn(traf.th_pace, delay);
}

// -----------------------------------------------------------------------------
// Ask for the answer that says writer TRAF's publishes reached the sequencer, once
// TRAF has sent its batch.  A native writer syncs its stream through the library,
// which holds the sync across a re-open, and the batch is reported once every
// GUSyncMsg arrives, so throughput is measured to the sequencer and not the out
// buffer.  An acked writer needs no sync, since its acks say the same, and a nats
// writer's client has already waited for its publish mode.  A writer that sent
// nothing confirms nothing.
static void SyncTraf(x2bench::FTraf &traf) {
    x2bench::FBatch *batch = x2bench::zd_batch_First();
    bool sync = batch && traf.tot_msgs > 0 && !x2bench::_db.cmdline.ack && !x2bench::FacadeNetprotoQ();
    if (sync && lib_x2cli::Sync(traf.pub_id.stream_id)) {
        batch->n_sync_pending++;
    }
}

// Return the key of the wait that ends when CONN, the connection a writer sends
// on, can take the writer's next publish.  With CREDIT the wait is for a raised
// pubcredit on the partition of STREAM_ID, which the gateway grants per
// connection and partition.  Without it the wait is for CONN's out buffer to
// drain.  A NULL CONN keys the wait that the stream's re-open ends (TrafBind).
static x2bench::Trafwaitkey GetTrafwaitKey(lib_x2cli::FConn *conn, x2::StreamId stream_id, bool credit) {
    x2bench::Trafwaitkey ret;
    if (conn) {
        ret.conn = conn->conn;
    }
    if (credit) {
        ret.part = x2::PartOf(stream_id);
    }
    return ret;
}

// TRUE when WAIT is a wait for pubcredit; FALSE when it is a wait for an out
// buffer to drain.
static bool TrafwaitCreditQ(x2bench::FTrafwait &wait) {
    return x2::IdPresentQ(wait.trafwait.part);
}

// Park writer TRAF off the send list for want of pubcredit (CREDIT) or of
// out-buffer room, and start timing the park.  A writer's batch time mixes the
// platform holding it back and the writer itself being slow, and only the first
// says anything about the platform's fairness, so the time parked on credit or
// room is counted apart; a pace park is the writer's own schedule.  The out buffer
// also fills when TCP stalls on a lost segment, so that cause keeps its own sum.
static void TrafBlock(x2bench::FTraf &traf, bool credit) {
    x2bench::FTrafwait &wait = x2bench::ind_trafwait_GetOrCreate(GetTrafwaitKey(TrafConn(traf), traf.pub_id.stream_id, credit));
    traf.block_beg = algo::CurrUnTime();
    traf.p_trafwait = &wait;
    x2bench::cd_traf_send_Remove(traf);
    x2bench::zd_traf_Insert(wait, traf);
}

// End writer TRAF's park, if it is parked, and add its length to the sum of its
// cause.  The send step calls this on every traf it visits, so the park ends where
// sending resumes whichever waker returned the traf.
static void TrafUnblock(x2bench::FTraf &traf) {
    if (x2bench::FTrafwait *wait = traf.p_trafwait) {
        double sec = algo::ToSecs(algo::CurrUnTime() - traf.block_beg);
        if (TrafwaitCreditQ(*wait)) {
            traf.wait_credit += sec;
        } else {
            traf.wait_out += sec;
        }
        x2bench::zd_traf_Remove(*wait, traf);
        traf.p_trafwait = NULL;
        if (x2bench::zd_traf_EmptyQ(*wait)) {
            x2bench::trafwait_Delete(*wait);
        }
    }
}

// Return the writers parked on the wait KEY names to the send list.  Each one
// leaves the wait when the send step visits it, and one that still cannot send
// parks again there.  The cost is the writers on that one wait.
static void TrafwaitWake(const x2bench::Trafwaitkey &key) {
    if (x2bench::FTrafwait *wait = x2bench::ind_trafwait_Find(key)) {
        ind_beg(x2bench::trafwait_zd_traf_curs, traf, *wait) {
            x2bench::cd_traf_send_Insert(traf);
        }ind_end;
    }
}

// A connection CONN flushed its out buffer.  Once it is back under the cap, the
// writers parked on its room resume.  The hook fires after every flush, so writers
// parked elsewhere stay.
void x2bench::WorkerOutflow(lib_x2cli::FConn &conn) {
    if (!OutFullQ(&conn)) {
        TrafwaitWake(GetTrafwaitKey(&conn, x2::StreamId(), false));
    }
}

// A raised pubcredit limit MSG ends the wait of the writers parked on credit.  The
// library has taken the limit, and a traf that still does not fit parks again on
// the next pass.
void x2bench::In_GUPubcreditMsg(x2::GUPubcreditMsg &msg) {
    TrafwaitWake(GetTrafwaitKey(lib_x2cli::_db.cur_conn, msg.stream_id, true));
}

// -----------------------------------------------------------------------------
// Scheduler step (fstep:x2bench.FDb.cd_traf_send): visit each writer on the send
// list once, send up to 100 of its released messages, and judge it.  A traf that
// sent its batch is synced and retired; one that sent all its released reads (a
// relay's output) waits for the next read; one paced ahead of its deadline parks on
// its own timer; one whose connection is full or gone, or whose partition has no
// credit, parks until a waker returns it.  Each traf is judged by its own
// connection, so a full connection to one gateway holds up only the streams placed
// there.  The list rotates, so removing the visited traf leaves the walk intact.
void x2bench::cd_traf_send_Step() {
    u32 n = u32(cd_traf_send_N());
    u64 spent = 0;
    for (u32 i = 0; i < n && spent < (1<<20); i++) {
        x2bench::FTraf &traf = *cd_traf_send_RotateFirst();
        TrafUnblock(traf);
        if (traf.pace.rate > 0) {
            // a deadline that fell due in an on phase, woken in the silence after it, is
            // forfeited and not sent
            x2bench::PaceForfeitSilent(traf.pace, traf.next_send, algo::CurrSchedTime());
        }
        lib_x2cli::FConn *conn = TrafConn(traf);
        for (u32 j = 0; j < x2bench::_db.run && traf.tot_msgs < traf.nsend && !OutFullQ(conn) && !CreditFullQ(conn, traf) && !PaceFullQ(traf); j++) {
            PubOne(*conn, traf);
            spent += GetPubBytes();
        }
        if (traf.tot_msgs >= traf.max_msgs) {
            SyncTraf(traf);
            cd_traf_send_Remove(traf);
            zd_traf_active_Remove(traf);
        } else if (traf.tot_msgs >= traf.nsend) {
            cd_traf_send_Remove(traf);
        } else if (PaceFullQ(traf)) {
            ArmTrafPace(traf);
            cd_traf_send_Remove(traf);
        } else if (OutFullQ(conn)) {
            TrafBlock(traf, false);
        } else if (CreditFullQ(conn, traf)) {
            lib_x2cli::PubStall(*conn, traf.pub_id.stream_id);
            TrafBlock(traf, true);
        }
    }
    MaybeEmitReport();
}

// -----------------------------------------------------------------------------
// Return the gateways this worker's streams are on, each named once, as a
// comma-separated list: where placement put them.
static tempstr GetTrafGw() {
    tempstr ret;
    algo::ListSep ls(",");
    ind_beg(x2bench::_db_zd_traf_curs, traf, x2bench::_db) {
        lib_x2cli::FConn *conn = TrafConn(traf);
        tempstr gw;
        if (conn) {
            gw << conn->gw_id;
        }
        if (conn && algo::FindStr(ret, gw) < 0) {
            ret << ls << gw;
        }
    }ind_end;
    return ret;
}

// Publish this worker's report of BATCH on cmd_stream: the counts and bytes it
// wrote and read, its own begin and end times, the rejects and acks, the time its
// writers waited on the platform, and the latency of its live reads.
void x2bench::EmitReport(x2bench::FBatch &batch) {
    report::x2bench rep;
    rep.batch    = batch.batch_no;
    rep.gw       = GetTrafGw();
    rep.attach   = x2bench::_db.cmdline.attach;
    rep.time     = algo::CurrUnTime();
    rep.tbeg     = batch.start_time;
    rep.n_reject = batch.n_reject;
    rep.n_ack    = batch.n_ack;
    rep.n_ack_lost = batch.n_ack_lost;
    rep.reason   = batch.reason;
    // Each side sums its streams, and the waits are each write stream's mean, so a
    // worker writing four streams reports a time on the scale of its batch.
    u32 nwrite = 0;
    double dur_sec = 0;
    ind_beg(x2bench::_db_zd_traf_curs, traf, x2bench::_db) {
        if (traf.write) {
            rep.pub_msgs    += traf.tot_msgs;
            rep.pub_bytes   += traf.tot_bytes;
            rep.wait_credit += traf.wait_credit;
            rep.wait_out    += traf.wait_out;
            nwrite++;
        } else {
            rep.sub_msgs  += traf.tot_msgs;
            rep.sub_bytes += traf.tot_bytes;
        }
        dur_sec = double_Max(traf.dur_sec, dur_sec);
    }ind_end;
    if (nwrite > 0) {
        rep.wait_credit /= nwrite;
        rep.wait_out    /= nwrite;
    }
    rep.role = x2bench::_db.echo ? "echo" : nwrite > 0 ? "pub" : "sub";
    // A nats batch is moved by clients that each measure their window.  The worker's
    // clock also counts process startup, so report the longest window a client measured.
    if (dur_sec > 0) {
        rep.tbeg = rep.time - algo::UnDiffSecs(dur_sec);
    }
    rep.elapsed = algo::ToSecs(rep.time - rep.tbeg);
    // Closing the histogram's window freezes its summary.  A batch that timed nothing
    // reports none, since the frozen summary is then the last batch's.
    lib_ams::FLathist &lat = *x2bench::_db.c_lathist_read;
    u64 ntimed = lat.n_sample;
    lib_ams::LathistSnapshot(lat);
    if (ntimed > 0) {
        report::lathist lathist = lib_ams::GetLathistReport(lat);
        rep.lat_nmsg      = ntimed;
        rep.lat_p50_usec  = lathist.p50_usec;
        rep.lat_p99_usec  = lathist.p99_usec;
        rep.lat_p999_usec = lathist.p999_usec;
        rep.lat_max_usec  = lathist.max_usec;
    }
    rep.lat_nneg = batch.lat_nneg;
    x2bench::BusPublishLine(tempstr() << x2bench::_db.cmdline.wname << " " << rep);
}

// True when BATCH has nothing left to wait for but its acks: every traf has
// moved its count and every stream sync is answered.
bool x2bench::OwesOnlyAcksQ(x2bench::FBatch &batch) {
    return zd_traf_active_N() == 0 && batch.n_sync_pending == 0;
}

// Delete BATCH, and the ack-wait deadline armed for it (th_ack_wait), so a batch
// that replaces it starts with no timer of the one before.
void x2bench::BatchDelete(x2bench::FBatch &batch) {
    algo_lib::bh_timehook_Remove(_db.th_ack_wait);
    batch_Delete(batch);
}

// Arm th_ack_wait, or push it back, to the gateway's deadline for an answer plus a
// margin.  x2gw answers every acked publish within that deadline
// (_db.ack_deadline, read once at startup), so a longer silence means no answer is
// coming on any connection still up.
void x2bench::AckWaitArm() {
    hook_Set0(_db.th_ack_wait, x2bench::AckWaitTimeout);
    algo_lib::ThScheduleIn(_db.th_ack_wait, algo::ToSchedTime(_db.ack_deadline + 5.0));
}

// Report the open batch once it owes nothing: every traf has moved its count, every
// sync is answered and every acked publish is settled.  The FBatch record is the
// batch, so reporting deletes it, and the next call waits for the next begin.  The
// gateway answers each acked publish once, on the connection it came in on, with an
// ack, a reject or Request_timeout at its own deadline.  A publish whose
// connection dropped is never answered, and the library reports a drop only for
// the control connection while a placement connection under a gw: policy carries
// publishes too.  So a batch that owes only acks arms th_ack_wait, and each ack
// pushes it back.  When it fires, the gateway's deadline has passed and every ack
// still owed is lost (AckWaitTimeout).  An ack and that timer end the wait,
// whichever connection dropped.
void x2bench::MaybeEmitReport() {
    x2bench::FBatch *batch = zd_batch_First();
    bool rest = batch && x2bench::OwesOnlyAcksQ(*batch);
    if (rest && batch->n_ack_pending == 0) {
        EmitReport(*batch);
        x2bench::BatchDelete(*batch);
        x2bench::SetSessionBound();
    } else if (rest && !algo_lib::bh_timehook_InBheapQ(_db.th_ack_wait)) {
        x2bench::AckWaitArm();
    }
}

// th_ack_wait fired: the batch has owed only acks for longer than the gateway
// takes to answer one, so the connection each went out on is gone.  Move them to
// n_ack_lost, which the report carries and the orchestrator fails the batch on, and
// release the report.
void x2bench::AckWaitTimeout() {
    x2bench::FBatch *batch = zd_batch_First();
    if (batch && x2bench::OwesOnlyAcksQ(*batch)) {
        if (batch->n_ack_pending > 0) {
            prlog("x2bench.ack_lost"
                  <<Keyval("batch", batch->batch_no)
                  <<Keyval("n_ack_lost", batch->n_ack_pending)
                  <<Keyval("comment", "no answer within the gateway's deadline: the connection these publishes went out on dropped"));
        }
        batch->n_ack_lost   += batch->n_ack_pending;
        batch->n_ack_pending = 0;
        x2bench::MaybeEmitReport();
    }
}

// GUSyncMsg MSG confirms that one synced stream's publishes reached the txn.
void x2bench::In_GUSyncMsg(x2::GUSyncMsg &msg) {
    verblog("in " << msg);
    x2bench::FBatch *batch = zd_batch_First();
    if (batch && batch->n_sync_pending > 0) {
        batch->n_sync_pending--;
    }
    MaybeEmitReport();
}

// -----------------------------------------------------------------------------
// Record ID as the request id of the read that reader TRAF has out, or no read out
// when ID is empty.  The traf is found by that id (ind_traf_fetch) while the read
// is out, since a read's end names its request alone (FetchEnd).
static void SetFetchRid(x2bench::FTraf &traf, x2::RequestId id) {
    x2bench::ind_traf_fetch_Remove(traf);
    traf.fetch_rid = id;
    if (id != x2::RequestId()) {
        x2bench::ind_traf_fetch_InsertMaybe(traf);
    }
}

// Fetch the part of reader TRAF's batch that it has released and not read: from
// read_beg plus what it read, to read_beg plus nfetch.  The library carries the
// read: it goes out once the stream is open, and again from the position consumed
// whenever the stream re-opens.  A stream carries one read, so while TRAF's last
// read is out the fetch waits for that read's end (FetchEnd), which calls here
// again.
static void FetchTraf(x2bench::FTraf &traf) {
    u64 beg = traf.read_beg.value + traf.tot_msgs;
    u64 end = traf.read_beg.value + traf.nfetch;
    if (beg < end && traf.fetch_rid == x2::RequestId()) {
        x2::FetchFlags flags;
        x2::acklevel_Set(flags,(u8)x2bench::_db.cmdline.acklevel);
        x2::RequestId id = x2bench::NextRequestId();
        SetFetchRid(traf, lib_x2cli::Fetch(id, traf.sid, beg, end, flags) ? id : x2::RequestId());
    }
}

// Fetch what reader TRAF's pace owes by now, and park TRAF on its pace timer while
// it owes nothing yet and its batch has more to read.  While an earlier read of
// TRAF is out, wait for its end (FetchEnd).  A gateway delivers a fetched range as
// fast as it can, so a reader that fetched its whole batch at once would read at
// the platform's speed.  A paced reader fetches one message per deadline that has
// passed, measured as a writer measures them (PaceNextDeadline), once its last
// fetch has arrived.
void x2bench::FetchPaced(x2bench::FTraf &traf) {
    algo::SchedTime now = algo::CurrSchedTime();
    if (traf.fetch_rid == x2::RequestId() && traf.tot_msgs >= traf.nfetch && traf.nfetch < traf.max_msgs) {
        x2bench::PaceForfeitSilent(traf.pace, traf.next_send, now);
        u64 owe = 0;
        while (traf.nfetch + owe < traf.max_msgs && traf.next_send.value <= now.value) {
            traf.next_send = x2bench::PaceNextDeadline(traf.pace, traf.next_send, now);
            owe++;
        }
        traf.nfetch += owe;
        if (owe > 0) {
            FetchTraf(traf);
        } else {
            ArmTrafPace(traf);
        }
    }
}

// The read REQUEST_ID ended.  The reader whose read it was fetches what it owes
// next: a paced reader what its pace has released, an unpaced one what a begin
// released while the read was out.
void x2bench::FetchEnd(x2::RequestId request_id) {
    x2bench::FTraf *traf = x2bench::ind_traf_fetch_Find(request_id);
    if (traf) {
        SetFetchRid(*traf, x2::RequestId());
    }
    if (traf && traf->pace.rate > 0) {
        x2bench::FetchPaced(*traf);
    } else if (traf) {
        FetchTraf(*traf);
    }
}

// -----------------------------------------------------------------------------
// Close TRAF's stream and delete the traf.  A read still out is aborted first,
// because the gateway keeps a session's read past the stream's close and a later
// test on the stream would have its read refused (a stream carries one read).
// Ending the open request closes the stream on whichever gateway carries it and
// makes the library forget it, so no reconnect opens it again.  A nats traf holds
// no open; its durable consumer is named after the worker and the stream, so the
// next test's client of the same name continues it.
static void CloseTraf(x2bench::FTraf &traf) {
    if (!x2bench::FacadeNetprotoQ()) {
        if (traf.fetch_rid != x2::RequestId()) {
            lib_x2cli::FetchAbort(traf.fetch_rid, "the traf closed");
        }
        lib_x2cli::CloseOpen(traf.open_rid);
    }
    x2bench::traf_Delete(traf);
}

// Open TRAF's stream through the library: write (lane) for a writer, read for a
// reader.  The library places the stream on the gateway the policy names, and the
// answer arrives under the traf's own request id from the connection that carries
// it (TrafBind).  A nats traf opens nothing: its stream was created before the
// workers began, and its client holds nothing between batches.
static void OpenTraf(x2bench::FTraf &traf) {
    if (!x2bench::FacadeNetprotoQ()) {
        traf.open_rid = x2bench::NextRequestId();
        x2bench::ind_traf_open_InsertMaybe(traf);
        x2bench::zd_traf_open_Insert(traf);
        lib_x2cli::OpenStream(traf.open_rid, x2::Openmode(traf.write ? x2_Openmode_lane : x2_Openmode_read), 'A', traf.traf);
    }
}

// Publish `ready` once every stream of the last open has answered: the line names
// the open's generation and each stream's eof, which the orchestrator takes as the
// base of a batch-offset reader's ranges and of a source stream's backlog.  The
// pairs go out in lines of bounded size (BusLineAdd).
static void MaybeReady() {
    if (x2bench::zd_traf_open_EmptyQ()) {
        tempstr head;
        head << x2bench::_db.cmdline.wname << " ready" << Keyval("gen", x2bench::_db.open_gen);
        algo::cstring line;
        line << head;
        ind_beg(x2bench::_db_zd_traf_curs, traf, x2bench::_db) {
            x2bench::BusLineAdd(line, head, tempstr() << Keyval("stream", traf.traf) << Keyval("eof", traf.open_eof.value));
        }ind_end;
        x2bench::BusPublishLine(line);
    }
}

// Bind the answer to the open REQUEST_ID to the traf that sent it: STREAM_ID is the
// stream's handle (a write handle for a writer) and END_SEQ the stream's eof, where
// a writer's first publish lands and a follow reader starts.  Once the last open
// binds, the worker is ready.  A bound traf is answered again when the library
// re-opens its stream, after the connection came back or the stream moved to its
// placement gateway, and the answer carries the new handle.  A writer continues
// from the seq the cluster holds and, in an open batch, rejoins the send list; the
// library resends a reader's read and a writer's held sync itself.
void x2bench::TrafBind(x2::RequestId request_id, x2::StreamId stream_id, algo::SeqType end_seq) {
    x2bench::FTraf *traf = x2bench::ind_traf_open_Find(request_id);
    bool first = traf && x2bench::zd_traf_open_InLlistQ(*traf);
    if (first) {
        traf->pub_id   = x2::SeqmsgId(stream_id, end_seq);
        traf->open_eof = end_seq;
        traf->sid      = lib_x2prot::StripEphemeralId(stream_id);
        x2bench::ind_traf_sid_InsertMaybe(*traf);
        x2bench::zd_traf_open_Remove(*traf);
        MaybeReady();
    } else if (traf && traf->write) {
        traf->pub_id = x2::SeqmsgId(stream_id, end_seq);
        if (x2bench::zd_traf_active_InLlistQ(*traf) && !algo_lib::bh_timehook_InBheapQ(traf->th_pace)) {
            x2bench::cd_traf_send_Insert(*traf);
        }
    } else if (traf) {
        traf->pub_id.stream_id = stream_id;
    }
}

// -----------------------------------------------------------------------------
// Count one message of BYTES bytes read by TRAF, and end its batch at its count.  A
// relay releases one write per read onto its outputs in turn, and the send step
// sends it; an output parked on the platform keeps its park, and its waker returns
// it.
void x2bench::CountSubMsg(x2bench::FTraf &traf, u32 bytes) {
    traf.tot_msgs++;
    traf.tot_bytes += bytes;
    u32 nout = u32(x2bench::c_otraf_N());
    if (x2bench::_db.echo && nout > 0) {
        x2bench::FTraf &out = x2bench::c_otraf_qFind(x2bench::_db.echo_rr % nout);
        x2bench::_db.echo_rr++;
        out.nsend++;
        if (!out.p_trafwait) {
            x2bench::cd_traf_send_Insert(out);
        }
    }
    if (traf.tot_msgs >= traf.max_msgs) {
        zd_traf_active_Remove(traf);
        MaybeEmitReport();
    }
}

// Count the messages of record MSG, which a fetch of a bench stream delivered,
// against the reader of its stream, and time each when the reader reads at the
// live edge.  Each message is charged its own bytes and its share of the record's
// header.  A message's writer stamped it with its send time
// (TrafMsg.timestamps.x2traf), so the latency is arrival less stamp.  Both stamps
// are CLOCK_REALTIME, exact between processes on one host and carrying the clock
// offset between hosts.  A message stamped later than it arrived came from a host
// whose clock runs ahead; it is timed at zero and counted (FBatch.lat_nneg).  A
// reader of a range reads what was written earlier and is not timed.
void x2bench::OnTrafRecord(x2::Txnmsg &msg) {
    x2bench::FTraf *traf = x2bench::ind_traf_sid_Find(x2::StreamOf(msg.stream_id));
    x2bench::FBatch *batch = zd_batch_First();
    if (traf && batch && !traf->write && x2bench::zd_traf_active_InLlistQ(*traf)) {
        u32 hdr_share = u32(sizeof(x2::Txnmsg)) / lib_x2prot::TxnmsgSpan(msg);
        algo::UnTime now = algo::CurrUnTime();
        ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
            x2::TrafMsg *trafmsg = x2::TrafMsg_Castdown(payload);
            algo::UnTime sent = trafmsg ? trafmsg->timestamps.x2traf : algo::UnTime();
            bool ahead = sent.value > now.value;
            if (traf->live && sent.value != 0) {
                lib_ams::RecordLatency(*x2bench::_db.c_lathist_read, ahead ? algo::UnDiff() : now - sent);
            }
            if (traf->live && ahead) {
                batch->lat_nneg++;
            }
            x2bench::CountSubMsg(*traf, payload.length + hdr_share);
        }ind_end;
    }
}

// -----------------------------------------------------------------------------
// Replace this worker's streams with the set an `open` directive TUPLE names:
// istream keys the streams it reads, ostream keys the streams it writes, and a
// worker with both is a relay.  Every stream held is closed and every named one
// opened, so nothing of an earlier test carries over; `ready` follows once the last
// open answers (MaybeReady).  The directive also names the message size and the
// pace, which drives the reads of a worker that reads (a relay's writes follow its
// reads) and the writes otherwise.
static void OpenSet(algo::Tuple &tuple) {
    while (x2bench::FBatch *stale = x2bench::zd_batch_First()) {
        x2bench::BatchDelete(*stale);
    }
    while (x2bench::FTraf *old = x2bench::zd_traf_First()) {
        CloseTraf(*old);
    }
    x2bench::c_otraf_RemoveAll();
    x2bench::_db.pace = x2bench::Pace();
    bool has_i = false;
    bool has_o = false;
    u32 run = 0;
    ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
        if (attr.name == "msg_size") {
            x2bench::_db.msg_size = u32(algo::ParseSize(attr.value));
        } else if (attr.name == "gen") {
            x2bench::_db.open_gen = u32(algo::ParseSize(attr.value));
        } else if (attr.name == "run") {
            u32_ReadStrptrMaybe(run, attr.value);
        } else if (attr.name == "rate") {
            double_ReadStrptrMaybe(x2bench::_db.pace.rate, attr.value);
        } else if (attr.name == "shape") {
            atfdb::Benchprofile profile;
            atfdb::shape_SetStrptr(profile, attr.value, atfdb_Benchprofile_shape_steady);
            x2bench::_db.pace.shape = profile.shape;
        } else if (attr.name == "period") {
            double_ReadStrptrMaybe(x2bench::_db.pace.period, attr.value);
        } else if (attr.name == "duty") {
            double_ReadStrptrMaybe(x2bench::_db.pace.duty, attr.value);
        } else if (attr.name == "quiet") {
            double_ReadStrptrMaybe(x2bench::_db.pace.quiet, attr.value);
        } else if (attr.name == "decay") {
            double_ReadStrptrMaybe(x2bench::_db.pace.decay, attr.value);
        } else if (attr.name == "peak") {
            double_ReadStrptrMaybe(x2bench::_db.pace.peak, attr.value);
        } else if (attr.name == "istream") {
            has_i = true;
        } else if (attr.name == "ostream") {
            has_o = true;
        }
    }ind_end;
    // a line that names no run, or no positive one, runs the default of 100
    // (txt/rule/x2bench.md), as the Go and Python workers do, so no flow keeps the
    // run of the flow before it and no traf sends nothing for good
    x2bench::_db.run = run > 0 ? run : 100;
    x2bench::_db.echo = has_i && has_o;
    BuildPayload(x2bench::_db.msg_size);
    x2bench::FTraf *last_otraf = NULL;
    ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
        bool ostream = attr.name == "ostream";
        if (attr.name == "otoken" && last_otraf) {
            last_otraf->otlp_token = attr.value;  // the token of the ostream before it
        } else if (ostream || attr.name == "istream") {
            x2bench::FTraf &traf = x2bench::ind_traf_GetOrCreate(attr.value);
            last_otraf = ostream ? &traf : NULL;
            traf.write = ostream;
            if (ostream) {
                x2bench::c_otraf_Insert(traf);
            }
            if (ostream != has_i) {
                traf.pace = x2bench::_db.pace;
            }
            OpenTraf(traf);
        }
    }ind_end;
    MaybeReady();
}

// -----------------------------------------------------------------------------
// Restart TRAF's pace at the current time, so its first deadline is now and its
// shape's cycle begins with the batch.
static void RestartPace(x2bench::FTraf &traf) {
    traf.next_send      = algo::CurrSchedTime();
    traf.pace.bursting  = false;
    traf.pace.phase_end = traf.next_send;
    traf.pace.phase_beg = traf.next_send;
}

// Append the words of -client_opts to OUT, the command line of a facade client.
// x2bench reads none of them, so a benchtest row names any option of its client, and
// the client refuses one it does not know.  The caller puts the words before the
// options x2bench sets, so a client that takes the last value of an option keeps
// x2bench's endpoint, count and rate; the nats client takes its endpoint (-s) before its
// subcommand and the words, so an -s word replaces it.
void x2bench::ClientOptsAppend(algo::StringAry &out) {
    algo::CmdlineToArgv(x2bench::_db.cmdline.client_opts, out);
}

// Start TRAF's batch.  A native writer joins the send list; a reader fetches its
// count, all at once unless it is paced; a facade traf (nats, otlp) spawns the client
// that moves its count.  A traf with nothing to move leaves the batch at once.
static void ArmTraf(x2bench::FTraf &traf) {
    bool facade = x2bench::FacadeNetprotoQ();
    // an unbound traf is a worker defect: a fetch with a null id draws "Bad stream
    // identifier" from the gateway, which names neither the stream nor the worker
    vrfy(facade || x2::IdPresentQ(traf.sid), tempstr()
         <<"x2bench: traf armed before its open bound"<<Keyval("traf",traf.traf));
    x2bench::zd_traf_active_Insert(traf);
    RestartPace(traf);
    if (traf.max_msgs == 0) {
        x2bench::zd_traf_active_Remove(traf);
    } else if (facade && x2bench::NatsNetprotoQ()) {
        x2bench::NatsSpawnTraf(traf);
    } else if (facade) {
        x2bench::OtlpSpawnTraf(traf);
    } else if (traf.write) {
        x2bench::cd_traf_send_Insert(traf);
    } else if (traf.pace.rate > 0) {
        x2bench::FetchPaced(traf);
    } else {
        traf.nfetch = traf.max_msgs;
        FetchTraf(traf);
    }
}

// Begin batch BATCH_NO with the counts the `begin` directive TUPLE names: wmsgs per
// write stream, rmsgs per follow read stream, and an istream with its beg and end
// for every reader of a range.  A relay's outputs share its reads in turn, so each
// one's count is its share.  A batch the orchestrator gave up on is replaced.
static void StartBatch(u32 batch_no, algo::Tuple &tuple) {
    while (x2bench::FBatch *stale = x2bench::zd_batch_First()) {
        x2bench::BatchDelete(*stale);
    }
    x2bench::FBatch &batch = x2bench::batch_Alloc();
    batch.batch_no   = batch_no;
    batch.start_time = algo::CurrUnTime();
    vrfy(x2bench::batch_XrefMaybe(batch), algo_lib::_db.errtext);
    x2bench::SetSessionBound();
    // a message that arrived after the last batch's report belongs to no batch, so the
    // window the report will close starts empty
    lib_ams::LathistSnapshot(*x2bench::_db.c_lathist_read);
    u64 wmsgs = algo::ParseU64(algo::attr_GetString(tuple, "wmsgs"), 0);
    u64 rmsgs = algo::ParseU64(algo::attr_GetString(tuple, "rmsgs"), 0);
    ind_beg(x2bench::_db_zd_traf_curs, traf, x2bench::_db) {
        traf.tot_msgs    = 0;
        traf.tot_bytes   = 0;
        traf.nfetch      = 0;
        traf.wait_credit = 0;
        traf.wait_out    = 0;
        traf.dur_sec     = 0;
        traf.otlp_sent   = 0;
        traf.live        = !traf.write;
        traf.max_msgs    = traf.write ? wmsgs : rmsgs;
        traf.nsend       = x2bench::_db.echo ? 0 : traf.max_msgs;
        traf.read_beg    = traf.pub_id.seq;
    }ind_end;
    x2bench::FTraf *range = NULL;
    ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
        if (attr.name == "istream") {
            range = x2bench::ind_traf_Find(attr.value);
        } else if (attr.name == "beg" && range) {
            range->read_beg = algo::SeqType(algo::ParseU64(attr.value, 0));
            range->live     = false;
        } else if (attr.name == "end" && range) {
            range->max_msgs = algo::ParseU64(attr.value, 0) - range->read_beg.value;
        }
    }ind_end;
    u64 nread = 0;
    ind_beg(x2bench::_db_zd_traf_curs, traf, x2bench::_db) {
        if (!traf.write) {
            traf.pub_id.seq = algo::SeqType(traf.read_beg.value + traf.max_msgs);
            nread += traf.max_msgs;
        }
    }ind_end;
    u32 nout = u32(x2bench::c_otraf_N());
    x2bench::_db.echo_rr = 0;
    for (u32 i = 0; x2bench::_db.echo && i < nout; i++) {
        x2bench::c_otraf_qFind(i).max_msgs = nread / nout + (i < nread % nout ? 1 : 0);
    }
    ind_beg(x2bench::_db_zd_traf_curs, traf, x2bench::_db) {
        ArmTraf(traf);
    }ind_end;
    x2bench::MaybeEmitReport();
}

// -----------------------------------------------------------------------------
// Publish this worker's progress on cmd_stream every few seconds (th_worker_status):
// what its writers and readers moved in the current batch.  The line is the
// worker's heartbeat on the control channel.  The orchestrator draws every verdict
// from it: a participant silent too long, and a batch whose counts stopped moving.
static void WorkerStatusStep() {
    u64 pub_msgs = 0;
    u64 sub_msgs = 0;
    ind_beg(x2bench::_db_zd_traf_curs, traf, x2bench::_db) {
        if (traf.write) {
            pub_msgs += traf.tot_msgs;
        } else {
            sub_msgs += traf.tot_msgs;
        }
    }ind_end;
    x2bench::BusPublishLine(tempstr() << x2bench::_db.cmdline.wname << " status"
                            << Keyval("pub_msgs", pub_msgs) << Keyval("sub_msgs", sub_msgs));
}

// Run the begin directive held until its start instant (x2bench.FDb.timed_begin).
// The hold is cleared first, so the replayed directive, whose instant has come,
// runs and is not held again.
static void BeginFire() {
    tempstr held(x2bench::_db.timed_begin);
    x2bench::_db.timed_begin = "";
    x2bench::WorkerOnBusLine(held);
}

// Act on one cmd_stream directive LINE addressed to this worker, by wname or "%".
// A directive too large for one bus message arrives as several lines, every one but
// the last marked more:Y, and is acted on whole at the last (BusLineAdd).  `open`
// replaces the worker's streams for the next test, and `begin` runs one batch over
// them at the start instant it names, so every worker opens the batch window
// together.  Stopping is not a directive: the owner asks the platform to stop the
// worker, and lib_ams ends this main loop.
void x2bench::WorkerOnBusLine(algo::strptr line) {
    algo::Tuple tuple;
    Tuple_ReadStrptr(tuple, line, false);
    algo::strptr wname = algo::attr_GetString(tuple, "wname");
    bool match = wname == _db.cmdline.wname || wname == "%";
    bool more  = algo::attr_GetString(tuple, "more") == "Y";
    if (match && more) {
        ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
            if (attr.name != "more") {
                _db.open_part << Keyval(attr.name, attr.value);
            }
        }ind_end;
    } else if (match) {
        algo::cstring text;
        text << line << "  " << _db.open_part;
        _db.open_part = "";
        algo::Tuple whole;
        Tuple_ReadStrptr(whole, text, false);
        algo::strptr verb = whole.head.value;
        algo::UnTime start;
        i64_ReadStrptrMaybe(start.value, algo::attr_GetString(whole, "start"));
        algo::UnTime now = algo::CurrUnTime();
        if (verb == "begin" && start.value > now.value) {
            _db.timed_begin = text;
            algo_lib::hook_Set0(_db.th_begin, BeginFire);
            algo_lib::ThScheduleIn(_db.th_begin, algo::ToSchedTime(algo::ToSecs(start - now)));
        } else if (verb == "begin") {
            StartBatch(u32(algo::ParseU64(algo::attr_GetString(whole, "batch"), 0)), whole);
        } else if (verb == "open") {
            OpenSet(whole);
        }
    }
}

// Start a worker: a stem cell with no streams, which an `open` directive gives its
// streams (OpenSet) and a `begin` its batches.  Make the histogram that times its
// live reads, start its heartbeat, and bring up the bus connection; bus.cpp opens
// cmd_stream and publishes the hello.
void x2bench::RunWorker() {
    _db.c_lathist_read = &lib_ams::LathistCreate("lat-x2bench");
    algo_lib::hook_Set0(_db.th_worker_status, WorkerStatusStep);
    algo_lib::ThScheduleRecur(_db.th_worker_status, algo::ToSchedTime(5.0));
    BusBeginConnect(_db.cmdline.gw);
}
