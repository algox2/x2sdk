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
// Source: cpp/x2bench/bus.cpp
//
// Control-channel client: lib_x2cli connection to the bus gateway, used
// by both orchestrator and child modes to subscribe to cmd_stream and
// publish lines onto it.
//
// The worker protocol is these lines of text on cmd_stream.  The worker of every
// impl (rsx2bench, gox2bench, pyx2bench.py) speaks it, so a change to a line
// changes each impl's worker too.
//   <wname> hello                                            worker: it reads the bus
//   open wname gen msg_size run [pace] istream... ostream... orchestrator: close every stream, open these
//   <wname> ready gen stream eof...                          worker: every stream of the open answered
//   begin wname batch start wmsgs rmsgs [istream beg end]    orchestrator: move these counts from START
//   <wname> status pub_msgs sub_msgs                         worker: the heartbeat, every 5 s
//   <wname> report.x2bench ...                               worker: the batch moved its counts
//   <wname> fatal reason text                                worker: the gateway refused something
// MSG_SIZE is a count of bytes, so no worker parses a size.  RUN is the messages a
// writer sends to one stream before it turns to the next, 100 when the line names
// none.  The pace is the solved one (rate shape period duty quiet decay peak), and
// it paces a worker's reads when it reads, its writes otherwise.  WMSGS is each
// write stream's count and RMSGS each follow read's; an offset reader and a reader
// of a source stream get each stream's exact range.  A worker that reads and writes
// is a relay, and each read releases one write onto its outputs in turn.  A worker
// ends its loop at SIGTERM or when its standard input closes, and prints
// x2bench.loop_end.
//
// Single-run claim: one x2bench run per env, because two orchestrators share the
// gateways and streams and corrupt each other's numbers.  Nothing on the bus
// says a run is active: cmd_stream is read from its live eof and the status
// heartbeats pause between batches.  So a starting orchestrator publishes `claim`
// and waits out a short window.  A foreign claim during the window aborts the
// run, and a silent window makes it the owner.  An owner never sees another
// owner's claim, so the one rule keeps the env single-run.
//

#include "include/algo.h"
#include "include/x2bench.h"
#include "include/lib_ams.h"
#include "include/lib_netio.h"
#include "include/lib_netio.inl.h"
#include "include/lib_x2cli.h"
#include "include/gen/x2rest_gen.h"
#include "include/gen/x2rest_gen.inl.h"
#include <unistd.h>

// Forwards inbound messages to x2bench's amc-generated dispatch table
// (In_GUOpenStreamResponseMsg, In_Seqmsg, ...).
static void MsgCb(int& /*ctx*/, ams::MsgHeader &msg) {
    x2bench::In_DispatchVoid(msg);
}

// Fires after lib_x2cli completes the login, and names an orchestrator login the
// gateway refused.  The orchestrator presents a principal, bench by default, and
// its login is optional.  A host with no token for the principal gets an anon
// session, and a cluster that holds the principal disabled, as genesis leaves
// bench, refuses the login and closes the connection.  Either way the username
// stays empty or reads anon, and the refusal is named here with both remedies.
static void AuthOkCb() {
    algo::strptr admitted = lib_x2cli::_db.username;
    if (x2bench::_db.orchestrator && (admitted == "" || admitted == "anon")) {
        prerr("x2bench.login_refused"
              <<Keyval("user",lib_x2cli::_db.cmdline.user)
              <<Keyval("comment","the gateway refused this host's credential for the principal")
              <<Keyval("hint","hold a token for the principal, or have x2's root run: user bench -update -enable:Y"));
    }
}

// Hand the outflow drain of CONN to the worker, whose writers parked on the
// connection's room resume there.
static void OutflowCb(int& /*ctx*/, lib_x2cli::FConn &conn) {
    x2bench::WorkerOutflow(conn);
}

