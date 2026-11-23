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
// Target: samp_tix (exe) -- Sample box office: sells each seat of a concert once, in request stream order
// Exceptions: yes
// Source: cpp/samp_tix/samp_tix.cpp
//
// samp_tix is the box office of a concert and its buyer in one program.  A buyer publishes a
// request (a seat, or 0 for the best free seat) to the request stream and reads its answer off
// the reply stream.  The box office reads requests in stream order and sells each seat once:
// the first request to name a free seat gets it, and every later one is refused.  Seats are
// numbered from the stage outward, so the best free seat is the free seat with the lowest number.
// A reset frees every seat, as a new sale opens: the box office echoes it on the reply stream at
// its place among the replies, so a reader that meets it clears its hall.  A reset counts only
// from the control stream, which an operator alone writes, while every buyer writes the request
// stream; both ride one partition, so the box office reads them in one recorded order.
// Each reply is a function of the requests before it, so a restart from a checkpoint writes the
// same replies at the same positions.  The box office runs as a native-api userproc with a
// checkpoint, like samp_rpc.  With -sim the program prints robot requests for x2write.

#include "include/algo.h"
#include "include/samp_tix.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// -----------------------------------------------------------------------------
// The box office

// Return the seat a request for WANT gets, or NULL when it is refused.  WANT 0 asks for the best
// free seat, the head of the free list; any other number names one seat, which must be free.
static samp_tix::FSeat *FindOffer(u32 want) {
    samp_tix::FSeat *ret = NULL;
    if (want == 0) {
        ret = samp_tix::zd_free_First();
    } else if (want <= u32(samp_tix::seat_N())) {
        samp_tix::FSeat &seat = samp_tix::seat_qFind(want - 1);
        ret = samp_tix::zd_free_InLlistQ(seat) ? &seat : NULL;
    }
    return ret;
}

// Write seat SEAT to the keyed seat stream under its number as the key, when the box office
// writes one: its sale, or with DEL a delete of its key, as the seat goes back on sale.  A reader
// takes the hall with a snapshot read of the keys and follows them.
static void EmitSeat(samp_tix::FSeat &seat, bool del) {
    if (samp_tix::_db.c_seat) {
        x2::KeyedFlags flags;
        x2::del_Set(flags, del);
        algo::memptr payload;
        if (!del) {
            ams::SampTixSeatMsg *value = samp_tix::SampTixSeatMsg_FmtByteAry(samp_tix::_db.msgbuf, seat.seat, seat.client);
            payload = algo::memptr((u8*)value, value->length);
        }
        x2::KeyedMsg *keyed = samp_tix::KeyedMsg_FmtByteAry(samp_tix::_db.keybuf, algo::UnTime(), flags, tempstr() << seat.seat, payload);
        lib_x2cli::CkptEmit(samp_tix::_db.c_seat, &Castbase(*keyed));
    }
}

// Sell seat SEAT to CLIENT: the seat leaves the free list and its sale goes to the seat stream.
static void SellSeat(samp_tix::FSeat &seat, algo::strptr client) {
    seat.client = client;
    samp_tix::zd_free_Remove(seat);
    EmitSeat(seat, false);
}

// Free every seat of the hall: each sold seat's key leaves the seat stream and its buyer is
// forgotten, and the free list holds every seat again in seat order.
// Cost: one walk of the hall, linear in the seat count.
static void FreeHall() {
    ind_beg(samp_tix::_db_seat_curs, seat, samp_tix::_db) {
        if (!samp_tix::zd_free_InLlistQ(seat)) {
            EmitSeat(seat, true);
            seat.client = "";
        }
    }ind_end;
    samp_tix::zd_free_RemoveAll();
    ind_beg(samp_tix::_db_seat_curs, seat, samp_tix::_db) {
        samp_tix::zd_free_Insert(seat);
    }ind_end;
}

// h_ckpt_state hook: restore one sold seat MSG from the predecessor's snapshot.  The seat stream
// already holds the sale, so the restore writes nothing.
static void CkptStateCb(samp_tix::FDb &, ams::MsgHeader &msg) {
    ams::SampTixSeatMsg *row = ams::SampTixSeatMsg_Castdown(msg);
    if (row && row->seat > 0 && row->seat <= u32(samp_tix::seat_N())) {
        samp_tix::FSeat &seat = samp_tix::seat_qFind(row->seat - 1);
        seat.client = ams::client_Getary(*row);
        samp_tix::zd_free_Remove(seat);
    }
}

