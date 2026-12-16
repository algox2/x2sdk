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
// Header: include/x2bench.h
//

#include "include/gen/x2bench_gen.h"
#include "include/gen/x2bench_gen.inl.h"
// dev.netproto's generated constants: -netproto names a protocol by the key of
// a dev.netproto row, and code says which one by dev_Netproto_netproto_*.
#include "include/gen/dev_gen.h"
#include "include/gen/dev_gen.inl.h"
// lib_x2cli's connection: the worker takes each connection's drain and loss.
#include "include/gen/lib_x2cli_gen.h"

namespace x2bench { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/x2bench/bus.cpp
    //

    // A platform notification about one of this pool's uprocs, delivered on
    // cmd_stream because the orchestrator's session owns the workers and names
    // cmd_stream as its destination.  Only the orchestrator acts on it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_ProcStateMsg(x2::ProcStateMsg &msg); // dmmeta.dispatch_msg:x2bench.In/x2.ProcStateMsg

    // Allocate the next request id from the per-process monotonic counter.
    x2::RequestId NextRequestId();

    // Send a command line to the cluster on the live bus connection, as x2cli does: a
    // UGCmdMsg with a fresh request_id and no target proc, which the gateway fans out
    // to every proc matching the command's `at:` pattern.  Return the request_id; the
    // caller matches the completing GUEndRequestMsg, and the command's GUCmdOutputMsg
    // lines, against it.  This spares a heavyweight x2cli subprocess and connection.
    x2::RequestId SendCmd(algo::strptr cmdline);

    // TRUE when this process holds a batch it has not yet reported.  The begin
    // directive gives a worker its batch as an FBatch record, and the report
    // retires it (MaybeEmitReport).
    bool BatchOwedQ();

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
    void SetSessionBound();

    // Bring up the lib_x2cli connection to the bus gateway at GW and request dispatch
    // of inbound messages through MsgCb.  Both roles subscribe cmd_stream from its
    // live eof (the open response's end_seq), so neither re-reads the backlog of a
    // perfcmd shared across runs.
    void BusBeginConnect(algo::strptr gw);

    // Open cmd_stream for write through the library, once, as the connection comes
    // up.  Every process reads the bus and publishes control lines onto it
    // (BusPublishLine), so it opens for write, which carries the read role, and many
    // writers share the bus.  The library repeats the open after a lost connection.
    // The first answer starts the bus read (In_GUOpenStreamResponseMsg), which the
    // library carries across every later re-open.
    void BusOpenStream();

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
    void ReleasePool();

    // Arm the pool's hello barrier: HelloTimeout fires -hellosec from now.  Arm it after
    // the spawn, because on a remote gateway the spawn's per-worker userproc round trips
    // can outlast the deadline.  A pool whose every worker joins or dies releases
    // before it, so the bound costs time only when a worker hangs.
    void ArmHelloDeadline();

    // Publish this run's claim on cmd_stream once the orchestrator's bus
    // subscription is armed; the claim's committed echo (ClaimEcho) arms the answer
    // window.
    void ClaimPublish();

    // Own claim echoed back: the claim is committed, so the answer window starts
    // here and a slow bus cannot shrink it.
    void ClaimEcho();

    // A foreign orchestrator's claim.  As owner, re-assert our claim so the newcomer
    // backs off; in any earlier state the env is contested and this run exits naming
    // the other claimant.
    void ClaimForeign(algo::strptr wname);

    // Answer MSG to an open.  The bus open's first answer starts the read of
    // cmd_stream from the live eof, and the library carries that read across later
    // re-opens from the position consumed, so a record sequenced during an outage is
    // replayed.  Every other answer binds a bench stream (TrafBind).
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:x2bench.In/x2.GUOpenStreamResponseMsg

    // A gateway error on this process's own connection (an open refused, a publish
    // to a closed partition).  lib_x2cli has already printed the gw_error line; the
    // exit policy is x2bench's own (error_policy:report).  The orchestrator cannot
    // drive the run without its control conn, so it ends the run failed.  A worker
    // publishes the error as a `fatal` line on cmd_stream, since dying silently
    // would leave the orchestrator waiting on its report.  The line rides the healthy
    // conn the error arrived on, so the orchestrator aborts within one round trip,
    // naming worker and reason.  Only the first error is published, because a closed
    // partition rejects every later publish of the batch.
    // void In_GUErrorMsg(x2::GUErrorMsg &msg); // dmmeta.dispatch_msg:x2bench.In/x2.GUErrorMsg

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
    // void In_GUAckMsg(x2::GUAckMsg &msg); // dmmeta.dispatch_msg:x2bench.In/x2.GUAckMsg

    // Output from a cluster command this process issued over the bus: a userproc
    // spawn or teardown, or a verb held in flight as an FVerb, whose lines VerbOutput
    // reads.  stderr lines are surfaced, because a refused uproc spawn would
    // otherwise show up only as a hello-barrier shortfall.  Other output is
    // verbose-only.
    // void In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg); // dmmeta.dispatch_msg:x2bench.In/x2.GUCmdOutputMsg

    // Command completion from the gateway.  A verb held in flight ends here
    // (VerbDone), releasing the kick or the held exit.  A reader's read ends here
    // too, and the reader fetches what it owes next (FetchEnd).  MaybeQuit performs
    // the deferred run quit once the queue is exhausted.
    // void In_GUEndRequestMsg(x2::GUEndRequestMsg &msg); // dmmeta.dispatch_msg:x2bench.In/x2.GUEndRequestMsg

    // A record MSG that a read delivered.  A record of cmd_stream carries control
    // lines (text Records) and the platform's notifications about the pool's uprocs;
    // a record of any other stream is bench traffic, which a worker counts
    // (OnTrafRecord).
    // void In_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:x2bench.In/x2.Txnmsg