// A platform notification about one of this pool's uprocs, delivered on
// cmd_stream because the orchestrator's session owns the workers and names
// cmd_stream as its destination.  Only the orchestrator acts on it.
void x2bench::In_ProcStateMsg(x2::ProcStateMsg &msg) {
    if (x2bench::_db.orchestrator) {
        x2bench::OrchestratorOnProcState(msg);
    }
}

// Allocate the next request id from the per-process monotonic counter.
x2::RequestId x2bench::NextRequestId() {
    x2::RequestId ret = _db.next_request_id;
    _db.next_request_id.value++;
    return ret;
}

// Send a command line to the cluster on the live bus connection, as x2cli does: a
// UGCmdMsg with a fresh request_id and no target proc, which the gateway fans out
// to every proc matching the command's `at:` pattern.  Return the request_id; the
// caller matches the completing GUEndRequestMsg, and the command's GUCmdOutputMsg
// lines, against it.  This spares a heavyweight x2cli subprocess and connection.
x2::RequestId x2bench::SendCmd(algo::strptr cmdline) {
    x2::RequestId id = NextRequestId();
    algo::cstring msg(cmdline);
    x2bench::UGCmdMsg_FmtByteAry(_db.msgbuf, id, ams::ProcId(), msg);
    out_WriteReserve(*lib_x2cli::MainConn(), _db.msgbuf.ary_elems, _db.msgbuf.ary_n);
    lib_x2cli::ConnRoomSync(*lib_x2cli::MainConn());
    return id;
}



// TRUE when this process holds a batch it has not yet reported.  The begin
// directive gives a worker its batch as an FBatch record, and the report
// retires it (MaybeEmitReport).
bool x2bench::BatchOwedQ() {
    return zd_batch_N() > 0;
}

// Set lib_x2cli's session_bound flag, which chooses the exit code when the
// connection is gone and the retry budget is spent: a session-bound process exits
// 0 and any other exits 1.  A worker lives as long as the run's named session, so
// its final disconnect is end of life, and exiting 0 lets x2sup delete the proc
// rows instead of recording an unexplained death.  That holds only while the
// worker owes no batch, because exiting 0 with a batch unreported states a
// failure as success and the orchestrator cannot tell it from a commanded stop.
// So the flag follows the obligation: call this where it changes, at the
// connection's setup, a batch's start and a batch's report.  The orchestrator is
// never session-bound.
void x2bench::SetSessionBound() {
    lib_x2cli::_db.session_bound = !_db.orchestrator && !BatchOwedQ();
}