// h_ckpt_snap hook: write every sold seat as one record of the snapshot.
static void SnapCb(samp_tix::FDb &, lib_x2cli::FCkptstream &) {
    algo::ByteAry &buf = samp_tix::_db.msgbuf;
    ind_beg(samp_tix::_db_seat_curs, seat, samp_tix::_db) {
        if (!samp_tix::zd_free_InLlistQ(seat)) {
            samp_tix::SampTixSeatMsg_FmtByteAry(buf, seat.seat, seat.client);
            lib_x2cli::CkptPublishSnap((ams::MsgHeader*)buf.ary_elems);
        }
    }ind_end;
    prlog("samp_tix.ckpt"
          << Keyval("nsold", samp_tix::seat_N() - samp_tix::zd_free_N()));
}

// h_ckpt_input hook: read record MSG and answer it when it is a request on the request stream
// or a reset on the control stream.  The reply to a request names the seat sold, or seat 0 with
// ok:N when the seat asked for is taken or the hall is sold out.  A reset frees every seat and is
// echoed as it is, so the replies hold it at the point of the sale where it took effect.  Any
// other record, a reset a buyer wrote to the request stream among them, writes nothing.
static void CkptInputCb(samp_tix::FDb &db, ams::MsgHeader &msg) {
    bool from_ctl = lib_x2cli::_db.c_ckpt->c_cur == samp_tix::_db.c_ctl;
    ams::SampTixReqMsg *req = from_ctl ? NULL : ams::SampTixReqMsg_Castdown(msg);
    ams::SampTixResetMsg *reset = from_ctl ? ams::SampTixResetMsg_Castdown(msg) : NULL;
    if (reset) {
        FreeHall();
        lib_x2cli::CkptEmit(samp_tix::_db.c_reply, &msg);
    } else if (req) {
        algo::strptr client = ams::client_Getary(*req);
        samp_tix::FSeat *offer = FindOffer(req->seat);
        if (offer) {
            SellSeat(*offer, client);
        }
        algo::ByteAry &buf = db.msgbuf;
        samp_tix::SampTixReplyMsg_FmtByteAry(buf, req->nonce, req->seat, offer ? offer->seat : 0, offer != NULL, client);
        lib_x2cli::CkptEmit(samp_tix::_db.c_reply, (ams::MsgHeader*)buf.ary_elems);
    }
    u32 every = db.cmdline.ckpt_every;
    u64 pos = lib_x2cli::_db.c_ckpt->c_cur->resume.value;
    if (every > 0 && pos % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// Lay out the hall: -nseat free seats, numbered from 1 nearest the stage, all on the free list
// in seat order.  Then declare the box office's streams, requests and resets in, replies and
// seats out, and set its checkpoint hooks.  The predecessor's snapshot, restored after this, takes its sold
// seats off the free list.
static void SetupServe() {
    command::samp_tix &cmd = samp_tix::_db.cmdline;
    for (u32 i = 0; i < cmd.nseat; i++) {
        samp_tix::FSeat &seat = samp_tix::seat_Alloc();
        seat.seat = i + 1;
        samp_tix::zd_free_Insert(seat);
    }
    lib_x2cli::CkptInit(cmd.cut, cmd.snap);
    samp_tix::_db.c_reply = &lib_x2cli::CkptAddOutput(cmd.reply);
    samp_tix::_db.c_seat = ch_N(cmd.seatout) > 0 ? &lib_x2cli::CkptAddOutput(cmd.seatout) : NULL;
    lib_x2cli::CkptAddInput(cmd.req);
    samp_tix::_db.c_ctl = &lib_x2cli::CkptAddInput(cmd.ctl);
    lib_x2cli::h_ckpt_state_Set2(samp_tix::_db, CkptStateCb);
    lib_x2cli::h_ckpt_input_Set2(samp_tix::_db, CkptInputCb);
    lib_x2cli::h_ckpt_snap_Set2(samp_tix::_db, SnapCb);
}

// -----------------------------------------------------------------------------
// The robots

// Timehook: print the next robot request and schedule the one after it.  Robot N is named
// -client followed by N, and asks once, for the best free seat.  After -nmsg requests the hook
// stops rescheduling and the main loop ends; a failed write, as to a pipe whose reader left,
// ends it too.
static void SimStep() {
    command::samp_tix &cmd = samp_tix::_db.cmdline;
    samp_tix::_db.nsent++;
    u32 nonce = samp_tix::_db.nsent;
    algo::ByteAry &buf = samp_tix::_db.msgbuf;
    ams::SampTixReqMsg *req = samp_tix::SampTixReqMsg_FmtByteAry(buf, nonce, 0, tempstr() << cmd.client << nonce);
    prlog(*req);
    bool more = samp_tix::_db.nsent < cmd.nmsg;
    if (more && algo_lib::_db.exit_code == 0) {
        algo_lib::ThScheduleIn(samp_tix::_db.th_sim, algo::ToSchedTime(1.0 / cmd.rate));
    }
}

// Start printing robot requests at -rate a second, the first one now.
static void StartSim() {
    command::samp_tix &cmd = samp_tix::_db.cmdline;
    vrfy(cmd.rate > 0 && cmd.nmsg > 0, "samp_tix.badsim  comment:\"-sim needs -rate and -nmsg above zero\"");
    algo_lib::hook_Set0(samp_tix::_db.th_sim, SimStep);
    algo_lib::ThScheduleIn(samp_tix::_db.th_sim, algo::ToSchedTime(0));
}

// -----------------------------------------------------------------------------
// The buyer

// Return the next request id the buyer asks with, and advance the counter.
static x2::RequestId NextRequestId() {
    x2::RequestId ret = samp_tix::_db.next_request_id;
    samp_tix::_db.next_request_id.value++;
    return ret;
}

// Publish this buyer's request at the end of the stream it opened for write, on the handle the
// open returned: a reset on the control stream with -reset, else a request for -seat.
static void SendRequest() {
    command::samp_tix &cmd = samp_tix::_db.cmdline;
    lib_x2cli::FConn *conn = lib_x2cli::StreamConn(samp_tix::_db.req_id.stream_id);
    if (conn) {
        algo::ByteAry &buf = samp_tix::_db.msgbuf;
        if (cmd.reset) {
            samp_tix::SampTixResetMsg_FmtByteAry(buf, samp_tix::_db.nonce, cmd.client);
        } else {
            samp_tix::SampTixReqMsg_FmtByteAry(buf, samp_tix::_db.nonce, cmd.seat, cmd.client);
        }
        lib_x2cli::PublishSeqmsg(*conn, samp_tix::_db.seqbuf, lib_x2cli::Postincr(samp_tix::_db.req_id), (ams::MsgHeader*)buf.ary_elems);
        samp_tix::_db.sent = true;
    }
}

// Take the answer MSG to the open of one of the buyer's two streams, in either order.  The
// reply stream is read from its end, below which no reply to this request can land.  The
// request goes out once both are open.  After a lost connection a second answer for the reply
// stream asks nothing new, and one for the request stream carries the new write handle.
void samp_tix::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    if (msg.request_id == _db.reply_open_id && !_db.reply_open) {
        _db.reply_open = true;
        lib_x2cli::Fetch(NextRequestId(), msg.stream_id, msg.end_seq, u64(INT64_MAX), x2::FetchFlags());
    } else if (msg.request_id == _db.req_open_id) {
        _db.req_open = true;
        _db.req_id = x2::SeqmsgId(msg.stream_id, algo::SeqType(msg.end_seq));
    }
    if (_db.reply_open && _db.req_open && !_db.sent) {
        SendRequest();
    }
}

// A record MSG of the reply stream.  The reply, or the echoed reset, naming this buyer and nonce
// answers the request: print it and end the run.
void samp_tix::In_Txnmsg(x2::Txnmsg &msg) {
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        ams::SampTixReplyMsg *reply = ams::SampTixReplyMsg_Castdown(payload);
        ams::SampTixResetMsg *reset = ams::SampTixResetMsg_Castdown(payload);
        bool reply_mine = reply && reply->nonce == _db.nonce && ams::client_Getary(*reply) == _db.cmdline.client;
        bool reset_mine = reset && reset->nonce == _db.nonce && ams::client_Getary(*reset) == _db.cmdline.client;
        if (reply_mine || reset_mine) {
            tempstr line;
            (void)ams::MsgHeaderMsgs_PrintMsg(line, payload, payload.length);
            prlog(line);
            algo_lib::ReqExitMainLoop();
        }
    }ind_end;
}