    // Emit one run-report line to the local log and, on the orchestrator, to
    // cmd_stream, so any observer of the run sees the same record without parsing
    // stdout.  Workers keep their lines log-only, since a whole pool publishing
    // reports would spam the coordinating stream.
    void BusReportLine(algo::strptr line);

    // Append FRAG, one or more attrs with no leading separator, to the bus line LINE,
    // which begins with HEAD.  When FRAG would carry LINE past 16 KB, LINE first goes
    // out marked more:Y and starts again from HEAD, so the receiver joins a long
    // directive at the line with no more.  The bound is a quarter of the default
    // maxpayload, because a publish past the topology's own is dropped along with its
    // connection.
    void BusLineAdd(algo::cstring &line, algo::strptr head, algo::strptr frag);

    // Publish LINE as a RawMsg on cmd_stream.  Drops the message silently if the conn
    // isn't ready yet; retry once _db.cmd_stream_id is set.
    void BusPublishLine(algo::strptr line);

    // -------------------------------------------------------------------
    // cpp/x2bench/cmd.cpp
    //

    // Sort cd_stream (this test's streams) into a stable name order, so the
    // round-robin assignment in AssignWork spreads streams the same way every run.
    // c_stream is scratch for the sort.
    void SortStream();

    // Rebuild the placement table (place, ind_place) from the current test's
    // resolved proc groups (Main_Stream): one row per placement class they name,
    // wanting the workers the groups of that class add up to.
    void PlaceBuild();

    // Delete every home.  A stream marks its membership in a home's list and the mark
    // survives the home's deletion, so empty each list first; otherwise the stream's
    // next home refuses it.
    void HomeClear();

    // TRUE if the live pool holds, for every placement class the current test wants
    // (PlaceBuild), at least as many workers as the test wants of it, and, for a
    // homed class (PlaceHomedQ), at least as many on each node.  A pool spawned for
    // streams appended elsewhere is respawned, since a uproc cannot move nodes.
    bool PoolCoversQ();

    // Build the worker pool the current test wants (PlaceBuild): for each placement
    // class, that many stem-cell processes.  A socket class that names no gateways
    // hands every worker the whole roster under home, so each stream is published
    // through a gateway on the node that appends it.  A class that names gateways
    // without a policy deals them round-robin, one per worker, or over the pinned
    // node's alone.  A worker has no role or streams until an open directive reaches
    // it (AssignWork, per test), and it lives until the pool is torn down.  A later
    // test reuses the pool while it holds enough workers of every class
    // (PoolCoversQ; the spares idle) and respawns it otherwise (RebuildPool).
    void Main_Cmd();

    // Print the current test's stream-assignment map: one row per participating
    // worker (name, gateway, then one column per stream: W if the worker writes
    // that stream, R if it reads it, '.' otherwise).  Streams are columns in
    // cd_stream order, with a legend mapping each index to its name below.
    // Node a worker runs on, for the roster and the missing-worker report.  A TCP
    // worker runs on the worker host the orchestrator ssh'd it to (p_benchhost), or
    // the local box when that is unset.  A worker on an shm twin runs as a uproc on
    // its gateway's node, so name <topo>.x2-<nodeidx> of the assigned gwport.
    tempstr WorkerNodeName(x2bench::FChild &child);

    // Assign each proc group's workers their streams and open directives.  The work,
    // the stream groups and the -nmsg budget, is fixed and whoever joined shares it.
    // Walking the resolved groups in order, each claims a block of the joined roster
    // (scaled down if fewer joined than asked) and its workers get the read streams
    // of the group's input (c_istream) and the write streams of its output
    // (c_stream); a group with both is an echo.  wcmd carries the message size and
    // each traf's share of its group's pace; the pace divides over a reader's read
    // slots, or over a pure producer's write slots.  The per-batch quotas (rquota,
    // wquota) go on each begin.  Runs once per test.
    void AssignWork();

    // -------------------------------------------------------------------
    // cpp/x2bench/main.cpp
    //

    // Begin batch BATCH_NO across every participant (every worker assigned to a
    // stage this test), at one instant a tenth of a second from now.  The begin
    // reaches workers at different moments, and a late copy would count that spread
    // as batch time, so each worker holds the start instant and the window opens on
    // every worker together.  The margin covers the bus delivery and lies outside the
    // window.  A worker that receives the begin after the instant starts at once.
    void PublishBatch(u32 batch_no);

    // Arm the ready-barrier deadline: ReadyTimeout fires 120s from now unless every
    // joined worker reports ready first (MaybeStartBatch disarms it).  The barrier
    // covers a plain reconcile (seconds) and a pool respawn on a cluster still
    // settling from its restart (tens of seconds; a 30s deadline lost 6 of 8 shm
    // workers).  120s covers both and names a hang at a tenth of the citest budget.
    void ArmReadyDeadline();

    // Release the per-test ready barrier: once every worker has reported ready,
    // publish batch 0 (timing starts here, excluding the reconcile/open latency).
    void MaybeStartBatch();

    // Carry REASON into ACC, which holds the reject reason a batch, or a whole run,
    // is remembered by.  Success means no reject has been seen yet, so only it is
    // replaced.  The first reject is kept, because a closed partition refuses every
    // later publish and a session without write rights is refused while it holds the
    // path open, so the last reason says only that the worker kept publishing.
    void FoldReason(x2::Reason &acc, x2::Reason reason);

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
    void MarkChildDead(x2bench::FChild &child, algo::strptr by, algo::strptr reason);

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
    void OrchestratorOnProcState(x2::ProcStateMsg &msg);

    // Bus message handler, fired from bus.cpp::In_Seqmsg for each Record on
    // cmd_stream when running as the orchestrator.  Each line is
    // `<wname> report.x2bench  role:pub|sub  ...` (a per-batch worker report) or an
    // echoed begin/quit directive (wname "begin"/"quit", matching no child and
    // verblogged; the quit echo is the pool teardown barrier).  Every participant's
    // report counts toward the batch's PUB and SUB, and the batch ends once every
    // participant has reported (BatchDoneQ).
    void OrchestratorOnBusLine(algo::strptr line);