// Bring up the lib_x2cli connection to the bus gateway at GW and request dispatch
// of inbound messages through MsgCb.  Both roles subscribe cmd_stream from its
// live eof (the open response's end_seq), so neither re-reads the backlog of a
// perfcmd shared across runs.
void x2bench::BusBeginConnect(algo::strptr gw) {
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.hb             = true;
    lib_x2cli::_db.cmdline.hbtimeout      = _db.cmdline.hbtimeout;
    lib_x2cli::_db.cmdline.procname       = "x2bench";
    lib_x2cli::_db.cmdline.conn_timeout   = 10.0;
    lib_x2cli::_db.cmdline.conn_backoff   = 1.0;
    // A worker keeps a small per-outage retry budget, since the reconnect re-runs the
    // idempotent hello.  A session_bound worker (SetSessionBound) exits clean at once.
    // The orchestrator fails fast, because a reconnect would orphan its pool.
    lib_x2cli::_db.cmdline.conn_max_retry = _db.orchestrator ? 0 : 3;
    lib_x2cli::_db.cmdline.pubcredit      = _db.cmdline.pubcredit;
    lib_x2cli::_db.cmdline.error_policy    = lib_x2cli::ErrorPolicy(lib_x2cli_ErrorPolicy_value_report);  // x2bench owns the GUErrorMsg policy (In_GUErrorMsg)
    // The orchestrator's session issues the -session:self spawns and cache clears, so
    // it presents a principal (SetCred owns the rule; the default is bench, which holds
    // c on /sys/cap/userproc and w on /sys/cap/cache).  On anon a refused spawn prints
    // `anon not authorized to create user processes` and a refused cache clear records
    // report.x2bench_run cold:N.  A local worker presents the principal the orchestrator
    // names (-user, -r), whose token it finds by name on this host, so the gateway applies
    // that principal's x2db.tblbounduser rows; a worker that names none stays anon.
    if (_db.orchestrator) {
        lib_x2cli::_db.cmdline.env = _db.cmdline.env;
        lib_x2cli::SetCred(_db.cmdline.user, _db.cmdline.r, _db.cmdline.token, "bench");
    } else {
        lib_x2cli::SetCred(_db.cmdline.user, _db.cmdline.r, "", "");
        SetSessionBound();
    }
    lib_x2cli::_db.cmdline.auth_optional = true;

    static int h_msg_ctx;
    lib_x2cli::h_msg_Set2(h_msg_ctx, MsgCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::h_outflow_Set2(h_msg_ctx, OutflowCb);

    // The attachment selects where the worker moves data, the netproto what moves it.
    // a facade (nats, otlp) keeps the bus on -gw and dials -datagw; shm is a native-api uproc whose
    // lib_ams bridge opens through BeginConnect(proc); tcp dials -gw with proc_id from
    // -wname, because x2gw indexes fetches by proc_id.
    bool shm = _db.cmdline.attach == x2_Attach_shm;
    // A data plane belongs to a worker.  The orchestrator takes the bus path and opens a
    // facade connection only where it creates a test's streams.
    if (x2bench::FacadeNetprotoQ() && !_db.orchestrator) {
        lib_x2cli::InstallGwList(gw, false, "0-0", "ext");
        vrfy(ams::ProcId_ReadStrptrMaybe(lib_ams::_db.proc_id, _db.cmdline.wname),
             tempstr() << "x2bench: bad wname"<<Keyval("wname", _db.cmdline.wname));
        lib_x2cli::BeginConnect();  // TCP control
        if (x2bench::NatsNetprotoQ()) {
            x2bench::NatsInit();    // the client the data plane runs on
        } else {
            x2bench::OtlpInit();
        }
    } else if (shm) {
        lib_x2cli::BeginConnect(_db.cmdline.proc);  // native-api bridge; proc_id set inside
    } else {
        // The orchestrator presents a token, so -tlsconf carries its bus over TLS; workers stay anon.
        lib_x2cli::_db.cmdline.tlsconf_name = _db.cmdline.tlsconf;
        lib_x2cli::InstallGwList(gw, lib_x2cli::TlsQ(_db.cmdline.tlsconf), "0-0", "ext");
        // a worker starts on the gateway the orchestrator dealt it
        if (_db.cmdline.datagw != "") {
            lib_x2cli::StartGw(_db.cmdline.datagw);
        }
        vrfy(ams::ProcId_ReadStrptrMaybe(lib_ams::_db.proc_id, _db.cmdline.wname),
             tempstr() << "x2bench: bad wname"<<Keyval("wname", _db.cmdline.wname));
        lib_x2cli::BeginConnect();  // TCP
    }
    _db.next_request_id = x2::RequestId(lib_ams::_db.proc_id, 1);
    BusOpenStream();

    // Surface the main-loop giveup counter as a metric, so x2mon's `proc` reports this
    // worker's MHz.  BeginConnect assigned proc_id; a TCP worker has no ring.
    lib_ams::MetricEnable();
}

// Open cmd_stream for write through the library, once, as the connection comes
// up.  Every process reads the bus and publishes control lines onto it
// (BusPublishLine), so it opens for write, which carries the read role, and many
// writers share the bus.  The library repeats the open after a lost connection.
// The first answer starts the bus read (In_GUOpenStreamResponseMsg), which the
// library carries across every later re-open.
void x2bench::BusOpenStream() {
    _db.bus_rid = NextRequestId();
    lib_x2cli::OpenStream(_db.bus_rid, x2::Openmode(x2_Openmode_lane), 'A', _db.cmdline.cmd_stream);
}

// Decide the pool barrier with whoever joined (zd_child_joined).  Proceed when at
// least half the intended workers joined; below that fail and name the shortfall.
// Two events reach this decision.  The hello deadline fires -hellosec after the
// spawn, room for the slowest worker start (a stock VMA worker in a host's network
// namespace dumps every link of the host per interface, and the workers of one
// host queue on its network lock), and a fully accounted pool releases early.  A
// worker's death, reported on cmd_stream, also counts: once every intended
// worker has joined or died, no hello can arrive.  A short pool
// names each worker that did not join and what its process did: running with no
// hello, exited and how, or never started, with its node and how long it ran.
void x2bench::ReleasePool() {
    i64 joined   = x2bench::zd_child_joined_N();
    i64 intended = x2bench::child_N();
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        if (joined < intended && !x2bench::zd_child_joined_InLlistQ(child)) {
            // a shm worker is a userproc and has no local process to read
            bool local = ch_N(child.uproc) == 0;
            bool spawned = local && ary_N(child.proc.args) > 0 && child.proc.status != -1;
            bool exited = spawned && algo_lib::ProcReapQ(child.proc);
            tempstr state;
            if (!local) {
                state << (child.dead ? "offline" : "no hello");
            } else if (!spawned) {
                state << "not spawned";
            } else if (exited) {
                state << "exited " << algo::DescribeWaitStatus(child.proc.status);
            } else {
                state << "running, no hello";
            }
            // a child SpawnPool skipped has no spawn time and ran no time
            double running_sec = child.spawn_time.value ? algo::ToSecs(algo::CurrUnTime() - child.spawn_time) : 0.0;
            prerr("x2bench.worker_missing" << Keyval("wname", child.wname)
                  << Keyval("node", x2bench::WorkerNodeName(child))
                  << Keyval("uproc", child.uproc) << Keyval("running_sec", running_sec)
                  << Keyval("state", state));
        }
    }ind_end;
    if (joined * 2 < intended) {
        // The cause lives in the environment.  The distinct tag lets CI classify the
        // failure as retryable, apart from a perf-gate miss.
        prerr("x2bench.env_unavailable"<<Keyval("joined", joined)<<Keyval("intended", intended));
    }
    vrfy(joined * 2 >= intended,
         tempstr() << "x2bench: too few workers joined"<<Keyval("joined", joined)<<Keyval("intended", intended));
    if (joined < intended) {
        prlog("x2bench.reduced"<<Keyval("joined", joined)<<Keyval("intended", intended)
              <<Keyval("comment", tempstr()<<"Only "<<joined<<" workers joined out of "
                       <<intended<<" intended. Proceeding with a reduced set"));
    }
    if (x2bench::_db.pool_state == x2bench_Poolstate_forming) {
        x2bench::PoolReady();
    }
}

