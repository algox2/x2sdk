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
// Target: samp_cat (exe) -- Sample app: copy one stream to another verbatim, restartable from eof
// Exceptions: yes
// Source: cpp/samp_cat/samp_cat.cpp
//
// samp_cat copies one input stream to one output stream byte for byte, with no gaps and no
// duplicates.  -inc narrows the copy to messages whose printed text matches a regx.  It
// runs on its own schedule and can freeze on demand.  Two modes, by whether -out is named:
// bridge (no -out): the parent `ams_bridge -t:ams` wires the shm pair; samp_cat reads its
// input shm via OnRecv into a FIFO and a self-scheduled flush step drains it to the output
// shm.
// native-api (-in/-out set): samp_cat is an X2 client (lib_x2cli) that opens /out for
// sequenced write and /in for read, queues each input message, and a step copies it with a
// Postincr-sequenced publish.  The gateway takes only the next seq, so a crash and restart
// replays the input and the gateway drops what already landed: the output stream is the
// snapshot.  A verbatim copy skips the replay and resumes at /out.eof, since the count of
// messages written is the count read.  This is step 2: snapshot/restart.

#include "include/algo.h"
#include "include/samp_cat.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"
#include "include/lib_x2prot.h"

// -----------------------------------------------------------------------------

// True when MSG passes the -inc filter; with no -inc every message passes.  The regx
// matches the message rendered as x2read prints it, and the message itself is copied.
//
// The MsgFmt below is the one x2read builds for -format:human, so the filter matches what
// an operator saw.  Its pretty branch prints a keyed message's key and a log message's
// logcat and text, which lib_ams::ToString would miss on a keyed or log stream.
static bool InclQ(ams::MsgHeader &msg) {
    bool ret = true;
    if (ch_N(samp_cat::_db.cmdline.inc)) {
        algo::MsgFmt fmt;
        fmt.pretty = true;
        fmt.strip = INT_MAX;
        fmt.showlen = true;
        tempstr out;
        lib_ams::PrintMsg(fmt, msg, out);
        ret = Regx_Match(samp_cat::_db.regx_inc, out);
    }
    return ret;
}

// Buffer one inbound message verbatim onto the pending FIFO.  lib_ams calls this for every
// message on the input shm (bridge mode) or every parsed stdin message (stdio mode).  The
// raw ams::MsgHeader bytes are copied so the message survives the shm slot's reuse, and the
// payload is never decoded.  Every freeze_every messages the proc blocks for freeze_ms,
// serving neither input shm nor output, so the bridge comm buffer fills and the cluster
// holds the backlog upstream.  On wake the copy resumes with the output still gap- and
// dup-free, which the massive test stresses.
static void OnRecv(lib_ams::FShm &shm, ams::MsgHeader &msg) {
    (void)shm;
    if (InclQ(msg)) {
        samp_cat::FMsg &fmsg = samp_cat::msg_Alloc();
        algo::ary_Setary(fmsg.bytes, lib_ams::MsgBytes(msg));
        samp_cat::zd_flush_Insert(fmsg);
    }
    samp_cat::_db.n_in++;
    u32 every = samp_cat::_db.cmdline.freeze_every;
    if (every > 0 && samp_cat::_db.n_in % every == 0) {
        algo::SleepMsec(samp_cat::_db.cmdline.freeze_ms);
    }
}

// Drain the pending FIFO to the output on the proc's own schedule, in strict FIFO order so
// the output equals the input.  Emit only every flush_stride-th step, and move at most
// flush_batch messages per step (0 means all).  In bridge mode WriteMsg returns false when
// the output shm is out of budget; the message stays at the head, the next step retries, and
// the non-empty FIFO keeps MainLoop alive.  In stdio mode EmitMsg prints each message as text.
void samp_cat::zd_flush_Step() {
    samp_cat::_db.flush_tick++;
    u32 stride = samp_cat::_db.cmdline.flush_stride < 1 ? 1u : samp_cat::_db.cmdline.flush_stride;
    if (samp_cat::_db.flush_tick % stride == 0) {
        lib_ams::FShm *out = lib_ams::_db.c_shm_stdout;
        u32 batch = samp_cat::_db.cmdline.flush_batch;
        u32 nmsg = 0;
        bool room = true;
        while (room && !samp_cat::zd_flush_EmptyQ() && (batch == 0 || nmsg < batch)) {
            samp_cat::FMsg &fmsg = *samp_cat::zd_flush_First();
            ams::MsgHeader &hdr = *(ams::MsgHeader*)fmsg.bytes.ary_elems;
            if (out) {
                room = lib_ams::WriteMsg(*out, hdr);
            } else {
                lib_ams::EmitMsg(hdr);
            }
            if (room) {
                samp_cat::zd_flush_RemoveFirst();
                samp_cat::msg_Delete(fmsg);
                samp_cat::_db.n_out++;
                nmsg++;
            }
        }
    }
}