    // Load FNAME's atfdb.benchhost rows into x2bench.FDb.benchhost, one per row.  The
    // orchestrator reads <initdir>/data/atfdb/benchhost.ssim of the instance x2cfg
    // describes (GuessGw has read it).  A missing file leaves the table empty, and every
    // socket worker runs on this host.  A line that is not an atfdb.benchhost row stops the run, naming the
    // file and the line.
    void LoadBenchhost(algo::strptr fname);

    // Orchestrator (proc x2bench-0-0, runs on the dev box): connects once to the
    // control-plane gateway (GuessGw, as x2cli does), builds the test queue (every
    // matching benchtest, or one synthetic test from the cmdline), and drives
    // cmd_stream in MainLoop.  Both ends subscribe cmd_stream from its live eof.  Once
    // subscribed, the first test is kicked (StartQueue), which builds a worker pool
    // placed as that test's stages ask; the test starts once every worker hellos
    // (PoolReady).  A later test reuses the pool while it covers the placement and
    // otherwise tears it down and respawns (RebuildPool).
    void RunOrchestrator();

    // Stop this run's worker pool: one del per uproc member, addressed by the uproc
    // name.  A TCP member dies with the stdin pipe this process holds, which closing
    // its child record closes.  Addressing the platform, not the worker, makes one
    // request enough: a directive on the shared command stream is addressed by wname
    // and a late one would reach a successor that reuses the name, while a del names a
    // userproc the platform holds, and the platform stops exactly the incarnation
    // running under it.  Every worker understands the del, because the platform ends
    // the worker's main loop (lib_ams::Terminate) instead of killing it.  Recording
    // the request on the child keeps its departure from reading as a death.
    void StopPool();

    // TRUE while a worker this teardown asked to stop has not yet been reported
    // gone.  The child rows record the request, so the answer is a question about
    // them.
    bool PoolStoppingQ();

    // The old pool is gone (or its deadline passed): drop what is left of it, then spawn
    // the new one, which must start from an empty child table, or, at the run's end
    // (pool_state end), exit the main loop, so every worker that reported its departure
    // is gone before the run ends; a worker that missed the deadline is left behind.
    void PoolStopDone();

    // The pool this teardown asked to stop did not all report gone in time.  A worker
    // still alive under a reused wname would answer its successor's directives, so
    // print a line and go on without it (PoolStopDone): between tests the run spawns
    // the next pool, at the run's end it exits, because waiting here would turn a
    // supervisor's silence into a hang.
    void PoolStopTimeout();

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
    void RebuildPool();

    // Stop the worker pool (StopPool), enter POOL_STATE, teardown before a respawn or
    // end at the run's end, and wait for every stopped worker's departure, which its
    // supervisor reports (OrchestratorOnProcState), for up to 10 seconds
    // (PoolStopTimeout); PoolStopDone then spawns or exits as POOL_STATE says.  A pool
    // with no uproc worker has no departure to wait for: a TCP pool dies with the stdin
    // pipes its child rows hold, and a startup has no pool at all.
    void PoolStopWait(x2bench_PoolstateEnum pool_state);

    // Spawn the worker pool, once the orchestrator has subscribed cmd_stream.  A
    // worker with an shm twin is a uproc on its gateway's x2sup; any other is a socket
    // worker, dealt round-robin over the instance's worker hosts or run on this host,
    // and this process holds its stdin so it dies when the run ends.
    void SpawnPool();

    // Refuse NETPROTO, the protocol of the command line or of a benchtest row, unless the data
    // plane speaks it: x2 natively, or a facade x2bench has a client for (nats, otlp).
    void CheckNetproto(algo::strptr netproto);

    // Run x2bench in the role the command line names (MainRole).
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:x2bench

    // -------------------------------------------------------------------
    // cpp/x2bench/meta.cpp
    //

    // Return the flow of TEST at position IDX, or NULL when the test has none there.
    x2bench::FBenchflow *FindFlow(x2bench::FBenchtest &test, u32 idx);

    // Build the flow at position IDX of TEST from TEXT, the compact form one -flow
    // argument carries: the source, the destination, then key:value attributes, all
    // comma-separated.  The generated ssim reader for atfdb.Benchflow reads the
    // attributes, so an attribute the table gains is settable from the command line
    // and a misspelled one is refused.  An attribute naming source, dest or benchflow
    // is refused, since the positions and the test give those, and a word with no
    // colon is refused by name.  The row lands on TEST's flow list.
    void ParseFlowArg(x2bench::FBenchtest &test, u32 idx, algo::strptr text);

    // Return FLOW as the text one -flow argument carries, which ParseFlowArg reads
    // back into the same flow: the source and the destination, then KEY:VALUE for
    // every attribute whose value differs from a new row's, comma-separated.  The
    // generated printer of atfdb.Benchflow supplies the attributes.  The row's key is
    // left out because the -flow position decides it, and so is the comment.  A value
    // holding a comma is quoted.
    tempstr FlowArg(x2bench::FBenchflow &flow);

    // Resolve TEST's flows into the proc groups and stream groups its pipeline is made
    // of, each proc group linked to the stream group it reads and the one it writes,
    // and name the streams of every literal stream group.  Re-runnable: the previous
    // test's groups and streams are destroyed first.  Flows are walked by position,
    // because a flow may name a group only after another flow has bound it.  No
    // cluster query happens here, so every refusal a flow list earns comes at queue
    // time and under -mode:list: the per-flow shape checks, then a stream two groups
    // claim, then a cycle.
    void ResolveFlows(x2bench::FBenchtest &test);