// Orchestrator hello barrier: fires -hellosec after the pool spawns.
static void HelloTimeout() {
    x2bench::ReleasePool();
}

// Arm the pool's hello barrier: HelloTimeout fires -hellosec from now.  Arm it after
// the spawn, because on a remote gateway the spawn's per-worker userproc round trips
// can outlast the deadline.  A pool whose every worker joins or dies releases
// before it, so the bound costs time only when a worker hangs.
void x2bench::ArmHelloDeadline() {
    hook_Set0(x2bench::_db.hello_timeout, HelloTimeout);
    algo_lib::ThScheduleIn(x2bench::_db.hello_timeout, algo::ToSchedTime(x2bench::_db.cmdline.hellosec));
}

// -----------------------------------------------------------------------------

// Advance the claim state machine; every claim_state write routes through here.
static void ClaimSetState(x2bench::Claimstate claim_state) {
    verblog("x2bench.claim"<<Keyval("from",x2bench::_db.claim_state)<<Keyval("to",claim_state));
    x2bench::_db.claim_state = claim_state;
}

// The answer window closed silent: this run owns the env.  Kick the test
// queue, the step the claim gated.
static void ClaimOwnStep() {
    ClaimSetState(x2bench_Claimstate_owner);
    x2bench::StartQueue();
}

