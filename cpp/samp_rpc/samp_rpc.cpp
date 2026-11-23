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
// Target: samp_rpc (exe) -- Sample request/reply service: an account service over a request and a reply stream
// Exceptions: yes
// Source: cpp/samp_rpc/samp_rpc.cpp
//
// samp_rpc is an account service reached by request and reply.  A client publishes a call
// (account, amount) to the request stream and reads its answer off the reply stream.  The
// service reads calls in stream order, keeps each account's balance, and writes one reply
// per call naming the client and nonce.
// Each reply is a function of the calls before it, so a restart from a checkpoint writes the
// same replies at the same positions.  The service runs as a native-api userproc with a
// checkpoint, like samp_agg.  The client is the same program without -serve.

#include "include/algo.h"
#include "include/samp_rpc.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// -----------------------------------------------------------------------------
// The service

// h_ckpt_state hook: restore one account MSG from the predecessor's snapshot.
static void CkptStateCb(samp_rpc::FDb &, ams::MsgHeader &msg) {
    ams::SampRpcAcctMsg *row = ams::SampRpcAcctMsg_Castdown(msg);
    if (row) {
        samp_rpc::FAcct &acct = samp_rpc::ind_acct_GetOrCreate(row->acct);
        acct.balance = row->balance;
    }
}

// h_ckpt_snap hook: write every account as one record of the snapshot.
static void SnapCb(samp_rpc::FDb &, lib_x2cli::FCkptstream &) {
    algo::ByteAry &buf = samp_rpc::_db.msgbuf;
    ind_beg(samp_rpc::_db_acct_curs, acct, samp_rpc::_db) {
        samp_rpc::SampRpcAcctMsg_FmtByteAry(buf, acct.acct, acct.balance);
        lib_x2cli::CkptPublishSnap((ams::MsgHeader*)buf.ary_elems);
    }ind_end;
    prlog("samp_rpc.ckpt" << Keyval("nacct", samp_rpc::acct_N()));
}

// h_ckpt_input hook: read record MSG and answer it when it is a call.  The reply carries the
// balance after the call; a withdrawal above the balance is refused with ok:N and changes
// nothing.  A non-call record writes nothing.
static void CkptInputCb(samp_rpc::FDb &db, ams::MsgHeader &msg) {
    ams::SampRpcReqMsg *call = ams::SampRpcReqMsg_Castdown(msg);
    if (call) {
        samp_rpc::FAcct &acct = samp_rpc::ind_acct_GetOrCreate(call->acct);
        i64 balance = acct.balance + call->amount;
        bool ok = balance >= 0;
        if (ok) {
            acct.balance = balance;
        }
        algo::ByteAry &buf = db.msgbuf;
        samp_rpc::SampRpcReplyMsg_FmtByteAry(buf, call->nonce, call->acct, call->amount, ok, acct.balance, ams::client_Getary(*call));
        lib_x2cli::CkptEmit(samp_rpc::_db.c_out, (ams::MsgHeader*)buf.ary_elems);
    }
    u32 every = db.cmdline.ckpt_every;
    u64 pos = lib_x2cli::_db.c_ckpt->c_cur->resume.value;
    if (every > 0 && pos % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// Declare the service's streams, requests in and replies out, and set its checkpoint hooks.
static void SetupServe() {
    command::samp_rpc &cmd = samp_rpc::_db.cmdline;
    lib_x2cli::CkptInit(cmd.cut, cmd.snap);
    samp_rpc::_db.c_out = ch_N(cmd.reply) > 0 ? &lib_x2cli::CkptAddOutput(cmd.reply) : NULL;
    lib_x2cli::CkptAddInput(cmd.req);
    lib_x2cli::h_ckpt_state_Set2(samp_rpc::_db, CkptStateCb);
    lib_x2cli::h_ckpt_input_Set2(samp_rpc::_db, CkptInputCb);
    lib_x2cli::h_ckpt_snap_Set2(samp_rpc::_db, SnapCb);
}

// -----------------------------------------------------------------------------
// The client

// Return the next request id the client asks with, and advance the counter.
static x2::RequestId NextRequestId() {
    x2::RequestId ret = samp_rpc::_db.next_request_id;
    samp_rpc::_db.next_request_id.value++;
    return ret;
}

// Publish this client's call at the request stream's end, on the write handle the open returned.
static void SendCall() {
    command::samp_rpc &cmd = samp_rpc::_db.cmdline;
    lib_x2cli::FConn *conn = lib_x2cli::StreamConn(samp_rpc::_db.req_id.stream_id);
    if (conn) {
        algo::ByteAry &buf = samp_rpc::_db.msgbuf;
        samp_rpc::SampRpcReqMsg_FmtByteAry(buf, samp_rpc::_db.nonce, cmd.acct, cmd.amount, cmd.client);
        lib_x2cli::PublishSeqmsg(*conn, samp_rpc::_db.seqbuf, lib_x2cli::Postincr(samp_rpc::_db.req_id), (ams::MsgHeader*)buf.ary_elems);
        samp_rpc::_db.sent = true;
    }
}

// Take the answer MSG to the open of one of the client's two streams, in either order.  The
// reply stream is read from its end, below which no reply to this call can land.  The call
// goes out once both are open.  After a lost connection a second answer for the reply stream
// asks nothing new, and one for the request stream carries the new write handle.
void samp_rpc::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    if (msg.request_id == _db.reply_open_id && !_db.reply_open) {
        _db.reply_open = true;
        lib_x2cli::Fetch(NextRequestId(), msg.stream_id, msg.end_seq, u64(INT64_MAX), x2::FetchFlags());
    } else if (msg.request_id == _db.req_open_id) {
        _db.req_open = true;
        _db.req_id = x2::SeqmsgId(msg.stream_id, algo::SeqType(msg.end_seq));
    }
    if (_db.reply_open && _db.req_open && !_db.sent) {
        SendCall();
    }
}

// A record MSG of the reply stream.  The reply naming this client and nonce answers the
// call: print it and end the run.
void samp_rpc::In_Txnmsg(x2::Txnmsg &msg) {
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        ams::SampRpcReplyMsg *reply = ams::SampRpcReplyMsg_Castdown(payload);
        if (reply && reply->nonce == _db.nonce && ams::client_Getary(*reply) == _db.cmdline.client) {
            prlog(*reply);
            algo_lib::ReqExitMainLoop();
        }
    }ind_end;
}