    // Match every regex stream group against the streams the cluster already holds,
    // adding each to cd_stream and to the group.  A literal group is materialized
    // during resolution, and only a regex asks the cluster, so this waits until a test
    // starts while resolution and DeriveTopo run at queue time.
    void ExpandStreams();

    // Derive from TEST's flows the totals the pool and the results table need before
    // the test runs: nworker (the whole pool, summed over every proc group) sizes the
    // pool; npub/fanin and nsub/fanout describe the endpoint producer and consumer
    // groups.  An intermediate echo group counts toward nworker only, and AssignWork
    // places it from the group list.
    void DeriveTopo(x2bench::FBenchtest &test);

    // TRUE when this run moves its measured traffic over a facade protocol (nats, otlp):
    // any -netproto other than x2.  A facade worker's client moves its data, so it opens
    // no native stream and holds no pace.
    bool FacadeNetprotoQ();

    // Return NETPROTO's carrier: the netproto whose gateway ports carry it, by its
    // dev.netprotocarrier row (otlp rides http), else NETPROTO itself.
    tempstr CarrierNetproto(algo::strptr netproto);

    // Return the SQL regex of the gwports a worker of ATTACH speaking NETPROTO uses: a socket
    // worker the ports of NETPROTO's carrier (CarrierNetproto), an shm worker the node's shm
    // twin of its sibling TCP gateway, which gives the same roster either way.
    tempstr GwportRegxForNetproto(algo::strptr netproto, x2::Attach attach);

    // Run TEXT, x2cli commands one to a line, against the bench's cluster as root, and return
    // the exit status.  OUT, when given, takes what they printed, and their stderr too with
    // ERR; without OUT, stderr goes to the bench's own.
    int X2cliRun(algo::strptr text, algo::cstring *out, bool err);

    // Print, at a batch's first stall, the row of every gateway connection that holds a read or
    // whose session holds a produce (x2gw conn -stats: hold, hold age, rewake count, the gating
    // grant's counts, the session's oldest produce), while the stalled workers' connections still
    // stand, so the job log shows the state a stuck batch is in.  A connection that reads freely
    // and owes nothing is left out, which keeps the table to the conns the stall can involve.
    void StallConnDump();

    // Delete every cut an earlier x2bench run left under /cut/x2bench, so a run's cuts
    // hold retention only until the next run starts.  Called once at orchestrator
    // startup.
    void DeleteBenchCut();

    // Ensure the command stream exists.  Orchestrator and workers open it from its
    // live eof (the open-response end_seq), so a perfcmd shared across runs is
    // harmless.  Called once at orchestrator startup, since the bus persists across
    // tests.
    void CreateCmdStream();

    // Refuse TEST when the cluster's store volumes lack the room it writes.  The test writes
    // its own nmsg records (the row's count, or -nmsg over it) of its own msgsize bytes plus a
    // 64-byte record header, once per commit copy (the largest ncmt of the part view).  Each
    // volume keeps its reserve (reserve_mb of the storage view) free, below which x2cmt holds it
    // and the test stalls, so a volume's room is its avail_gb less its reserve.  Volumes that
    // share a filesystem share one room: a volume whose store directory stands on this host (the
    // relative paths of an x2sup -temp cluster) is keyed by the device of that directory, and
    // the volumes of one device hold the room of the tightest of them.  Every other volume is
    // keyed by its storage name (node and path), which each committer of the node lists once;
    // so on a cluster whose nodes run on their own hosts each store directory counts once.  The test's bytes are compared with the room summed over the
    // filesystems.  A spread uneven enough to fill one volume first meets the reserve hold.  A
    // cluster with no store volume (every row RAM) holds nothing on disk and passes.
    void DiskRoomCheck(x2bench::FBenchtest &test);

    // Resolve TEST's flows into proc group and stream group records, match the regex
    // stream groups against the cluster, and create the real streams on it.
    // Re-runnable: resolution destroys the previous test's groups and streams first.
    void Main_Stream(x2bench::FBenchtest &test);

    // Cmdline for an x2cli invocation targeting the bench's cluster: set the
    // orchestrator's -gw on X2CLI so every helper query lands on the cluster the bench
    // runs against and not whatever GuessGw picks from the local environment, and its
    // -tlsconf, since the helper sends the bench's token over the same dial.  The helper
    // asks for the run's -hbtimeout, as every connection of the run does: it is a
    // single-threaded client too, and a disk that stalls its writes stops its loop as long.
    tempstr X2cliCmdline(command::x2cli &x2cli);

    // Ask the addressed cluster for its name and keep it in _db.clustername.  This is
    // the first contact of the run, with a short connect budget (one 5 s dial per
    // gateway, no retry pass), so an unreachable gateway stops the run within seconds
    // and x2bench.connect_error names the address.  The address is the gateway's ctrl
    // address (x2cfg -p); run x2bench from a node inside the env, for example an x2w node.
    void ProbeCluster();

    // TRUE if GWPORT is a synthesized shm endpoint (gwproto x2shm): a worker assigned
    // to it runs as a uproc on the gateway's node and reaches the gateway over the
    // x2sup-wired shm bridge instead of a TCP socket.
    bool GwportShmQ(x2bench::FGwport &gwport);

    // Parse the node list WRITTEN, node indexes joined by '|' such as "0" or "1|2",
    // each a non-negative integer with no empty item, into its canonical form in
    // NODESET: sorted, each once.  TRUE when WRITTEN parses; an empty list is valid
    // and means every node.  The canonical form keys a placement class and is what
    // NodeInSetQ walks, so two spellings of one set are one class.
    bool NodeSetCanon(algo::strptr written, algo::cstring &nodeset);

    // TRUE if node NODEIDX is in the canonical node set NODESET (NodeSetCanon), or
    // NODESET is empty and so names every node.
    bool NodeInSetQ(algo::strptr nodeset, i32 nodeidx);