// Publish this run's claim on cmd_stream once the orchestrator's bus
// subscription is armed; the claim's committed echo (ClaimEcho) arms the answer
// window.
void x2bench::ClaimPublish() {
    ClaimSetState(x2bench_Claimstate_sent);
    BusPublishLine(tempstr() << _db.cmdline.wname << " claim");
}

// Own claim echoed back: the claim is committed, so the answer window starts
// here and a slow bus cannot shrink it.
void x2bench::ClaimEcho() {
    hook_Set0(_db.th_claim, ClaimOwnStep);
    algo_lib::ThScheduleIn(_db.th_claim, algo::ToSchedTime(3.0));
}

// A foreign orchestrator's claim.  As owner, re-assert our claim so the newcomer
// backs off; in any earlier state the env is contested and this run exits naming
// the other claimant.
void x2bench::ClaimForeign(algo::strptr wname) {
    if (_db.claim_state == x2bench_Claimstate_owner) {
        BusPublishLine(tempstr() << _db.cmdline.wname << " claim");
    } else {
        vrfy(0, tempstr() << "x2bench: another run holds or is claiming this env"
             << Keyval("claimant", wname)
             << Keyval("cmd_stream", _db.cmdline.cmd_stream));
    }
}

// Answer MSG to an open.  The bus open's first answer starts the read of
// cmd_stream from the live eof, and the library carries that read across later
// re-opens from the position consumed, so a record sequenced during an outage is
// replayed.  Every other answer binds a bench stream (TrafBind).
void x2bench::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    bool bus = msg.request_id == _db.bus_rid;
    bool first = bus && !x2::IdPresentQ(_db.cmd_stream_id);
    if (first) {
        // the bus addresses its stream by the real id: the read, the routing in
        // In_Txnmsg and the publish all use it
        _db.cmd_stream_id = lib_x2prot::StripEphemeralId(msg.stream_id);
        x2::FetchFlags flags;
        x2::acklevel_Set(flags,1);
        lib_x2cli::Fetch(NextRequestId(), _db.cmd_stream_id, msg.end_seq, u64(-1), flags);
    }
    if (bus && _db.orchestrator) {
        // Report this session's proc lifecycles onto cmd_stream.  The destination belongs
        // to the session, so every bus open names it.
        x2bench::SendCmd(tempstr() << "session -update -notifystream:" << algo::strptr_ToSsim(_db.cmdline.cmd_stream));
    }
    if (first && _db.orchestrator) {
        // cmd_stream is read from this eof, so every worker hello is counted.
        // The single-run claim's outcome (ClaimOwnStep) kicks the first test.
        x2bench::ClaimPublish();
    } else if (first) {
        // the orchestrator counts a worker once it can hear the worker
        x2bench::BusPublishLine(tempstr() << _db.cmdline.wname << " hello");
    } else if (!bus) {
        x2bench::TrafBind(msg.request_id, msg.stream_id, algo::SeqType(msg.end_seq));
    }
}

// A gateway error on this process's own connection (an open refused, a publish
// to a closed partition).  lib_x2cli has already printed the gw_error line; the
// exit policy is x2bench's own (error_policy:report).  The orchestrator cannot
// drive the run without its control conn, so it ends the run failed.  A worker
// publishes the error as a `fatal` line on cmd_stream, since dying silently
// would leave the orchestrator waiting on its report.  The line rides the healthy
// conn the error arrived on, so the orchestrator aborts within one round trip,
// naming worker and reason.  Only the first error is published, because a closed
// partition rejects every later publish of the batch.
void x2bench::In_GUErrorMsg(x2::GUErrorMsg &msg) {
    if (_db.orchestrator) {
        algo_lib::_db.exit_code = 1;
        algo_lib::ReqExitMainLoop();
    } else if (!_db.fatal) {
        _db.fatal = true;
        tempstr line;
        line << _db.cmdline.wname << " fatal"
             << Keyval("reason", msg.reason)
             << Keyval("text", text_Getary(msg));
        BusPublishLine(line);
    }
}