// -----------------------------------------------------------------------------

// Allocate the next request id for protocol messages.
x2::RequestId samp_cat::NextRequestId() {
    x2::RequestId ret = samp_cat::_db.next_request_id;
    samp_cat::_db.next_request_id.value++;
    return ret;
}

// SIGTERM handler: exit abruptly without a stream close or flush, so `userproc -del` models
// a crash.  Records read but not committed are lost; a restart resumes from /out's
// committed eof.  _exit is async-signal-safe.
static void OnSigterm(int /*sig*/) {
    _exit(0);
}

// h_msg hook: route every inbound protocol message to the generated dispatch.
static void MsgCb(int &/*ctx*/, ams::MsgHeader &msg) {
    samp_cat::In_DispatchVoid(msg);
}

// h_auth_ok hook: on the first login open /out for sequenced append (one replica A, so a
// reopen preempts).  Its open response carries the committed eof, which seeds the publish
// cursor and the input resume point; /in is opened from there.  A later login follows a lost
// connection, which took the fetch of /in and any publish in flight, and the open answers
// would no longer arrive in the order the copy expects, so the run ends with an error and the
// restart resumes from /out's committed eof.
static void AuthOkCb() {
    if (samp_cat::_db.logged_in) {
        prerr("samp_cat.reconnect"
              << Keyval("comment", "the gateway connection was lost; a restart resumes from the output's eof"));
        algo_lib::_db.exit_code = 1;
        algo_lib::ReqExitMainLoop();
    } else {
        samp_cat::_db.logged_in = true;
        ary_RemoveAll(samp_cat::_db.msgbuf);
        samp_cat::UGOpenStreamMsg_FmtByteAry(samp_cat::_db.msgbuf, samp_cat::NextRequestId(), x2::Openmode(x2_Openmode_append), 'A', samp_cat::_db.cmdline.out);
        lib_x2cli::SendMsg(*lib_x2cli::_db.cur_conn, ary_Getary(samp_cat::_db.msgbuf));
    }
}

// Open-stream responses arrive in open order: /out first, then /in.  /out seeds the publish
// cursor and resume point, then opens /in.  /in fetches from that point.
//
// A verbatim copy resumes at the committed eof M, since M messages out means M read and the
// output stream is the snapshot.  A filter shortens the output, so M no longer names an
// input position and the resume point is the beginning.  Replaying is correct because the
// same input through the same regx yields the same output sequence: a resent message carries
// its earlier seq, and the gateway's eof rule rejects it as a duplicate.
//
// The resume point is offered to the range as the position an unstated left endpoint means,
// so a -in naming a window overrides it.
void samp_cat::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    if (!samp_cat::_db.out_opened) {
        algo::SeqType beg = ch_N(samp_cat::_db.cmdline.inc) ? algo::SeqType(0) : algo::SeqType(msg.end_seq);
        samp_cat::_db.out_next_id = x2::SeqmsgId(msg.stream_id, beg);
        samp_cat::_db.resume_seq = beg;
        samp_cat::_db.out_opened = true;
        ary_RemoveAll(samp_cat::_db.msgbuf);
        samp_cat::UGOpenStreamMsg_FmtByteAry(samp_cat::_db.msgbuf, samp_cat::NextRequestId(), x2::Openmode(x2_Openmode_read), 'A', samp_cat::_db.in_name);
        lib_x2cli::SendMsg(*lib_x2cli::_db.cur_conn, ary_Getary(samp_cat::_db.msgbuf));
    } else {
        samp_cat::_db.in_stream_id = msg.stream_id;
        i64 beg_seq = 0;
        i64 end_seq = 0;
        lib_x2prot::Msgrange_Resolve(samp_cat::_db.in_range, i64(msg.end_seq), i64(samp_cat::_db.resume_seq.value), beg_seq, end_seq);
        samp_cat::_db.fetch_request_id = samp_cat::NextRequestId();
        x2::FetchFlags flags;
        x2::acklevel_Set(flags,1);
        // The library carries the read by whichever path the connection has: a native-api child's
        // lanes to the txns, or a fetch to the gateway.
        lib_x2cli::Fetch(samp_cat::_db.fetch_request_id, samp_cat::_db.in_stream_id, u64(beg_seq), u64(end_seq), flags);
    }
}