    // Parse the gateway list WRITTEN, a flow's gw attribute in the grammar -gw takes
    // (selectors joined by '|', policy words, the two separated by commas), into its
    // canonical form in GWSET: sorted selectors, each once, then the policy word behind
    // a comma.  TRUE when WRITTEN parses; an empty list is valid and names every
    // gateway of the attachment with no policy.  Two spellings of one list are one
    // placement class.  An address and a socket path are refused, because a bench flow
    // chooses among the cluster's gateways, and the roster names those.
    bool GwSetCanon(algo::strptr written, algo::cstring &gwset);

    // The policy word of GWSET (GwSetCanon), empty when it names none.
    algo::strptr GwSetPolicy(algo::strptr gwset);

    // Return the policy that places the workers of a class whose gateway set is GWSET
    // (GwSetCanon): the set's own policy word, and home when GWSET is empty, so a flow
    // that names no gateway puts each stream where it is appended on either
    // attachment.  A set that names gateways without a policy returns random, since
    // its gateways are dealt one per worker.
    x2::Gwselect GwSetGwselect(algo::strptr gwset);

    // TRUE if the gateway at proc GWNO on node NODENO is one of GWSET's selectors,
    // or GWSET selects none and so names every gateway.
    bool GwInSetQ(algo::strptr gwset, i32 nodeno, i32 gwno);

    // TRUE when GWPORT binds on the control plane.  The gwport suffix names the
    // network on a split-net topology (e.g. x2-ctrl-0, x2-ext-0) and its prefix is the
    // x2db.nettype.  The control plane is a low-bandwidth link that carries no client
    // data, so bench traffic stays off it.  An old-style suffix ("0") and an shm twin
    // name no plane.
    bool CtrlGwportQ(x2bench::FGwport &gwport);

    // Select the worker roster for a placement class: c_gwport receives every known
    // data endpoint (gwproto x2, the synthesized x2shm twin, or the carrier of the run's
    // facade netproto: nats, or http for otlp) matching GWPORT
    // that is not on the control plane (CtrlGwportQ), and on the nodes NODES lists
    // alone when the list is not empty.  The gwport pool persists across pools and the
    // roster is rebuilt from it per class.  GWSET narrows it to the gateways its
    // selectors name (GwSetCanon), which gives a flow a gateway of its own.
    void BuildRoster(algo::strptr gwport_regx, algo::strptr nodes = algo::strptr(), algo::strptr gwset = algo::strptr());
    void Main_Gwport();

    // -------------------------------------------------------------------
    // cpp/x2bench/nats.cpp
    //

    // TRUE when this worker moves its measured traffic over the NATS facade: the
    // run was given -netproto:nats, and the orchestrator passed it down on the
    // command line.
    bool NatsNetprotoQ();

    // Resolve the client this worker's traffic rides, and check the orchestrator
    // told it where the facade is.  Both are conditions of the run, so answer them
    // once at startup; a worker that found either at its first batch would publish
    // nothing and report a stall whose cause is named nowhere.  The release's own
    // client comes first: x2rel stages dev.extpkg nats into every x2w release and a
    // worker on a node runs with that release as its working directory, so
    // `usr/bin/nats` there is the pinned version, where each node's PATH could differ
    // within one run.  A workstation run takes the installed client, and the line says
    // which one was found.
    void NatsInit();

    // Start TRAF's client for the open batch and leave it running.  The call returns
    // at once, because the client is a process that blocks on its own acks where a
    // step may not, and cd_traf_reap notices it has finished.  The traf stays on the
    // batch's active list until then, which holds the batch open.  The measurement
    // file is removed first, since a client that fails to start would leave the
    // previous batch's file, and crediting it would report that traffic twice.
    void NatsSpawnTraf(x2bench::FTraf &traf);

    // Kill whatever clients this worker still has running, as process groups: a client
    // is a `bash -c` and the nats binary under it, so killing the shell alone would
    // leave the publisher behind.  Called where the worker ends, because an orphaned
    // client keeps publishing and the next run would measure its traffic too.
    void NatsKillClients();

    // Reap every nats client that has finished and credit what it reported, then close
    // the batch if that was the last one it waited for.  The step recurs because a
    // process exit has no descriptor to select on.  A traf leaves the batch's active
    // list here, so the pass that credits the last traf emits the report.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_traf_reap_Step(); // dmmeta.fstep:x2bench.FDb.cd_traf_reap

    // Create the JetStream stream that captures each of this test's bench subjects, so
    // a publish to one is stored and acknowledged.  A subject no stream captures is
    // dropped with a +OK, and a bench that skipped this would measure how fast the
    // gateway discards and clear every gate downstream.  The orchestrator does this
    // before the workers begin, sending every create at once in one script that waits
    // for all: a create is a round trip of about half a second from outside the site,
    // and 64 in a row held the orchestrator's connection silent for 30 s until the
    // control gateway dropped it as idle.  Concurrent creates cost about one round
    // trip.  A refused create names its stream on stderr, and the run stops.  The
    // client is the reference one, so the facade serves the create an ordinary NATS
    // client sends.
    void NatsCreateStreams();

    // -------------------------------------------------------------------
    // cpp/x2bench/otlp.cpp
    //

    // TRUE when this process runs an otlp run: -netproto:otlp, which the orchestrator
    // passes down on each worker's command line.
    bool OtlpNetprotoQ();

    // Make, for each stream of the test, the bench principal the OTLP route writes it as:
    // the user (a second run finds it made, and its refusal is ignored), a write grant on
    // the stream that leaves it open to the bench's readers (lib_otlp::AddSinkAcl), the
    // sink rows (lib_otlp::GetSinkRows): the stream's dedup window and the x2db.otlpsink row, written to /sys/req with x2write, and a
    // write token that expires in a day, which the open directive hands the writers.  A
    // principal takes one token per run (FDb.otlptoken), which OtlpRevoke revokes as the run
    // ends, however the loop ends; only a run that a signal kills leaves its tokens to expire.  The first token user -create
    // mints is revoked at once.  The users, grants and sink rows stay for the next run, since a
    // principal's name derives from its stream's path.  A refused grant, or a stream with no token, stops the run, naming the stream,
    // since its writers could not sign their exports.  Synthetic /dev/ streams have no sink
    // and are skipped.
    void OtlpProvision();