// A GUAckMsg answers one publish.  Count any non-Success reject on the batch and
// keep the reason, so the batch report carries both to the orchestrator; the
// count is what FinishTest ends the run on.  This worker does not abort, since
// its batch still owes a report.  Under -ack every traffic publish owes the batch
// one ack, and the report waits until all are in (MaybeEmitReport).  An ack for a
// line on cmd_stream answers this worker's bus traffic and pays no debt; a
// Success one counts as n_ack.  The debt is paid by count, so it reaches zero when
// the last ack lands on any gateway or connection.  While the batch owes only
// acks, each one pushes back the ack-wait deadline (AckWaitArm), which settles
// the acks of a dropped connection.
void x2bench::In_GUAckMsg(x2::GUAckMsg &msg) {
    verblog("in " << msg);
    x2bench::FBatch *batch = x2bench::zd_batch_First();
    bool success = msg.reason.value == x2_Reason_Success;
    bool traffic = x2::StreamOf(msg.stream_id).value != x2::StreamOf(_db.cmd_stream_id).value;
    if (batch && !success) {
        batch->n_reject++;
        x2bench::FoldReason(batch->reason, msg.reason);
    }
    if (batch && traffic && _db.cmdline.ack && batch->n_ack_pending > 0) {
        batch->n_ack_pending--;
        if (success) {
            batch->n_ack++;
        }
        if (algo_lib::bh_timehook_InBheapQ(_db.th_ack_wait)) {
            x2bench::AckWaitArm();
        }
        x2bench::MaybeEmitReport();
    }
}

// Output from a cluster command this process issued over the bus: a userproc
// spawn or teardown, or a verb held in flight as an FVerb, whose lines VerbOutput
// reads.  stderr lines are surfaced, because a refused uproc spawn would
// otherwise show up only as a hello-barrier shortfall.  Other output is
// verbose-only.
void x2bench::In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg) {
    algo::strptr logcat = logcat_Getary(msg);
    algo::strptr text   = text_Getary(msg);
    x2bench::FVerb *verb = x2bench::ind_verb_Find(msg.request_id);
    ind_beg(algo::Line_curs, line, text) {
        if (verb) {
            x2bench::VerbOutput(*verb, msg.proc_id, logcat, line);
        }
        if (logcat == "stderr") {
            // wname-prefixed like every cmd_stream record, so the dashboard feed surfaces a
            // refused spawn
            BusReportLine(tempstr() << _db.cmdline.wname << " x2bench.cmderr"
                          << Keyval("from",msg.proc_id) << Keyval("text",line));
            // A refusal that names an option means an older cluster, and is fatal: a teardown
            // `userproc <name> -del` answered "unknown option value:-del" leaves every uproc alive.
            vrfy(algo::FindStr(line, "unknown option") < 0, tempstr()
                 << "x2bench: the cluster refused a verb this binary sent -- it is running an older release"
                 << Keyval("from", msg.proc_id) << Keyval("text", line));
        } else if (!verb) {
            verblog("x2bench.cmdout"<<Keyval("from",msg.proc_id)<<Keyval("text",line));
        }
    }ind_end;
}

// Command completion from the gateway.  A verb held in flight ends here
// (VerbDone), releasing the kick or the held exit.  A reader's read ends here
// too, and the reader fetches what it owes next (FetchEnd).  MaybeQuit performs
// the deferred run quit once the queue is exhausted.
void x2bench::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
    verblog("in " << msg);
    if (x2bench::FVerb *verb = x2bench::ind_verb_Find(msg.request_id)) {
        x2bench::VerbDone(*verb);
    } else {
        x2bench::FetchEnd(msg.request_id);
    }
    x2bench::MaybeQuit();
}