// End the run once the input fetch has ended and every delivered message has been copied,
// which is how a -in naming a bounded range exits.
static void ExitAtInputEnd() {
    if (samp_cat::_db.in_end && samp_cat::zd_input_EmptyQ()) {
        algo_lib::ReqExitMainLoop();
    }
}

// The gateway ends a request once it has nothing left to deliver, after dispatching the
// records it produced.  So the input fetch's end means the whole window is on zd_input or
// already copied, and the cat exits once the queue drains.  An open request's end needs no
// action, since the fetch is issued from the open response.
void samp_cat::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
    if (msg.request_id == samp_cat::_db.fetch_request_id) {
        samp_cat::_db.in_end = true;
        ExitAtInputEnd();
    }
}

// Queue each message of fetched record MSG of the input on zd_input in arrival order, for
// the step to copy.  The library dispatches a whole run of records in one call, so the copy
// and its freeze happen in the step, one loop turn at a time.
void samp_cat::In_Txnmsg(x2::Txnmsg &msg) {
    if (x2::StreamOf(msg.stream_id) == samp_cat::_db.in_stream_id) {
        ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
            samp_cat::FMsg &fmsg = samp_cat::msg_Alloc();
            algo::ary_Setary(fmsg.bytes, lib_ams::MsgBytes(payload));
            samp_cat::zd_input_Insert(fmsg);
        }ind_end;
    }
}

// Copy the queued input to /out, oldest first, each message as the next sequenced publish.
// Postincr advances the cursor seeded at /out.eof, so writes arrive in sequence.  A message
// the -inc filter refuses is taken and dropped.
//
// The txn delivers a backlog in runs that the library dispatches in one call, so a freeze
// per message inside that call would hold one loop turn for seconds, with no metric and no
// heartbeat.  The freeze models a slow loop, so this step takes at most one freeze per pass
// and ends the pass with it.
//
// Messages still queued after a pass hold the read (lib_x2cli::ReadPause), so the queue
// grows by at most the window the txn was granted; the step releases the hold once the queue
// drains.  The copy waits while /out has no connection to publish on.
void samp_cat::zd_input_Step() {
    lib_x2cli::FConn *conn = lib_x2cli::StreamConn(samp_cat::_db.out_next_id.stream_id);
    u32 every = samp_cat::_db.cmdline.freeze_every;
    bool freeze = false;
    while (conn && !freeze && !samp_cat::zd_input_EmptyQ()) {
        samp_cat::FMsg &fmsg = *samp_cat::zd_input_First();
        ams::MsgHeader &payload = *(ams::MsgHeader*)fmsg.bytes.ary_elems;
        if (InclQ(payload)) {
            lib_x2cli::PublishSeqmsg(*conn, samp_cat::_db.seqbuf, lib_x2cli::Postincr(samp_cat::_db.out_next_id), &payload);
            samp_cat::_db.n_out++;
        }
        samp_cat::_db.n_in++;
        freeze = every > 0 && samp_cat::_db.n_in % every == 0;
        samp_cat::msg_Delete(fmsg);
    }
    if (freeze) {
        algo::SleepMsec(samp_cat::_db.cmdline.freeze_ms);
    }
    bool held = !samp_cat::zd_input_EmptyQ();
    if (held != lib_x2cli::_db.read_paused) {
        lib_x2cli::ReadPause(held);
    }
    ExitAtInputEnd();
}