    // Revoke each write token this run made for its otlp bench principals (FDb.otlptoken),
    // as the orchestrator's run ends; a refusal is reported, and the token expires within a day.
    void OtlpRevoke();

    // Check this worker's otlp setup: its endpoint, and the otlptraf client beside x2bench
    // (bin/otlptraf, which every release that holds x2bench stages).  The endpoint is -datagw,
    // which a worker without -client_endpoint must have; otlptraf checks an -client_endpoint when it starts.
    void OtlpInit();
    void OtlpSpawnTraf(x2bench::FTraf &traf);

    // Credit TRAF with the items and bytes its otlptraf run sent and the gateway took: the
    // units (report.otlptraf.n_unit: traces, log records or metrics) and the bytes of the
    // report.otlptraf line of its log.  Each item the run was handed (FTraf.otlp_run) that the
    // gateway did not take is a reject: under the reason of the first otlptraf.fail line when
    // an export failed, with the log's last line when the run exited nonzero or wrote no
    // report (one reject at least, even when every item landed), else with the two counts.  The batch's time runs from its first run's spawn to now.
    // Return TRUE when the batch has items left for another run and this one lost none.
    bool OtlpCreditTraf(x2bench::FTraf &traf);

    // -------------------------------------------------------------------
    // cpp/x2bench/test.cpp
    //

    // Copy each atfdb.benchcapopt row onto the benchcap it extends, as its client_endpoint and
    // client_opts.  The table is sparse: a baseline captured with no such option has no row
    // and keeps both empty.  A row whose key names no benchcap stops x2bench, naming the key.
    void LoadBenchcapopt();
    void ResolveCapname();

    // The queue is empty: print the results table, stop the worker pool, and exit
    // MainLoop once every worker has departed (PoolStopWait), so the run ends no later
    // than its workers and a cluster stop that follows meets none of them.  A test that
    // failed its gate exits non-zero (the CI gate).  Called from
    // NextTest when it exhausts the queue.  The exit holds until every verb in flight
    // has ended (zd_verb; In_GUEndRequestMsg re-enters here), because exiting during a
    // failed pass's counter dump would drop its one diagnostic.  The failure is an
    // exit code and an error line, not a thrown exception: a held exit runs inside a
    // message handler, and an exception cannot cross the generated dispatch (an
    // unoptimized build ends in std::terminate, exit 134, where the gate means exit 1).
    void MaybeQuit();

    // Start the benchtest at the head of cd_benchtest_start, once the worker pool is
    // ready (pool_state; KickTest respawns the pool when it lacks a class the test
    // wants, PoolCoversQ) and every verb the test began with (the cache clear and
    // probe) has ended (zd_verb; VerbDone).  This is the one site that loads a test's
    // volume into the cmdline, prints the benchtest record, and reconciles participants
    // (AssignWork).  Timing for batch 0 starts once every participant reports ready
    // (MaybeStartBatch), so reconcile latency is excluded.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_benchtest_start_Step(); // dmmeta.fstep:x2bench.FDb.cd_benchtest_start

    // Return the comment line that runs TEST alone from the command line, as
    // `# x2bench -flow:... -nmsg:...`: TEST's flows in order, its message count, size,
    // batch count, protocol, client endpoint and client options, and this run's options that
    // change what a test does (the input, the command stream, the acklevel, the publishing
    // bounds, the cut, local workers and the principal).  Options that pick tests, drive a session or compare against
    // a baseline are left out, and so is a token, which the line never prints.
    tempstr ReproCmdline(x2bench::FBenchtest &test);

    // Send CMDLINE on the bus connection for PURPOSE, on behalf of TEST (NULL for a
    // verb no test owns), and hold it in flight until its end-of-request arrives:
    // VerbOutput reads its answers and VerbDone acts on them.  A kick and the exit wait
    // for the in-flight list to empty (zd_verb).
    x2bench::FVerb &SendVerb(x2bench::Purpose purpose, algo::strptr cmdline, x2bench::FBenchtest *test);

    // One line of VERB's output, from PROC_ID under LOGCAT, read for what the verb was
    // sent for.  A clear is answered by each txn's x2txn.evict line; a probe by each
    // txn's x2rest.Txn row, whose largest cache_max decides a refill premise; a diag
    // dump's lines print as x2bench.diag, to land in a CI log.  A leg answering on
    // stderr marks the verb refused, or timed out when the line is the gateway's
    // "timed out:"; a node recorded down answers as a refusal.
    void VerbOutput(x2bench::FVerb &verb, ams::ProcId proc_id, algo::strptr logcat, algo::strptr line);

    // VERB's end-of-request arrived: act on what its answers said, then forget it.  A
    // clear leaves the reading cold when a txn emptied its cache and no leg refused.  A
    // refusal is the principal lacking w on /sys/cap/cache; the test runs anyway
    // against whatever the tests before left warm, and the reading says so, so a cmp
    // fails it and a capture records it.  A probe leaves the cache the test is
    // measured against on the reading and says when it is not the one the test asked
    // for.  Both assert and neither enforces, since an instrument that reconfigured
    // what it measures could not be read as evidence about either.
    void VerbDone(x2bench::FVerb &verb);

    // Make TEST's protocol, client endpoint and client options the run's: -netproto,
    // -client_endpoint and -client_opts, which the roster, the workers, the stream setup and
    // the checks of a test's flows read.  A benchtest row carries all three, and a run from
    // the command line copies the flags into its synthesized test, so every test runs in its
    // own protocol.  A native test spawns no client, so client options there are refused.  A
    // client endpoint sends an otlp client past X2; a nats test creates its streams through
    // the gateway, so an endpoint is refused there.
    void LoadProto(x2bench::FBenchtest &test);