// A record MSG that a read delivered.  A record of cmd_stream carries control
// lines (text Records) and the platform's notifications about the pool's uprocs;
// a record of any other stream is bench traffic, which a worker counts
// (OnTrafRecord).
void x2bench::In_Txnmsg(x2::Txnmsg &msg) {
    bool is_bench = !_db.orchestrator && x2::StreamOf(msg.stream_id).value != _db.cmd_stream_id.value;
    if (is_bench) {
        x2bench::OnTrafRecord(msg);
    } else {
        ind_beg(x2::Txnmsg_payload_curs, record, msg) {
            ams::MsgHeader *payload = &record;
            if (x2::RawMsg *rec = x2::RawMsg_Castdown(*payload)) {
                algo::strptr line = algo::memptr_ToStrptr(data_Getary(*rec));
                if (ch_N(line) && line.elems[line.n_elems - 1] == '\n') {
                    line.n_elems--;
                }
                // the orchestrator consumes worker hellos and reports; a worker consumes begin
                // and quit directives
                if (_db.orchestrator) {
                    x2bench::OrchestratorOnBusLine(line);
                } else {
                    x2bench::WorkerOnBusLine(line);
                }
            } else {
                // The platform's notifications about the pool's uprocs are typed messages and reach
                // their handler through the usual dispatch.
                x2bench::In_DispatchVoid(*payload);
            }
        }ind_end;
    }
}

// Emit one run-report line to the local log and, on the orchestrator, to
// cmd_stream, so any observer of the run sees the same record without parsing
// stdout.  Workers keep their lines log-only, since a whole pool publishing
// reports would spam the coordinating stream.
void x2bench::BusReportLine(algo::strptr line) {
    prlog(line);
    if (_db.orchestrator) {
        BusPublishLine(line);
    }
}

// Append FRAG, one or more attrs with no leading separator, to the bus line LINE,
// which begins with HEAD.  When FRAG would carry LINE past 16 KB, LINE first goes
// out marked more:Y and starts again from HEAD, so the receiver joins a long
// directive at the line with no more.  The bound is a quarter of the default
// maxpayload, because a publish past the topology's own is dropped along with its
// connection.
void x2bench::BusLineAdd(algo::cstring &line, algo::strptr head, algo::strptr frag) {
    if (ch_N(line) > ch_N(head) && ch_N(line) + ch_N(frag) > 16384) {
        x2bench::BusPublishLine(tempstr() << line << Keyval("more", "Y"));
        line = head;
    }
    line << "  " << frag;
}

// Publish LINE as a RawMsg on cmd_stream.  Drops the message silently if the conn
// isn't ready yet; retry once _db.cmd_stream_id is set.
void x2bench::BusPublishLine(algo::strptr line) {
    lib_x2cli::FConn *conn = x2::IdPresentQ(_db.cmd_stream_id) ? lib_x2cli::StreamConn(_db.cmd_stream_id) : NULL;
    if (!conn) {
        // the line can hold an open directive's token, so the log names its size alone
        verblog("x2bench.bus_not_ready" << Keyval("bytes", elems_N(line)));
    } else {
        // Frame the UGPubMsg header into msgbuf, then append the Record payload.
        // RawMsg_FmtAppend may grow msgbuf, so re-read the header to stamp its length.
        x2bench::UGPubMsg_FmtByteAry(_db.msgbuf, lib_ams::_db.proc_id, NextRequestId(),
                                     _db.cmd_stream_id, algo::CurrUnTime(), algo::memptr());
        x2bench::RawMsg_FmtAppend(_db.msgbuf, algo::strptr_ToMemptr(line));
        ((x2::UGPubMsg*)_db.msgbuf.ary_elems)->length = u32(_db.msgbuf.ary_n);
        lib_x2cli::PubWrite(*conn, _db.cmd_stream_id, ary_Getary(_db.msgbuf));
    }
}