// The gateway answers a publish only to refuse it, with the reason in MSG, and a refused
// request gets no reply, so end the run.
void samp_tix::In_GUAckMsg(x2::GUAckMsg &msg) {
    if (msg.reason.value != x2_Reason_Success) {
        prerr("samp_tix.refused" << Keyval("reason", msg.reason));
        algo_lib::_db.exit_code = 1;
        algo_lib::ReqExitMainLoop();
    }
}

// h_msg hook: route every protocol message MSG to the generated dispatch.
static void MsgCb(samp_tix::FDb &, ams::MsgHeader &msg) {
    samp_tix::In_DispatchVoid(msg);
}

// Timehook: no reply came within -timeout, so end the run with an error.
static void TimeoutCb() {
    prerr("samp_tix.timeout"
          << Keyval("nonce", samp_tix::_db.nonce)
          << Keyval("sent", samp_tix::_db.sent)
          << Keyval("comment", "no reply arrived; is the box office running?"));
    algo_lib::_db.exit_code = 1;
    algo_lib::ReqExitMainLoop();
}

// Name the buyer's gateways and principal, route its messages, and start the clock that ends
// an unanswered request.  The nonce is the wall clock in nanoseconds.
static void SetupBuy() {
    command::samp_tix &cmd = samp_tix::_db.cmdline;
    lib_x2cli::_db.cmdline.tlsconf_name = cmd.tlsconf;
    lib_x2cli::InstallGwList(cmd.gw, lib_x2cli::TlsQ(cmd.tlsconf), "0-0", "ext");
    lib_x2cli::SetCred("", cmd.r, "");
    lib_x2cli::_db.cmdline.quiet = true;
    lib_x2cli::h_msg_Set2(samp_tix::_db, MsgCb);
    samp_tix::_db.nonce = u64(algo::CurrUnTime().value);
    algo_lib::hook_Set0(samp_tix::_db.th_timeout, TimeoutCb);
    algo_lib::ThScheduleIn(samp_tix::_db.th_timeout, algo::ToSchedTime(cmd.timeout));
}