    // End the current test: stop the run when the cluster refused a publish, then go to the
    // next test (NextTest).
    void FinishTest();

    // Finalize the current test: clear the per-test assignment so the next test
    // reassigns cleanly, then advance cur_benchtest to the next test in
    // zd_active_benchtest and start it, or end the run when there is none.
    // zd_active_benchtest is the persistent run set that PrintResults reports, so
    // advancing is a cursor step and not a pop.
    void NextTest();

    // Pool barrier released (every worker hello'd, or a quorum at the deadline): the
    // pool is attached and the pending test may start, since cd_benchtest_start_Step
    // gates on pool_state.
    void PoolReady();

    // The bus is up (cmd_stream subscribed from its live eof): kick the first queued
    // test.  Its KickTest builds and spawns the first worker pool, startup being a
    // teardown with no old pool to quit.
    void StartQueue();

    // -mode:list: print every benchtest matching -benchtest (all when neither
    // -benchtest nor -flow is given) in the results-table format, with the -name env's
    // captured mbsec in place of run results and beneath it the command line that runs
    // each test alone.  With -flow, print the flows given on the command line, which
    // checks a flow list without a cluster.  No cluster contact; nothing runs.
    void ListTest();

    // Rewrite each benchcap row of -name from its benchrun rows (-mode:baseline), with no
    // cluster: the rows of several CI captures, loaded with acr, make one baseline.  A key
    // gated against another env's baselines (atfdb.benchbasis) is refused, as for a capture.
    void RunBaseline();

    // Build the test queue.  cmp mode queues one test per captured benchcap on this
    // env; the other driver modes queue every matching benchtest; an empty -benchtest
    // synthesizes a single test from the cmdline for a one-off run.  The synthesized
    // test carries every cmdline field the run depends on, because
    // cd_benchtest_start_Step reads nmsg and msg_size off the test record for every
    // test; a field left uncopied reads back empty.  A rate and a shape travel on the
    // flow.
    void BuildQueue();

    // -------------------------------------------------------------------
    // cpp/x2bench/worker.cpp
    //

    // Seconds until PACE next allows a message, drawn fresh at NOW so a late send's
    // jitter never accumulates into drift.  steady and poisson keep no memory between
    // calls; onoff's phase is a function of elapsed time; opra's bursts are a renewal
    // process whose progress lives on PACE itself (bursting, burst_beg, phase_end) and
    // moves here as each phase ends.
    double NextInterval(x2bench::Pace &pace, algo::SchedTime now);

    // Return the deadline after PREV for a schedule paced by PACE, as of NOW.  The
    // next deadline is measured from the previous one, so the schedule holds its pace
    // whatever the wake latency.  A deadline measured from the wake would add the
    // latency (tens to hundreds of microseconds) to every interval: 50K msg/s over
    // twenty trafs, 400us apart, read 25K on a loaded host.  A late wake instead finds
    // the next deadline near and sends what the pass owes until the schedule is ahead
    // of the clock.  The debt is bounded at 10ms, so a hold of a full out buffer or a
    // batch barrier is not repaid as one burst; past the bound the schedule restarts
    // from NOW.
    algo::SchedTime PaceNextDeadline(x2bench::Pace &pace, algo::SchedTime prev, algo::SchedTime now);

    // True when PACE sits in a silent phase at NOW: an onoff profile between its on
    // phases, or an opra profile between bursts, with a quiet floor of exactly zero.
    // A profile with a nonzero floor is never silent, and steady and poisson have no
    // phases.  A schedule may carry debt and a traf wakes late, so a message owed by a
    // deadline in an on phase could land in the silence the profile promised; a send
    // is gated on this test as well as the deadline, and the caller forfeits the owed
    // message and moves the deadline to the phase end.
    bool PaceSilentQ(x2bench::Pace &pace, algo::SchedTime now);

    // Move PACE's deadline NEXT_SEND to the end of the silent phase NOW sits in,
    // forfeiting the message the passed deadline owed, when the phase is silent
    // (PaceSilentQ); leave it alone otherwise.  Return whether a message was
    // forfeited, so both send paths count the same event.
    bool PaceForfeitSilent(x2bench::Pace &pace, algo::SchedTime &next_send, algo::SchedTime now);

    // A connection CONN flushed its out buffer.  Once it is back under the cap, the
    // writers parked on its room resume.  The hook fires after every flush, so writers
    // parked elsewhere stay.
    void WorkerOutflow(lib_x2cli::FConn &conn);

    // A raised pubcredit limit MSG ends the wait of the writers parked on credit.  The
    // library has taken the limit, and a traf that still does not fit parks again on
    // the next pass.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUPubcreditMsg(x2::GUPubcreditMsg &msg); // dmmeta.dispatch_msg:x2bench.In/x2.GUPubcreditMsg

    // Scheduler step (fstep:x2bench.FDb.cd_traf_send): visit each writer on the send
    // list once, send up to 100 of its released messages, and judge it.  A traf that
    // sent its batch is synced and retired; one that sent all its released reads (a
    // relay's output) waits for the next read; one paced ahead of its deadline parks on
    // its own timer; one whose connection is full or gone, or whose partition has no
    // credit, parks until a waker returns it.  Each traf is judged by its own
    // connection, so a full connection to one gateway holds up only the streams placed
    // there.  The list rotates, so removing the visited traf leaves the walk intact.
    // void cd_traf_send_Step(); // dmmeta.fstep:x2bench.FDb.cd_traf_send

    // Publish this worker's report of BATCH on cmd_stream: the counts and bytes it
    // wrote and read, its own begin and end times, the rejects and acks, the time its
    // writers waited on the platform, and the latency of its live reads.
    void EmitReport(x2bench::FBatch &batch);