// The gateway sends a GUAckMsg only to reject a publish.  Duplicate_seqno is idempotent (the
// seq already landed, harmless on a restart overlap); any other reject is unrecoverable, so
// exit and let the userproc be restarted.
void samp_cat::In_GUAckMsg(x2::GUAckMsg &msg) {
    u16 reason = msg.reason.value;
    if (reason != x2_Reason_Success && reason != x2_Reason_Duplicate_seqno) {
        prerr("samp_cat.reject" << Keyval("seq", msg.beg_seq) << Keyval("reason", msg.reason));
        algo_lib::ReqExitMainLoop();
    }
}

// Split -in into the stream name and the window to copy.  A bare name states no left
// endpoint, which resolves to the position the open answers with (here the resume point
// from /out), and follows the stream forever.  `name@<range>` states the window in x2read's
// grammar: `@0..` copies from the beginning, `@100..200` copies a hundred messages and stops.
static void ParseIn() {
    algo::tempstr name;
    algo::tempstr suffix;
    lib_x2prot::SplitStreamSpec(samp_cat::_db.cmdline.in, name, suffix);
    samp_cat::_db.in_name = name;
    if (ch_N(suffix)) {
        vrfy(lib_x2prot::Msgrange_ParseStr(suffix, samp_cat::_db.in_range),
             tempstr() << "samp_cat.bad_range " << suffix);
    } else {
        samp_cat::_db.in_range.beg.symbol = x2_Seqexpr_symbol_open;
        samp_cat::_db.in_range.follow = true;
        samp_cat::_db.in_range.end.symbol = x2_Seqexpr_symbol_inf;
    }
}

// Bring up the native-api client: wire the dispatch and auth hooks, connect to the local
// gateway over the shm bridge, and seed the request-id counter from the proc id lib_ams
// assigned during connect.
static void ApiConnect() {
    ParseIn();
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_cat";
    lib_x2cli::_db.cmdline.quiet = true;
    static int h_msg_ctx;
    lib_x2cli::h_msg_Set2(h_msg_ctx, MsgCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    signal(SIGTERM, OnSigterm);
    lib_x2cli::BeginConnect(samp_cat::_db.cmdline.proc);
    // The ids count from 2.  An id not issued yet holds the default: 1, under
    // proc id 0.  A -proc that names only a gateway address connects over TCP,
    // which leaves this process at proc id 0 too.  There the end of the /out
    // open, which comes before the /in open is answered, would match the
    // unissued fetch id, and the run would end before it read anything.
    samp_cat::_db.next_request_id = x2::RequestId(lib_ams::_db.proc_id, 2);
    // Publish metrics to x2mon: the amc trace counters, plus a custom
    // auto-polled counter of messages copied.  Native-api only (needs a proc id).
    lib_ams::MetricStdEnable(&samp_cat::_db.trace, tempstr() << samp_cat::_db.trace);
    lib_ams::FMetric &msg_in = lib_ams::MetricDef("msg_in", x2_MetricType_counter, x2_Unit_);
    lib_ams::SetSource(msg_in, samp_cat::_db.n_in);
}

// -----------------------------------------------------------------------------

// Userproc entry point.  With -out set, run as a native-api client (restart-safe sequenced
// copy); otherwise run the lib_ams bridge/stdio copier.  MainLoop drives the mode until the
// proc is killed (native-api) or the input drains and the FIFO empties (bridge/stdio).
void samp_cat::Main() {
    vrfy(lib_x2cli::IncRegxReadMaybe(samp_cat::_db.regx_inc, samp_cat::_db.cmdline.inc), tempstr() << "samp_cat.bad_inc"
         << Keyval("inc", samp_cat::_db.cmdline.inc)
         << Keyval("comment", lib_x2cli::IncRegxRemedy()));
    bool api = samp_cat::_db.cmdline.out != "";
    if (api) {
        ApiConnect();
    } else {
        lib_ams::Init(samp_cat::_db.cmdline.proc, OnRecv);
    }
    samp_cat::MainLoop();
}