// -----------------------------------------------------------------------------

// h_auth_ok hook.  The box office resumes from its cut.  The buyer opens its two streams on the
// first authentication only, since the library reopens held streams after a lost connection: the
// reply stream, and the control stream for a reset or else the request stream.
static void AuthOkCb() {
    command::samp_tix &cmd = samp_tix::_db.cmdline;
    if (cmd.serve) {
        lib_x2cli::CkptBegin();
    } else if (!lib_x2cli::OpenHeldQ()) {
        samp_tix::_db.reply_open_id = NextRequestId();
        samp_tix::_db.req_open_id = NextRequestId();
        lib_x2cli::OpenStream(samp_tix::_db.reply_open_id, x2::Openmode(x2_Openmode_read), 'A', cmd.reply);
        lib_x2cli::OpenStream(samp_tix::_db.req_open_id, x2::Openmode(x2_Openmode_lane), 'A', cmd.reset ? cmd.ctl : cmd.req);
    }
}

// Connect as the box office or the buyer.  The box office runs until its userproc ends and
// publishes trace counters as metrics; the buyer runs until its reply arrives or -timeout.
static void SetupConnect() {
    command::samp_tix &cmd = samp_tix::_db.cmdline;
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_tix";
    if (cmd.serve) {
        SetupServe();
    } else {
        SetupBuy();
    }
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(cmd.proc);
    samp_tix::_db.next_request_id = x2::RequestId(lib_ams::_db.proc_id, 1);
    if (cmd.serve) {
        lib_ams::MetricStdEnable(&samp_tix::_db.trace, tempstr() << samp_tix::_db.trace);
        lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    }
}

// Entry point: print robot requests with -sim, or connect as the box office or a buyer, and run
// MainLoop.  The robots need no connection; x2write carries their output to the request stream.
void samp_tix::Main() {
    if (_db.cmdline.sim) {
        StartSim();
    } else {
        SetupConnect();
    }
    samp_tix::MainLoop();
}