// The gateway answers a publish only to refuse it, with the reason in MSG, and a refused
// call gets no reply, so end the run.
void samp_rpc::In_GUAckMsg(x2::GUAckMsg &msg) {
    if (msg.reason.value != x2_Reason_Success) {
        prerr("samp_rpc.refused" << Keyval("reason", msg.reason));
        algo_lib::_db.exit_code = 1;
        algo_lib::ReqExitMainLoop();
    }
}

// h_msg hook: route every protocol message MSG to the generated dispatch.
static void MsgCb(samp_rpc::FDb &, ams::MsgHeader &msg) {
    samp_rpc::In_DispatchVoid(msg);
}

// Timehook: no reply came within -timeout, so end the run with an error.
static void TimeoutCb() {
    prerr("samp_rpc.timeout"
          << Keyval("nonce", samp_rpc::_db.nonce)
          << Keyval("sent", samp_rpc::_db.sent)
          << Keyval("comment", "no reply arrived; is the service running?"));
    algo_lib::_db.exit_code = 1;
    algo_lib::ReqExitMainLoop();
}

// Name the client's gateways and principal, route its messages, and start the clock that ends
// an unanswered call.  The nonce is the wall clock in nanoseconds.
static void SetupCall() {
    command::samp_rpc &cmd = samp_rpc::_db.cmdline;
    lib_x2cli::_db.cmdline.tlsconf_name = cmd.tlsconf;
    lib_x2cli::InstallGwList(cmd.gw, lib_x2cli::TlsQ(cmd.tlsconf), "0-0", "ext");
    lib_x2cli::SetCred("", cmd.r, "");
    lib_x2cli::_db.cmdline.quiet = true;
    lib_x2cli::h_msg_Set2(samp_rpc::_db, MsgCb);
    samp_rpc::_db.nonce = u64(algo::CurrUnTime().value);
    algo_lib::hook_Set0(samp_rpc::_db.th_timeout, TimeoutCb);
    algo_lib::ThScheduleIn(samp_rpc::_db.th_timeout, algo::ToSchedTime(cmd.timeout));
}

// -----------------------------------------------------------------------------

// h_auth_ok hook.  The service resumes from its cut.  The client opens its two streams on the
// first authentication only, since the library reopens held streams after a lost connection.
static void AuthOkCb() {
    if (samp_rpc::_db.cmdline.serve) {
        lib_x2cli::CkptBegin();
    } else if (!lib_x2cli::OpenHeldQ()) {
        samp_rpc::_db.reply_open_id = NextRequestId();
        samp_rpc::_db.req_open_id = NextRequestId();
        lib_x2cli::OpenStream(samp_rpc::_db.reply_open_id, x2::Openmode(x2_Openmode_read), 'A', samp_rpc::_db.cmdline.reply);
        lib_x2cli::OpenStream(samp_rpc::_db.req_open_id, x2::Openmode(x2_Openmode_lane), 'A', samp_rpc::_db.cmdline.req);
    }
}

// Entry point: set up the service or the client, connect, and run MainLoop.  The service
// runs until its userproc ends and publishes trace counters as metrics; the client runs until
// its reply arrives or -timeout.
void samp_rpc::Main() {
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_rpc";
    if (_db.cmdline.serve) {
        SetupServe();
    } else {
        SetupCall();
    }
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(_db.cmdline.proc);
    _db.next_request_id = x2::RequestId(lib_ams::_db.proc_id, 1);
    if (_db.cmdline.serve) {
        lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
        lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    }
    samp_rpc::MainLoop();
}