    // True when BATCH has nothing left to wait for but its acks: every traf has
    // moved its count and every stream sync is answered.
    bool OwesOnlyAcksQ(x2bench::FBatch &batch);

    // Delete BATCH, and the ack-wait deadline armed for it (th_ack_wait), so a batch
    // that replaces it starts with no timer of the one before.
    void BatchDelete(x2bench::FBatch &batch);

    // Arm th_ack_wait, or push it back, to the gateway's deadline for an answer plus a
    // margin.  x2gw answers every acked publish within that deadline
    // (_db.ack_deadline, read once at startup), so a longer silence means no answer is
    // coming on any connection still up.
    void AckWaitArm();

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
    void MaybeEmitReport();

    // th_ack_wait fired: the batch has owed only acks for longer than the gateway
    // takes to answer one, so the connection each went out on is gone.  Move them to
    // n_ack_lost, which the report carries and the orchestrator fails the batch on, and
    // release the report.
    void AckWaitTimeout();

    // GUSyncMsg MSG confirms that one synced stream's publishes reached the txn.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUSyncMsg(x2::GUSyncMsg &msg); // dmmeta.dispatch_msg:x2bench.In/x2.GUSyncMsg

    // Fetch what reader TRAF's pace owes by now, and park TRAF on its pace timer while
    // it owes nothing yet and its batch has more to read.  While an earlier read of
    // TRAF is out, wait for its end (FetchEnd).  A gateway delivers a fetched range as
    // fast as it can, so a reader that fetched its whole batch at once would read at
    // the platform's speed.  A paced reader fetches one message per deadline that has
    // passed, measured as a writer measures them (PaceNextDeadline), once its last
    // fetch has arrived.
    void FetchPaced(x2bench::FTraf &traf);

    // The read REQUEST_ID ended.  The reader whose read it was fetches what it owes
    // next: a paced reader what its pace has released, an unpaced one what a begin
    // released while the read was out.
    void FetchEnd(x2::RequestId request_id);

    // Bind the answer to the open REQUEST_ID to the traf that sent it: STREAM_ID is the
    // stream's handle (a write handle for a writer) and END_SEQ the stream's eof, where
    // a writer's first publish lands and a follow reader starts.  Once the last open
    // binds, the worker is ready.  A bound traf is answered again when the library
    // re-opens its stream, after the connection came back or the stream moved to its
    // placement gateway, and the answer carries the new handle.  A writer continues
    // from the seq the cluster holds and, in an open batch, rejoins the send list; the
    // library resends a reader's read and a writer's held sync itself.
    void TrafBind(x2::RequestId request_id, x2::StreamId stream_id, algo::SeqType end_seq);

    // Count one message of BYTES bytes read by TRAF, and end its batch at its count.  A
    // relay releases one write per read onto its outputs in turn, and the send step
    // sends it; an output parked on the platform keeps its park, and its waker returns
    // it.
    void CountSubMsg(x2bench::FTraf &traf, u32 bytes);

    // Count the messages of record MSG, which a fetch of a bench stream delivered,
    // against the reader of its stream, and time each when the reader reads at the
    // live edge.  Each message is charged its own bytes and its share of the record's
    // header.  A message's writer stamped it with its send time
    // (TrafMsg.timestamps.x2traf), so the latency is arrival less stamp.  Both stamps
    // are CLOCK_REALTIME, exact between processes on one host and carrying the clock
    // offset between hosts.  A message stamped later than it arrived came from a host
    // whose clock runs ahead; it is timed at zero and counted (FBatch.lat_nneg).  A
    // reader of a range reads what was written earlier and is not timed.
    void OnTrafRecord(x2::Txnmsg &msg);

    // Append the words of -client_opts to OUT, the command line of a facade client.
    // x2bench reads none of them, so a benchtest row names any option of its client, and
    // the client refuses one it does not know.  The caller puts the words before the
    // options x2bench sets, so a client that takes the last value of an option keeps
    // x2bench's endpoint, count and rate; the nats client takes its endpoint (-s) before its
    // subcommand and the words, so an -s word replaces it.
    void ClientOptsAppend(algo::StringAry &out);

    // Act on one cmd_stream directive LINE addressed to this worker, by wname or "%".
    // A directive too large for one bus message arrives as several lines, every one but
    // the last marked more:Y, and is acted on whole at the last (BusLineAdd).  `open`
    // replaces the worker's streams for the next test, and `begin` runs one batch over
    // them at the start instant it names, so every worker opens the batch window
    // together.  Stopping is not a directive: the owner asks the platform to stop the
    // worker, and lib_ams ends this main loop.
    void WorkerOnBusLine(algo::strptr line);

    // Start a worker: a stem cell with no streams, which an `open` directive gives its
    // streams (OpenSet) and a `begin` its batches.  Make the histogram that times its
    // live reads, start its heartbeat, and bring up the bus connection; bus.cpp opens
    // cmd_stream and publishes the hello.
    void RunWorker();

    // -------------------------------------------------------------------
    // include/x2bench.inl.h
    //

    // The rate in MB/s at which RUN's readers read: every worker's read bytes over
    // the seconds of the batches that read, zero while nothing has elapsed.
    inline double GetSubMbSec(const report::x2bench_run &run);

    // The rate in messages a second at which RUN's readers read, zero while nothing
    // has elapsed.
    inline double GetSubMsgSec(const report::x2bench_run &run);

    // The rate in messages a second at which RUN's writers published, zero while
    // nothing has elapsed.
    inline double GetPubMsgSec(const report::x2bench_run &run);

    // The rate in MB/s at which RUN's writers published: every worker's written
    // bytes over the seconds of the batches that wrote, zero while nothing has
    // elapsed.
    inline double GetPubMbSec(const report::x2bench_run &run);
}

#include "include/x2bench.inl.h"
