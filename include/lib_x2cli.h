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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Header: include/lib_x2cli.h
//

#pragma once
#include "include/gen/lib_x2cli_gen.h"
#include "include/gen/lib_x2cli_gen.inl.h"
#include "include/gen/command_gen.h"
// lib_x2prot provides the @<range> parsing API: SplitStreamSpec,
// Msgrange_ParseStr, Msgrange_Resolve, Seqexpr_ParseStr.
#include "include/lib_x2prot.h"
// A client publishes metrics on its own prmon ring; the API is lib_ams's, and
// it is declared apart from include/lib_ams.h because a metric is described in
// the x2 protocol.
#include "include/lib_ams_metric.h"

// App-level hooks (amc reftype:Hook) are exposed on _db:
//   _db.h_msg      — fires per inbound message after lib_x2cli's dispatch.
//                    Wire it with h_msg_Set2 to a callback that calls the
//                    app's In_DispatchVoid, so app-
//                    specific message types (Seqmsg, KeyedMsg,
//                    GUOpenStreamResponseMsg, …) get routed.
//   _db.h_auth_ok  — fires after auth (real SASL or anonymous capability
//                    handshake) succeeds.  Wire via h_auth_ok_Set0 (or
//                    Set2 if the conn pointer matters); the app typically
//                    sends its first UGOpenStreamMsg / UGSetInorderMsg /
//                    UGFetchMsg here.

namespace lib_x2cli {
    // The ranges of request id values, each 2^40 wide, so the range of an id alone says
    // whose request it is: an app's ids lie below 2^40; the library's own count from 2^40
    // (NextLibRequestId); a metric's definition goes out in [2*2^40, 3*2^40) (MetricReqQ);
    // a key query of the schema loader in [KEY_QUERY_BASE, KEY_QUERY_END) (SchemaReqQ), so
    // the answer to any key query the loader sent is the loader's with no row kept for it.
    static const u64 KEY_QUERY_BASE = u64(3) << 40;
    static const u64 KEY_QUERY_END = u64(4) << 40;
}

namespace lib_x2cli { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/appmsg.cpp
    //

    // Return the outermost app message MSG carries: the message inside its X2 wrappers
    // (UnwrapMsg), or MSG itself when it wraps nothing.
    ams::MsgHeader &OutermostMsg(ams::MsgHeader &msg);

    // Make REQUEST_ID the id of the appmsg command out for layout ROW, the null id when none
    // is out.  This is the one place the id changes, so FDb.ind_appmsg_req finds each ask.
    void AppmsgReqSet(lib_x2cli::FAppmsg &row, x2::RequestId request_id);

    // The main connection logged in.  An ask out on a connection that is gone is answered
    // nowhere, so every layout with neither a number nor a refusal is asked for again
    // (AppmsgAskDrain); an answer to an earlier ask names a request id no layout holds, and is
    // the app's to ignore.
    void AppmsgLogin();

    // Ask the office, on the main connection once it has logged in, for the number of each
    // registered layout that has neither a number nor a refusal and is not asked for yet.  Each
    // ask is an appmsg -create command under a request id of the library's own, answered
    // through In_GUCmdOutputMsg.  Called when a layout is registered and when the main
    // connection logs in.
    void AppmsgAskDrain();

    // Register TEXT, an openacr layout of one of the app's messages, and return its row, or
    // NULL when TEXT starts with no gendb.msg row.  The call asks the office for the layout's
    // number and returns at once; h_appmsg is called with each layout as it gets its number or
    // a refusal, and AppmsgSettledQ says when every registered layout has one.  The layout
    // must already be on /sys/schema, since the gateway fetches it from there for the office.
    // Registering a layout again asks nothing more, unless the office refused it: a refusal
    // can be transient, such as a timeout, or end once an operator stores the layout or
    // grants the capability, so the app registers the layout again to ask again.  A layout of
    // a type number outside the app's numbers, and a second layout of a type number already
    // registered, are refused at once and for good.  A checkpointing client registers none,
    // since its inputs and state reach it past the translation.  An app waits for its layouts
    // to settle before it publishes or reads their messages: PubWrite refuses a publish of a
    // message whose layout has no number yet.
    lib_x2cli::FAppmsg *AppmsgRegister(algo::strptr text);

    // TRUE when every layout the app registered has a number, or a refusal that says why it
    // has none.
    bool AppmsgSettledQ();

    // Output MSG of a command.  The answer to the library's own appmsg command is the
    // library's, and the app does not see it.  The command runs on the office of every node,
    // and only the writer's office answers with the x2db.appmsg row that gives the layout its
    // number, so the row settles the layout as it arrives.  A stderr line may come from any
    // office, or from the gateway, ahead of the writer's row, so it settles nothing: the first
    // is kept, and the end of the command makes it the refusal when no row came (AppmsgEnd).
    // Any other output is the app's.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUCmdOutputMsg

    // The end of request MSG.  The end of the library's own appmsg command closes the ask: a
    // layout that got no number by then is refused, with the first stderr line of the command,
    // so AppmsgSettledQ ends its wait.  Return whether MSG ends such a command.
    bool AppmsgEnd(x2::GUEndRequestMsg &msg);

    // Return the cluster's type number of the outermost app message in MSG: its own type when
    // that is a number of the cluster's range, the number the office gave it when the app
    // registered its layout, or 0 when it is neither.
    u32 AppmsgClusterType(ams::MsgHeader &msg);

    // Translate FRAMES, the publish frames bound for the gateway, in place when APPLY: every
    // payload of an x2.Seqmsg or an x2.UGPubMsg leaves with the cluster's number
    // (AppmsgOutOne).  Return whether every app message among them has its number.  An app
    // that registered nothing sends its frames as written.
    bool AppmsgOut(algo::memptr frames, bool apply);

    // Return MSG, a message about to reach the app, as the app reads it: every payload of a
    // read record, and of each record of a query answer, carries the app's number
    // (AppmsgInOne).  A message in a board comes back as a copy in appmsgbuf, valid until the
    // next call; any other message comes back as MSG, changed in place.  An app that
    // registered nothing reads the cluster's numbers.
    ams::MsgHeader &AppmsgIn(ams::MsgHeader &msg);

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/ckpt.cpp
    //

    // Return whether every output of this client lies on STREAM_ID's partition, so
    // that derived records land where that partition's epoch ends judge them.  A
    // client with no output returns false.
    bool CkptOutPartQ(x2::StreamId stream_id);

    // Make STREAM_ID the id of checkpoint stream STREAM, the null id while it has none.  This
    // is the one place a checkpoint stream's id changes, so FDb.ind_ckptstream finds each
    // stream by id, and each stream with an id points at the row of its partition (p_log),
    // which CkptClearBook empties.
    void CkptStreamIdSet(lib_x2cli::FCkptstream &stream, x2::StreamId stream_id);

    // True while this client folds a checkpoint sequence and some connection's out-buffer
    // holds its high water (FDb.zd_conn_full).
    bool CkptOutFullQ();

    // Return TRUE when PROC, the -proc argument a supervisor gave this process, makes it
    // a member of a shared cut: a template's child.  An app reads the answer before
    // CkptInit to choose its checkpointing mode when its own options name no cut.
    bool CkptProcMemberQ(algo::strptr proc);

    // Turn this client into a checkpointing one.  Call once, before CkptAddInput,
    // CkptAddOutput and BeginConnect.  CUT is a filesystem entry, typically under /cut,
    // that every resume asks for its cut.  STATE is the stream this client writes its
    // snapshots to and reads its predecessor's back from.  The call opens neither;
    // CkptBegin starts the opens.
    // The new FCkpt is the answer to "does this client checkpoint", so the rest of
    // lib_x2cli tests the pointer.
    // A cold start's reference open is expected to be refused, so the exit policy
    // becomes report; an exit would drop the conn before the refusal reads as "start
    // empty".  The call also installs the stop for the supervisor: SIGTERM asks for a
    // stop that waits for the client's publishes.  An x2.SnapReqMsg in the input asks
    // for a checkpoint, never a signal.
    void CkptInit(algo::strptr cut, algo::strptr state);

    // Add NAME to the set of streams this client folds, and return the record that
    // tracks it.  Call once per input, after CkptInit and before BeginConnect.
    // The input resumes from the position the cut gave for the stream NAME leads to (NAME
    // may be a link), or from the stream's beginning when the cut did not name it.  So a
    // cut entry with no checkpoint, or an input added since the last checkpoint, starts
    // from the beginning while its siblings continue.
    lib_x2cli::FCkptstream &CkptAddInput(algo::strptr name);

    // Add NAME to the set of streams this client emits to, and return the record that
    // tracks it, which CkptEmit takes.  Call once per output, after CkptInit and before
    // BeginConnect.
    // The output is opened for append and this client is its only writer: each record's
    // position is the client's own count of what it has emitted there.  A checkpoint
    // records each count, so a restart continues each output where the cut left it, and
    // the gateway drops the records the replay writes below the output's end.  An output
    // the cut does not name starts at 0.  The snapshot's x2.SnapBegMsg names no stream, so
    // the first output is known by its place in the declaration order: a client that
    // reorders or renames its outputs must start from a fresh cut entry.  The sequence takes
    // an open response only under the request id of its own open (CkptOwnOpenQ), so the
    // answer to an open the app sends on the same session reaches the app alone.  A refusal of
    // such an open still reaches CkptError, which matches no request id and ends the client.
    lib_x2cli::FCkptstream &CkptAddOutput(algo::strptr name);

    // Set whether the app PAUSEs the input IN.  A paused input asks for no further range
    // once the one in flight is delivered; a resumed one asks at once.  It matters only
    // for an input with a fetch_max.  Only the app's own resume ends a pause's wait, so a
    // reader that pauses an input resumes it from the event that drains what it buffered.
    void CkptInputPause(lib_x2cli::FCkptstream &in, bool pause);

    // Send the one request that starts a resume, and return at once: an open of the cut
    // entry with a trailing slash.  The client then holds an open in flight and an empty
    // book, and the sequence runs itself from the answers: the components are collected,
    // the snapshot goes to h_ckpt_state, the append opens are taken, and input arrives
    // at h_ckpt_input.  Call it from h_auth_ok, the first moment the client may send.
    // The client names the cut entry, never a particular checkpoint, so a respawn resumes
    // from the cut current at the moment of the resume.
    // A shadow compares one output with one file, so the call refuses a client with no
    // output or several and ends the process.
    // The session is new, so no source stamp stands for it: the next record on each
    // output declares one.
    // A client that loses its gateway over TCP calls this again from the same process.
    // The book is emptied first and h_ckpt_reset asks the app to empty its state, so the
    // cut's snapshot restores into nothing.  A sequence that cannot empty its state
    // (CkptResumableQ) does not reconnect, and the next incarnation resumes from the cut.
    // A member of a shared cut takes its cut, input and state stream from -proc
    // (CkptMemberApplyMaybe).  A hot-warm member first waits for the lease on its state
    // stream, a standby open that the gateway grants once its twin's hold ends.
    void CkptBegin();

    // Append PAYLOAD to OUT, an output declared with CkptAddOutput, at the next position
    // that output has reached.  Call from the input hook, as often per input record as
    // the fold needs.  OUT may be NULL for a client with no output, and then the call
    // does nothing.
    // The client counts the records it has published and hands the gateway the count as
    // the sequence number, so the position follows from the input folded, never from the
    // output's eof.  After a restart the eof is higher when the predecessor wrote past
    // its last checkpoint; the lower cursor overlaps, and the connection's gate ignores
    // a publish below the eof it was seeded with.
    // A shadow writes PAYLOAD to its new file and publishes nothing.
    // Every record carries the reader's source stamp, the frontier on the output's
    // partition.  A UGStampMsg precedes the record when the frontier moved since the last
    // one on this output.
    // A call with the gateway away publishes nothing and takes no position: the
    // reconnect's resume reads the input again.
    void CkptEmit(lib_x2cli::FCkptstream *out, ams::MsgHeader *payload);

    // Append PAYLOAD to this client's snapshot stream as one record of the snapshot
    // being written.  Call only from the h_ckpt_snap hook, once per record of state.  The
    // library writes the markers and the cut around the hook.  The record is an ordinary
    // payload to every process; only the client that wrote it knows what it means.
    void CkptPublishSnap(ams::MsgHeader *payload);

    // Return whether the open snapshot run may publish a record whose payload is NBYTE
    // bytes now: true while the output buffer holds at most one pass's worth of
    // snap_mbps and the pubcredit on the state stream admits the record; false with no
    // connection.  A hook that writes state over several passes asks before each record
    // and on false calls CkptSnapMore and returns.  txt/rule/lib_x2cli.md gives the rate.
    bool CkptSnapRoomQ(u64 nbyte);

    // Ask for one more pass of the open snapshot run, and return at once.  Call from
    // h_ckpt_snap when state is left to publish.  NBYTE is the payload size of the
    // record CkptSnapRoomQ refused; when the pubcredit refused it, the call asks the
    // gateway for a grant (PubStall).  The next pass of ckpt_sig_check calls the hook
    // again.  A hook that returns without this call closes the run.
    // Only a client that holds its state stream may keep a run open past its take
    // (state_held, or a hot-warm lease), because whether a take lands inside a run
    // depends on publish speed, which twins sharing a stream would not agree on.  A
    // call from another client ends it with ckpt_snap_more_unheld.  lib_rocksdb opens
    // its state stream held.
    void CkptSnapMore(u64 nbyte);

    // Take a checkpoint now: write a snapshot, and record a cut naming it beside the
    // position each input has reached.  Call at a point the input determines: from the
    // input hook every N input positions, or at a record the input numbers.  An
    // x2.SnapReqMsg read as input takes one the same way.
    // The snapshot lands at the client's own count of what it wrote, so a timer-driven
    // take would put different snapshots at the same positions in twins.  A call from
    // outside the input hook ends the client with ckpt_take_outside_input, unless it
    // holds its state stream (state_held, or a hot-warm lease), which has one writer.
    // The call writes the opening marker, takes the cut, and invokes h_ckpt_snap; unless
    // the hook calls CkptSnapMore it also writes the closing marker.  It publishes, so
    // call it where the client is not halfway through a publish.  The cut goes out once
    // the cluster has settled the snapshot, so an earlier restart resumes from the
    // previous checkpoint.  A call while a run is open takes nothing and counts
    // n_ckpt_busy.
    // A call refused by CkptSendableQ does nothing: during the resume there is no
    // cursor or snapshot stream, during an outage no connection, and a shadow writes
    // nothing.  The next checkpoint supersedes it.
    void CkptNow();

    // Mark this client's checkpoint sequence failed: the app could not apply an input
    // record or write its state.  Call it from the input or the snapshot hook.  No
    // checkpoint is taken after that, and a snapshot being written gets no terminator
    // and no cut, so a restart resumes from the last checkpoint sealed and reads the
    // failing input again.  The client should end.
    void CkptFail();

    // A sync answer, MSG, carrying the eof the appender of one of a shadow's streams
    // holds.  It becomes that stream's end, and once every input and the output has one
    // (FCkpt.zd_unsynced is empty), the fold begins.  An answer outside the sync phase, or
    // for a stream the phase does not wait for, is ignored.  Cost: O(1).
    void CkptSync(x2::GUSyncMsg &msg);

    // True when MSG answers an open the checkpoint sent: the open of an input, an output or
    // the state stream (pending_req), or the reference open of the resume (resume_req).  An
    // open the app sends on the same session, such as a writer's, answers under the app's own
    // id, and the checkpoint takes no stream id from it.
    bool CkptOwnOpenQ(x2::GUOpenStreamResponseMsg &msg);

    // An open response.  In the resume phase it is a cut component, written down as it
    // arrives.  In the resolve and write phases it answers the one open in flight (named
    // by c_pending) and records the id it resolved to.  An output's append open seeds
    // its write cursor from the x2.SnapOutMsg the snapshot carried for that id, else from
    // the position x2.SnapBegMsg gave the first output, else 0; the state stream's
    // cursor is seeded from the restored snapshot.  In the hold phase it is the grant of
    // a hot-warm member's lease: the state stream is open for writing and the resume
    // starts.
    // Every answer carries the partition position its stream starts at (part_beg_seq): the
    // cut's own component for a reference open, the partition's eof for an append, the
    // retained floor for anything else.  Each sits at or below the oldest record that open
    // makes the client want, so every stream has a floor on the partition axis even when the
    // client only writes it and so is handed no record.
    void CkptOpenResponse(x2::GUOpenStreamResponseMsg &msg);

    // Act on the gateway's end-of-request, which marks the arrival of the whole cut for
    // the resume, the delivery of an input's range, or the landing of a seal.
    // A reference open is answered by one message per component and then the end, so
    // the cut is whole only at the end, and the declarations are then opened against it.
    // The phase is tested as well as the request id, because a cold start also ends
    // this request: the refusal reads as "start empty", the client moves on to the
    // resolve opens, and the end for the refused open arrives after.  Acting on it then
    // would open every declaration twice.
    void CkptEndRequest(x2::GUEndRequestMsg &msg);

    // An eof report MSG on the snapshot stream's watch.  The report's eof_level is how
    // far the stream is settled; the level only rises, and a held cut whose snapshot
    // ends at or below it goes out.  A report on another stream or watch is ignored.
    void CkptEof(x2::GUEofMsg &msg);

    // A refused open.  Reason:No_checkpoint says the entry holds nothing, so the reader
    // starts empty at the beginning of its input.  Every other refusal stops the client,
    // because partial state produces wrong numbers: history below the checkpoint gone, a
    // component unauthorized, or a resolve-phase path the tree does not hold.  The
    // gateway names the condition, so a lost checkpoint never reads as one never taken.
    // A held stream is refused with Reason:Stream_held.  For an app's own state_held
    // stream, that is a second process naming a state stream that a live process writes;
    // the client says so and exits with an error.
    // A refused seal is not fatal: the writer would not move the entry, so this
    // checkpoint did not shorten the next replay, but the state is intact.  The client
    // logs it against its own name and counts it, so an operator sees checkpoints that
    // have stopped landing.
    void CkptError(x2::GUErrorMsg &msg);

    // A publish the gateway refused.  A duplicate seq is idempotent, because the record
    // already landed, as a restart's overlap does.  Any other refusal exits, and the
    // supervisor brings this client back from its last checkpoint.
    void CkptAck(x2::GUAckMsg &msg);

    // A fetched record.  Its container says what it is: the snapshot in the state phase,
    // input in the fold phase, and for a shadow the output as production stored it.
    // An input's resume position advances past the record just delivered, so a checkpoint
    // taken now is exact.  FCkpt.c_cur names the record's stream for the duration of the
    // hook, so a client with several inputs tells them apart.
    // ckpt_seq_time is the record's sequencing time.  A fold that stamps output from it
    // reproduces across a restart and a twin, where the wall clock would not.
    // FCkpt.event_time is the message's own event time (x2::GetEventTime), stored in it.
    // FCkpt.part_seq is the message's partition position, a row number for all inputs on
    // one partition.
    // An x2.SnapReqMsg in the input asks for a checkpoint at its own position.  The
    // resume steps past it before the checkpoint records the positions, and the app's
    // hook never sees it.
    // The snapshot's terminator says where the state stream's write cursor starts.  The
    // map sits one position past it, so a snapshot restored from this client's own state
    // stream sets the stream's resume two positions past the terminator, and the append
    // open seeds the cursor there (CkptOpenResponse).
    void CkptRecord(x2::Txnmsg &msg);

    // True when this checkpoint sequence can resume in place after a lost connection: the
    // app installed h_ckpt_reset to empty its state, and this is not a shadow, which
    // replays once.
    bool CkptResumableQ();

    // Finish a checkpoint sequence that cannot resume in place (CkptResumableQ) and whose
    // gateway connection is gone for good.  A shadow diffs what it has and says the
    // replay was cut short, or only says so when it had not begun.  Any other session
    // says that its app installs no h_ckpt_reset; the next incarnation resumes from the
    // cut.  The caller ends the process.
    void CkptLost();

    // InlineRecur step, 100 checks a second, paced and enabled by CkptInit.  Each pass starts
    // or ends the out-buffer hold (CkptOutHoldSync), runs the next pass of the open snapshot
    // run (CkptSnapPass) and acts on a stop signal, at a point where acting is safe: the
    // handler only sets a flag.  Only a client that holds
    // its state stream keeps a run open past its take (CkptSnapMore).
    // A stop takes no checkpoint (CkptOnTerminate).  Its deadline says the leaving has
    // begun, so a second signal cannot restart the sequence.  The exit comes half a
    // second after the last held cut left, because a publish completes only when the
    // cluster sequences it, and an earlier exit would drop the connection first.  While
    // a cut is held and the connection is up, or a run is open, every pass moves the
    // deadline.  That hold lasts at most two seconds from the stop (stop_asked).  The held
    // cut waits for the eof watch to report its snapshot settled, and an idle cluster may
    // send no such report.  So the bound decides when such a client leaves.  It leaves
    // inside the three seconds that x2sup grants a stopped child, and the next incarnation
    // resumes from the last cut that went out.  A shadow diffs its two outputs as far as
    // they got.  A client without a checkpoint sequence has nothing to act on.
    // CkptOnTerminate sets the flag.  lib_ams calls h_terminate for every stop request, so a
    // child that x2sup starts with -proc stops the same way after lib_ams installs its
    // own SIGTERM handler.
    //     (user-implemented function, prototype is in amc-generated header)
    // void ckpt_sig_check_Step(); // dmmeta.fstep:lib_x2cli.FDb.ckpt_sig_check

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/ckptcall.cpp
    //

    // Return true when the checkpoint sequence can go on: a callback has not failed.
    bool CkptLiveQ();

    // Return the stream position of the input message h_ckpt_input is handed, on its stream
    // FCkpt.c_cur: CkptRecord advances c_cur's resume past the message before the call.
    // Valid only inside the input hook: c_cur outlives the call, so elsewhere the value is stale.
    u64 CkptInputSeq();

    // Return the partition position of the input message being dispatched
    // (FCkpt.part_seq) as an Entry holds it, 0 when the message has none.
    u64 CkptPartSeq();

    // Return true when the library has finished the stop that CkptStop or a SIGTERM
    // asked for.  A stop takes no checkpoint: it waits for an open snapshot run to
    // close and a held cut to go out, and gives the client's records their time to
    // leave.
    bool CkptStoppedQ();

    // Arm the checkpoint reader: the client's callbacks are in place, so the sequence
    // may begin.  It begins now when a session is logged in, else at the login.  Before
    // the arm no record reaches the client, so none is taken while no callback can
    // read it, and no checkpoint counts it as read.
    void CkptArm();

    // Ask the checkpoint reader to stop, as a SIGTERM does: the library finishes an
    // open snapshot run, lets a held cut go out and then ends the main loop.  A
    // client whose signals its language handles (napix2) calls it from its handler.
    void CkptStop();

    // Add NAME to the streams the checkpoint reader emits to, as the next output:
    // CkptOut numbers them in the order they are added.
    void CkptOutput(algo::strptr name);

    // Return output OUT, an index into the outputs in the order CkptOutput added
    // them, or NULL when there is no such output.
    lib_x2cli::FCkptstream *CkptOut(i64 out);

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/cmd.cpp
    //

    // One GUCmdOutputMsg MSG of a command: stderr text is kept for the error, and the
    // status of an x2rest.Cmdstat line on stdout is the command's verdict.  A footer
    // that does not read as a Cmdstat counts as status -1.
    //     (user-implemented function, prototype is in amc-generated header)
    // void ReqIn_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUCmdOutputMsg

    // End the command REQUEST_ID, whose end-of-request arrived, and wake the caller
    // that waits for it.  Return true when REQUEST_ID names a command.
    bool CmdEnd(x2::RequestId request_id);

    // Refuse CMD with TEXT, the gateway's words: an error message answered it, and the
    // end-of-request that follows carries retcode 0, so the command must not read as
    // a success.  Its status becomes -1 when the command printed none.
    void CmdRefuse(lib_x2cli::FCmd &cmd, algo::strptr text);

    // The connection CONN retires (ConnRetire, which every connection passes before
    // its delete): end each command that went out on it as lost, since its answer went
    // with the connection, and unlink it.  The cost is one step per command of CONN.
    void CmdDisconnect(lib_x2cli::FConn &conn);

    // The library hangs up CONN: mark the wait on each of its commands due, since the
    // command ends as lost (CmdCheckConn).  The cost is one step per command of CONN.
    void CmdHangup(lib_x2cli::FConn &conn);

    // End CMD as lost when the connection it went out on can no longer answer it: the
    // library dropped it or is hanging it up.  A hung-up connection, as -gw:lb leaves
    // behind when it moves to the hinted gateway, is retired without h_disconnect, and
    // the gateway drops the command with it.  A caller waiting on CMD checks it after
    // each pass.
    void CmdCheckConn(lib_x2cli::FCmd &cmd);

    // Send the command LINE on CONN, the main connection, and return its record, which
    // ends when its end-of-request arrives (done) or its connection drops (lost).
    lib_x2cli::FCmd &CmdStart(lib_x2cli::FConn &conn, algo::strptr line);

    // Send the command line of each cmd wait on zd_wait_cmdheld, once the main
    // connection is logged in: a caller may ask before the login, and its command goes
    // out at it.  The cost is one step per held command.
    void CmdStartHeld();

    // Return the error of CMD, which has ended, or an empty string when its status is
    // 0: a lost connection leaves the effect unknown, and any other status names the
    // line, the status and the command's stderr text.
    tempstr CmdError(lib_x2cli::FCmd &cmd);

    // Return the command line that creates the stream PATH.  A stream that exists is
    // no error for a token that may create.
    tempstr CmdLineCreateStream(algo::strptr path);

    // Return the command line that creates the keyed stream PATH.
    tempstr CmdLineCreateKeyedStream(algo::strptr path);

    // Return the command line that creates the directory PATH, which holds streams.
    tempstr CmdLineCreateDir(algo::strptr path);

    // Return the command line that creates the directory PATH holding NPART partition
    // streams, which a directory open reads as one partitioned stream.
    tempstr CmdLineCreatePart(algo::strptr path, u32 npart);

    // Return the command line that sets the rule of principal USER on PATH to PERM,
    // which adds bits with + and takes them away with -, as "+rw" or "-c".
    tempstr CmdLineAclAdd(algo::strptr path, algo::strptr user, algo::strptr perm);

    // Return the command line that removes the rule of principal USER from PATH.
    tempstr CmdLineAclDel(algo::strptr path, algo::strptr user);

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/cred.cpp
    //

    // Hand this library the credential selection a tool was invoked with: the principal
    // USER names, or root when ROOT is set and USER is empty, an explicit TOKEN, and
    // DFLT_USER, the principal when none of USER, ROOT, TOKEN or an exported X2TOKEN
    // names one (empty for a tool that stays anon).  Call once, before BeginConnect; the
    // token resolves when a gateway answers that announces the intended cluster (IntendedEnv).
    // The -r shorthand lives here so every tool means the same by it.  An explicit -user
    // wins over -r.  ResolveToken reads X2TOKEN only when no principal was named, and
    // this one place decides whether the fallback applies.
    void SetCred(algo::strptr user, bool root, algo::strptr token, algo::strptr dflt_user = "");

    // Return the name under which credd holds the token of principal USER on the cluster
    // named ENV: x2.<env>.<user>.
    algo::tempstr GetCredName(algo::strptr user, algo::strptr env);

    // Return the cluster this client means to reach, named before any gateway answers: the
    // -env the tool passed (cmdline.env), else $X2ENV, else the local instance's x2env when the
    // gateways came from the instance's port vars or name one of its gateways by address.  $X2ENV
    // reaches every tool, the ones with no -env flag included, and only the operator sets it: a tool
    // that dials by address passes -env to the client it runs (dev.badline x2env_set).
    // A gateway named by an address the instance does not list belongs to no known cluster, so
    // the return is empty there, and a stored token is then sent nowhere.  The peer's announced
    // cluster name only confirms this one, since whoever answers the dial chooses that name.
    algo::tempstr IntendedEnv();

    // Fill OUT_TOKEN with the credential this client presents, given the principal USER
    // it was asked to be and the cluster ENV it talks to, or leave it empty to
    // authenticate as nobody in particular.  ENV is the cluster the operator meant
    // (IntendedEnv), and selects among the tokens a user's store may hold.
    // A caller that named USER gets a lookup by principal alone, in the local instance,
    // then the user's store, then credd (GetCredName): $X2TOKEN would
    // authenticate a -user:alice run as the root token a shell holds.  $X2TOKEN applies
    // only when no principal was named; CI uses it to pass a credential.
    void ResolveToken(algo::strptr user, algo::strptr env, algo::cstring &out_token);

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/dirread.cpp
    //

    // Send on CONN a read of STREAM_ID over [BEG_SEQ, END_SEQ) under REQUEST_ID and
    // FLAGS: on a native-api client's own lanes to the txns, or as a UGFetchMsg to the
    // gateway over a socket.  The app reads x2.Txnmsg records ended by a GUEndRequestMsg
    // either way.
    void SendFetch(lib_x2cli::FConn &conn, x2::RequestId request_id, x2::StreamId stream_id, u64 beg_seq, u64 end_seq, x2::FetchFlags flags);

    // Read STREAM_ID over [BEG_SEQ, END_SEQ) under REQUEST_ID and FLAGS, and return
    // whether the library took the read.  A stream the app opened through the library
    // (OpenStream) keeps the read on its row: the position advances as records arrive
    // (In_Txnmsg), and when the stream opens again, on another gateway or after an
    // outage, the read goes out again from the position consumed under the same
    // REQUEST_ID, so the app sees one read.  It goes out once the stream is open on its
    // connection.  Any other stream is read on the current connection.
    // Such a stream carries one read at a time, because a record names its stream and
    // position and no read.  A stream whose row carries a read, out or aborted with its
    // end pending, refuses another, sends nothing, and reports it as the error policy
    // says (PolicyReport), as <procname>.fetch_refused.
    bool Fetch(x2::RequestId request_id, x2::StreamId stream_id, u64 beg_seq, u64 end_seq, x2::FetchFlags flags);

    // Abort the read REQUEST_ID: cancel the txn's cursor when the read is direct, or ask
    // the gateway it is out on to end it, with TEXT on the socket path.  A read the
    // library carries for a stream (Fetch) is aborted where it is out (FetchAbortCarry);
    // any other read aborts on the current connection.  Return TRUE when a request was
    // addressed.  The end that the abort causes for a read out nowhere, or for a read whose
    // connection the library retires inside the app's CancelConnect, reaches the app from a
    // step (FDb.cd_fetchend), so no app call runs an app hook.  An app that releases its read
    // after the call returns, as pyx2's ReadRelease does, never hears the end of the read it
    // is releasing (atf_unit lib_x2cli.AbortEndFromStep).
    bool FetchAbort(x2::RequestId request_id, algo::strptr text);

    // TRUE when CONN reads its records directly from the txns: a shm conn whose read
    // lanes opened.  Any other conn reads through the gateway.
    bool DirreadQ(lib_x2cli::FConn &conn);

    // Open this native-api client's read lanes, keyed by its own proc id: a request lane
    // toward each txn and a delivery lane per txn.  x2sup made the files before the fork
    // and registered this process as the delivery lanes' reader, so the opens find their
    // segments.  A delivery lane's hook resolves each response into records for the app.
    // Leaves the request lane table empty when the lanes are absent, and reads then go
    // through the gateway.
    // The client holds no topo, so the lanes x2sup made give the txn count: one request
    // and one delivery lane per txn, numbered by txn index from zero, opened until the
    // next index has none.
    void DirreadInit();

    // Open a direct read of STREAM_ID over [BEG_SEQ, END_SEQ) under REQUEST_ID and FLAGS:
    // make the cursor and queue its begin to the request lane.  Records reach the app as
    // x2.Txnmsg and the range ends with a GUEndRequestMsg, as a gateway fetch delivers.
    void DirreadBegin(x2::RequestId request_id, x2::StreamId stream_id, u64 beg_seq, u64 end_seq, x2::FetchFlags flags);

    // Bind DIRREAD, a direct read, to the txn of the node with index TXNIDX, with the
    // placement PLACED (x2.FetchFlags.placed): every later request of the read goes to
    // that txn's request lane and carries the placement.  A reissue binds the read this
    // way, and so does x2read -test_placed.
    void DirreadRebind(lib_x2cli::FDirread &dirread, i32 txnidx, bool placed);

    // Abort the direct read REQUEST_ID: queue the cancel that ends the txn's cursor.  The
    // send step hands the app the read's end right after the cancel goes out and deletes
    // the cursor, so a late response is dropped.  No-op for a request that is not a
    // direct read.
    bool DirreadEnd(x2::RequestId request_id);

    // Send the read requests owed to the request lanes, in one pass over the queue.  A
    // request whose lane has no room stays queued for the next pass, and a full lane
    // toward one txn holds back only the reads addressed to that txn.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_dirread_send_Step(); // dmmeta.fstep:lib_x2cli.FDb.cd_dirread_send

    // Open a fresh response window for DIRREAD once it has consumed half the last, so the
    // txn holds unspent credit.  A held read (ReadHoldApply) gets no fresh window,
    // which stops its records at the txn; the release tops it up.
    void DirreadTopup(lib_x2cli::FDirread &dirread);

    // A delivery lane LANE handed this client one message MSG: a run of records by
    // reference, a batch of copies, a gap, a reissue, or a boost on one of this process's
    // metrics.  A delivery is counted on the shm channel it names once it is consumed, and
    // the first one claims the read's partition channel (DirreadDeliveryRead); a delivery
    // a hold of the input stopped is counted when the lane offers it again.  Bound per lane
    // as its lib_ams hook, so a response reaches here the moment the txn writes it.
    void DirreadRecv(lib_ams::FShm &lane, ams::MsgHeader &msg);

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/field.cpp
    //

    // Return the one message wrapper MSG carries: the payload of a keyed message, of an
    // event-time message or of a headers message.  NULL when MSG is no wrapper or
    // carries none.
    ams::MsgHeader *UnwrapMsg(ams::MsgHeader &msg);

    // Return the field at PATH of message MSG, a payload or a wrapper around one, as WANT
    // asks: of that type, or of any type for any.  A field reads as absent when no field
    // is at the path, it holds a null, its value is of another type or no scalar, or the
    // payload does not decode; each reason counts in the library's trace (n_field_missing,
    // n_field_null, n_field_mismatch, n_field_unparsed).  An avro payload and an app's
    // openacr message decode by a payload schema the loader holds (SchemaInit), and the
    // loader holds a record back until its schemas settle.
    lib_x2cli::Fieldval FieldGet(ams::MsgHeader &msg, algo::strptr path, lib_x2cli::Fieldkind want = lib_x2cli_Fieldkind_any);

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/gwaddr.cpp
    //

    // Select an X2 gateway from GW.  Empty GW means DFLT.  A single number such as 3 is
    // node 3 gateway 0; 1-3 is node 1 gateway 3.  The port var $x2port${secure}${node}${proc}
    // locates its ip; TLS gives the suffix "s".  PLANE (a nettype, "ctrl" or "ext")
    // selects the network: control-plane tools resolve ctrl, data-plane tools ext, with a
    // fallback to the endpoint's primary address when no per-plane var exists.
    // A gateway on a unix-domain socket alone (x2l) has no port var; its path var
    // $x2l${node}${proc}path answers a plaintext ask with the socket path.  Any other GW,
    // a host:port or a socket path, returns as given.
    tempstr GuessGw(algo::strptr gw, bool tls, algo::strptr dflt, algo::strptr plane = "");

    // Every node that runs a gateway, as a comma-separated list of node indexes ("0,1,2")
    // in node order.  A node counts while the port var x2[s]<node>0port exists (or, for a
    // plaintext ask, the path var x2l<node>0path), because gateway 0 runs on every
    // gateway node.  Every client probing the same vars gets the same list, so a rotation
    // built from it is deterministic.  Empty with no local instance; TLS probes x2s vars.
    tempstr GwNodes(bool tls);

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/instance.cpp
    //

    // TRUE when GID, named GROUP_NAME, is the private group of the owner OWNER_NAME, whose
    // primary group is OWNER_GID: GID is that primary group, it carries the owner's name, MEMBERS
    // (the group's listed member names, separated by spaces) names nobody but the owner, and
    // OTHER_GIDS (the primary gids of every other account, in decimal, separated by spaces) does
    // not hold GID.  A group write bit for such a group lets no other account write.  The name
    // test stands in for the accounts a lookup cannot list: a directory service (sssd, winbind)
    // lists none of its accounts by default, so a group shared with them reads as unshared, and
    // only the private group a user's own account makes (named after the user) is admitted.  A
    // pure test; PrivateGroupQ reads the system's tables.
    bool PrivateGroupRuleQ(u32 gid, algo::strptr group_name, u32 owner_gid, algo::strptr owner_name, algo::strptr members, algo::strptr other_gids);

    // TRUE when ERR, the errno of a failed probe for an ACL, says the path carries none: the attribute
    // is absent (ENODATA, which is ENOATTR; ENOENT from macOS acl_get_file) or the file system keeps no
    // such attribute (ENOTSUP, EOPNOTSUPP).  Any other error (EACCES from an NFSv4 server that denies
    // READ_ACL, EIO) leaves an entry granting write possible, so the path is refused.  A pure test.
    bool AclAbsentErrQ(int err);

    // Return the directory of the local instance: INITDIR when not empty, else
    // $X2INITDIR, else the path in the temp/x2dir pointer file (written by an interactive
    // x2sup -temp and by x2rel -start), else the current directory.  The last case is a
    // deployed instance, whose tools run from inside the instance directory.  The client and
    // x2cfg both call this, and x2cfg prints from the same var table, so a client and a shell
    // find the same instance (unit test lib_x2cli.InstanceLookup).
    // The instance's files name the gateway a client sends its token to, so the two cases that
    // read the working directory take an instance only when no other account may write a path it is
    // read from: the working directory and every directory above it, the pointer file and its
    // directory temp/, each with every directory above where it leads, and the instance's directory, its data and data/atfdb directories and its var
    // and token files, each with every directory above where it leads (InstanceRefusedPath).  The
    // pointer's directory is returned resolved (RealPath), the path the test judged, so a link an
    // account repoints after the test changes no read.  The working directory is returned as `.`,
    // which names the directory the process holds and no path to it.  An
    // instance that fails the test is no instance, and the return is empty; the refusal names
    // the path and the chmod that makes it the operator's own.
    tempstr GetInitdir(algo::strptr initdir);

    // Load the port vars of the instance in directory INITDIR into the var table: each
    // atfdb.var row of INITDIR/data/atfdb/var.ssim, keyed by name, the last duplicate
    // winning.  A missing file or an empty INITDIR loads nothing.  An instance that answers also gets the var
    // initdir, INITDIR as given, which names the files the instance serves beside its
    // ports (x2ui's relay serves video segments under its vod directory).
    void LoadPortVar(algo::strptr initdir);

    // Load the tokens of the instance in directory INITDIR into the var table, naming each
    // x2token_<user>, so a shell reads them as it reads the ports.  The rows are the
    // x2db.token rows of INITDIR/data/atfdb/token.ssim.  A missing file loads nothing.
    void LoadTokenVar(algo::strptr initdir);

    // Load the vars of the local instance into the var table afresh, dropping whatever an
    // earlier load left: its port vars, and with TOKEN its tokens too.  Each call reads
    // the instance's files again.  A client that stays up through a reconnect needs this,
    // because the cluster it talks to may be created again under another name, and a
    // token lookup that read x2env once would miss the new cluster's tokens.
    void ReloadLocalVar(bool token);

    // Load the port vars of the local instance into the var table, once.  A run with no
    // local instance leaves the table empty, so each call reads the directory again at the
    // cost of two failed opens.
    void LoadLocalPortVar();

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/lib_x2cli.cpp
    //
    void Init();
    void ssl_ctx_Cleanup();
    void ssl_Cleanup(lib_x2cli::FConn &conn);

    // Framing: locate one ams::MsgHeader at the head of conn.in.  A frame past 100 MB ends the
    // input with E2BIG; the buffer grows to hold a smaller one, and in_BindMsg ends the input
    // on a length below the header.
    //     (user-implemented function, prototype is in amc-generated header)
    // void in_ScanMsg(lib_x2cli::FConn &conn); // dmmeta.ffunc:lib_x2cli.FConn.in.ScanMsg

    // Return the next request id of the library's own, for the re-opens, closes and schema
    // lookups it sends; they count from a base far above the apps' so the two sets never
    // meet on one session.  An id carries the process's proc id, as an app's does
    // (NextAppRequestId): a txn stamps a userproc's direct read with the writer of its lane and
    // answers under that id (lib_x2prot::UserprocReadreqStamp), so a read under an id of
    // another proc id never finds its answer.
    x2::RequestId NextLibRequestId();

    // Hand the gateway message MSG to the app: first to its requests (ReqIn), then, unless a
    // request keeps it (FDb.untold), through h_msg, printed under the x2cli trace category.
    // Every message the app hears passes here, so -trace:x2cli lists in order what lib_x2cli
    // told its app, beside the login (lib_x2cli.auth_ok) and each lost connection
    // (lib_x2cli.disconnected).  A message the library keeps as its own business
    // (FDb.withhold) is not printed.  A path to h_msg that bypasses this function leaves the
    // trace, and the x2_client.func step trace that reads it, blind to what the app was told.
    void AppTell(ams::MsgHeader &msg);

    // Send MSG, one framed request of the library's, on CONN: print it under the verbose log
    // category, then write it to the connection's outbound buffer.  Every request passes here
    // but two: the login (UGAuthMsg), which carries the token and so is never printed, and the
    // heartbeat, which would print once a second; an app's publish goes through PubWrite.
    void SendMsg(lib_x2cli::FConn &conn, algo::memptr msg);

    // Put CONN on FDb.zd_conn_full while its out-buffer holds the high-water mark or more
    // (GetHighWater), and take it off once it holds less.  Every write the library makes to
    // an out-buffer and every outflow calls this, so OutRoomQ reads one list.
    void ConnRoomSync(lib_x2cli::FConn &conn);

    // Make REQUEST_ID the id of the app's read on stream OS, the null id when OS carries no
    // read.  This is the one place fetch_req changes, so FDb.ind_openstream_fetch holds each
    // stream that carries a read, under that read's id.  The app picks the id, so two streams
    // may share one.
    void OpenstreamFetchSet(lib_x2cli::FOpenstream &os, x2::RequestId request_id);

    // Make CONN the connection of gateway GW, or give GW no connection when CONN is NULL.
    // This is the one place a gateway's connection changes, so FGw.p_conn and FConn.p_gw
    // always name each other, and the streams of both gateways are synced (GwSync).
    void GwConnSet(lib_x2cli::FGw &gw, lib_x2cli::FConn *conn);

    // TRUE when stream OS is read through a parent open: the open that leads its
    // read role asked for parent.  Such a stream is the partition the open's streams
    // live on, and only the gateway that answered knows which of them the session
    // reads.  So the stream opens again when its open is sent again (ConnRetire),
    // stays on the gateway that answered, and is read through that gateway, which
    // passes the open's streams alone (SendFetch).
    bool ParentStreamQ(lib_x2cli::FOpenstream &os);

    // Armed step: tell the app the end of the oldest read that the library ends and that
    // waits on cd_fetchend, and forget it; one end a pass (FetchEndTell).  The list holds
    // the ends of: a read the app aborted in its own call while out nowhere
    // (FetchAbortCarry); one whose abort was lost with its connection (FetchEnd); one that
    // took its whole range when its connection was lost (ConnRetire); and one out nowhere
    // whose stream is dropped (GwDropOrphan).  Each carries its retcode, 1 or 0.
    // Inserting the end arms the step, so the app's next pass of the loop hears it after
    // any call that caused it has returned.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_fetchend_Step(); // dmmeta.fstep:lib_x2cli.FDb.cd_fetchend

    // Abort the read the library carries for stream OS (Fetch), which the app asked to
    // end, with TEXT as the abort's text.  A read that is out goes to the gateway the
    // stream is attached to, which is where it is out, and only that gateway's end of it
    // completes the abort (In_GUEndRequestMsg).  The stream keeps the read until then, so
    // a refused read role can still end it, and a move of the stream ends it at once
    // (GwAttach).  A read out nowhere has nothing to abort and ends as a refused read ends
    // (FetchEnd), so the app always hears one end, from a later step (cd_fetchend).
    void FetchAbortCarry(lib_x2cli::FOpenstream &os, algo::strptr text);

    // Armed step: reconcile the first gateway on cd_gw_reconcile, one a pass
    // (GwReconcile).  The list holds the gateways whose attached streams and actual state
    // may disagree.  An attach inserts the gateway a stream leaves and the one it joins; a
    // login inserts that gateway; a retired connection inserts its gateway and the control
    // gateway; an answer to an open or a re-open inserts the gateway that answered; an
    // answer to a close inserts the gateway that answered and the one the stream is
    // attached to; the end of a redial wait inserts the gateway that waited.
    // SubscribeMetric inserts every gateway of the rotation, head first, and so does a
    // gateway table while a subscription stands; a subscription's handover inserts the
    // gateway that takes it.  A reconcile that finds nothing to do takes the gateway off
    // the list.  A close or re-open it sends is marked (FGwstream.closing, FReopen), so
    // the next reconcile does not send it again.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_gw_reconcile_Step(); // dmmeta.fstep:lib_x2cli.FDb.cd_gw_reconcile

    // The connect on CONN did not complete in time (DialFail).
    void Timeout(lib_x2cli::FConn &conn);

    // End the client on purpose.  Every connection it holds is closed, and none it loses
    // from here on is dialed again, so the main connection's close reaches ReconnectOrExit
    // and the process ends with the exit code the caller set, or with 0 for a
    // session-bound process whose session has ended.  A client holding no connection ends
    // its main loop at once.  An interactive client reconnects, because its user ends it at
    // the prompt.
    // Leaving is its own fact apart from the retry budget: a gateway that refuses a write
    // open with a fatal error would otherwise let the client alternate between two named
    // gateways that refuse the same open.
    void Leave();

    // Decide at a lost main connection whether to dial the next gateway of the rotation or
    // end the client, and arm the dial or request the exit.  The retry budget counts passes
    // over the gateway set, never dials: -gw names the gateways a client may use, and a client
    // that gave up on the first refusal would use one of them.  So the next gateway is dialed
    // as soon as its own wait allows (DialWait), which within the first pass is at once.  When
    // the pass comes around, the head was dialed a pass ago, so the reconnect waits out the
    // rest of its conn_backoff and the pass spends one of conn_max_retry.  A client with
    // conn_max_retry 0 therefore still reaches every gateway it was given, which lets one
    // down node leave a run alone.  FDb.n_gw_tried is how far through the pass the client
    // is, and FinishAuth clears it.
    // A leaving client (Leave), a session-bound one whose session ended, and a checkpointing
    // one that cannot resume in place (CkptResumableQ, CkptLost) end here; an interactive
    // client keeps reconnecting.
    void ReconnectOrExit();

    // Append one gateway to the connect rotation and return its entry.  ADDR is the
    // resolved ip:port to dial; SERVERNAME is the host it was dialed by, kept so a TLS
    // connect under verify:full can check the certificate against it.  PATH, when given, is
    // the unix-domain socket file of a gateway on the same host, dialed in place of ADDR.
    // PROC_ID names the gateway when the caller knows which one it is, and is zero for an
    // address the user gave, until the connect answer names it.  NAMED says the user named
    // this gateway in -gw, which makes it part of the set the client may use.
    lib_x2cli::FGw &InstallGw(ietf::Ipport addr, algo::strptr servername, algo::strptr path = algo::strptr(), ams::ProcId proc_id = ams::ProcId(), bool named = false);

    // TRUE when PEER, the peer address of a TCP connection whose local address is SELF, lies on
    // another host: outside 127.0.0.0/8 and other than SELF.  A connection to this host's own
    // interface address has both ends at that address.
    bool RemotePeerQ(ietf::Ipv4 peer, ietf::Ipv4 self);

    // TRUE when TLSCONF, a tlsconf name a tool was given, dials over TLS: it names a row, and
    // that row's verify is other than cleartext.  An empty name and the row cleartext dial in
    // cleartext, and pick a gateway's plain port.  A name that names no row counts as TLS, so
    // BeginConnect refuses it before anything dials.
    bool TlsQ(algo::strptr tlsconf);

    // Install the connect rotation from SPEC, the -gw value: a comma-separated list whose
    // elements are gateways or one policy word.  A gateway element is a host:port, a socket
    // path, a node index N (every gateway on node N), a node-proc N-P, or alternatives of
    // these joined by |, so 1-1|2|3-1 is gateway 1-1, every gateway on node 2, and gateway
    // 3-1.  The gateways named are the set the client may use; with none named the set is
    // every gateway node the port vars know (lib_x2cli::GwNodes), in node order, and the
    // table the gateway sends at connect joins the rotation (gwset_open).  With no port
    // vars and nothing named it installs DFLT, a node-proc spec whose proc part is also the
    // preferred gateway proc for a node index (a control-plane tool prefers proc 1).  TLS
    // and PLANE are the caller's GuessGw arguments.
    // The policy word (first, random, lb or home) goes to cmdline.gwselect.  Under anything
    // but first the rotation starts at a random entry, so clients given the same list
    // spread over the gateways, and the cyclic order is kept so a failover visits every
    // gateway once.  ONESESSION says the client needs every stream on one session, as a
    // reader merging its streams in order does: it treats home as lb, whose judgment for a
    // read prefers a gateway on a node holding the partition, and places no stream away
    // from its control gateway.
    void InstallGwList(algo::strptr spec, bool tls, algo::strptr dflt, algo::strptr plane, bool onesession = false);

    // Start the rotation at the entry that dials ADDR, an intf:port, so the main connection
    // opens on that gateway.  The cyclic order is kept, so a failover visits every gateway
    // once.  A client that was dealt a gateway calls this after InstallGwList, so a pool
    // whose members were dealt the gateways in turn lands evenly.  An ADDR the rotation
    // does not hold leaves it as it is.
    void StartGw(algo::strptr addr);

    // Pin the gateway SPEC names, an ip:port, a host:port or a unix-domain socket path, so
    // the process holds a session on it for as long as it runs.  Return the gateway's
    // connection when it already holds one that has logged in, else NULL; the gateway is
    // then dialed by its reconcile.  Once its connection logs in the app hears of it
    // through h_auth_ok with that connection as argument, and the loss of the connection
    // and a dial that fails before it connects reach the app through h_disconnect
    // (PinnedConnQ).  A pinned gateway spends no retry budget, so the app decides whether to
    // wait for the next login.
    // A client that times the path between two gateways needs a session on each, as x2lat
    // does, publishing through one gateway and reading through another.  It formats its own
    // opens on the sessions it holds, because the library places every open of one stream
    // on one gateway.  A pinned gateway is wanted, so it is dialed again whenever its
    // connection drops.
    lib_x2cli::FConn *GwPin(algo::strptr spec);

    // The gateway this client currently targets: the established conn's address when
    // connected, else the rotation head, else the single resolved cmdline.gw.  For prompts
    // and connect-status logs.
    ietf::Ipport CurGw();

    // The installed rotation as one comma-joined string of resolved addresses, for
    // reports; empty when no rotation is installed (shm conn).
    tempstr GwListStr();

    // Cancel connection attempts: drop the in-progress conn and disarm the backoff timer.
    // An established conn (cur_conn) stays.  The app re-arms with BeginConnect.
    void CancelConnect();

    // Pause or resume the app's input, as PAUSED says (FDb.read_paused), and apply the
    // input's hold (ReadHoldApply).
    void ReadPause(bool paused);

    // Hold the input while the app's pause or the checkpoint's out-buffer hold stands, else
    // resume it: the gateway connection's reads, and the credit and records of every direct
    // read.  The connection's half is a value on the conn, and the fcond rows on it queue the
    // conn for the step that carries the decision down to the descriptor.  A held read gets
    // no more credit (DirreadTopup), and the records it already holds stop at the next
    // record, with their lane on FDb.c_shm_held (DirreadHoldLane).  The release polls those
    // lanes again and tops up every read that has spent half.
    void ReadHoldApply();

    // Carry a hold down to the descriptor: stop it reporting reads, and take the conn off
    // the read list so no pass looks at it.  The kernel buffers what arrives, the window
    // closes, and the peer stops sending, with no epoll event to wake this process.
    // A conn whose TLS handshake is open keeps reading until it ends, and cd_conn_read_Step
    // then queues the hold again.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_conn_disarm_Step(); // dmmeta.fstep:lib_x2cli.FDb.cd_conn_disarm

    // Carry a release down to the descriptor, and read once without waiting to be told.
    // The subscription reports on an edge, and a peer held off by a closed window sends
    // nothing more, so the bytes already buffered would sit unread with both sides waiting.
    // void cd_conn_arm_Step(); // dmmeta.fstep:lib_x2cli.FDb.cd_conn_arm

    // Return the client protocol signature this process presents to the gateway: the
    // figure it was compiled with, or the one -test_sig names.  The override is text
    // because a test presents a signature that is well formed and wrong.  A spelling that
    // is not 40 hex characters is refused outright, so a test of a refusal cannot pass by
    // connecting with the real signature.
    algo::Signature ClientSignature();

    // The connect of CONN finished, a write edge on its socket.  A failed connect takes the
    // dial-failure path.  A connected one queues its outflow and sends the connect message.
    void Connect(lib_x2cli::FConn &conn);

    // Open the main connection, and return with the connect under way.  PROC is the
    // process's -proc value, read as an ams.Procspec into _db.procspec; its keys choose the
    // transport.  A PROC naming a ring pair, in and out, connects over shm to the
    // node-local gateway (native-api): lib_ams opens the pair, wires ShmConnRead and sets
    // the wakeup mode from the shm header, and the gateway asserts auth, so no credentials
    // are sent.  lib_ams sets the mode because a poll-mode gateway never sends the wake
    // signal.  Any other PROC, the empty one included, dials the rotation head over TCP with
    // a backoff-timer reconnect; a gw key installs that gateway as the rotation first.
    // Either way the conn runs the UGConnectMsg handshake, and the app's config (tlsconf,
    // login, hb) comes from _db.cmdline.  A tlsconf_name that names no x2db.tlsconf row ends
    // the call, since the row's absence would dial in the clear to a TLS port.
    void BeginConnect(algo::strptr proc = algo::strptr());

    // Dial gateway GW unless it holds a connection already, established or on its way.  A
    // gateway dialed less than conn_backoff ago waits: its redial wait is armed for the rest
    // of that time (DialWait), and the reconcile at the end dials it if it is still wanted.
    // FGw.p_conn is the only link from a gateway to its session, so a second dial would leave
    // the first session carrying streams the record no longer reaches.  A gateway's reconcile
    // does not dial the rotation head while the main reconnect is armed.
    // The app's connection hooks fire for the control gateway's connection (ControlConnQ)
    // and a pinned gateway's (PinnedConnQ).  A failed dial of any other gateway is retried
    // by that gateway's reconcile while it is wanted.
    void GwDialMaybe(lib_x2cli::FGw &gw);

    // Open NAME, a stream, a link or a pattern, in MODE with REPLICA under the app's
    // REQUEST_ID, on the gateway the app is connected to, and assign what it answers with.
    // Each stream answered reaches the app as a GUOpenStreamResponseMsg under REQUEST_ID,
    // from the connection of the gateway that will carry it: the one that answered, or
    // another gateway of the set when the policy in force and the gateway's hint agree the
    // stream belongs there, dialed now if need be.  The end-of-request follows the last
    // answer.  StreamConn then names the connection to publish on, and the streams end with
    // the request (OpenEnd).  The library holds the request: a connection lost before the
    // end arrives sends the open again from the control gateway, so the app makes each open
    // once (OpenHeldQ).  An open made while the control gateway is between connections goes
    // out at its next login.
    void OpenStream(x2::RequestId request_id, x2::Openmode mode, char replica, algo::strptr name);

    // Return the app's main connection, the one its own requests go out on and the one the
    // gateway it is connected to holds, or NULL while that gateway has no authenticated
    // connection.  A client with placement connections sends control traffic, commands and
    // self-formatted streams here.  The control gateway is a choice, FDb.c_main, and no flag
    // on the connection says so (ControlConnQ).  An ask about one node's metrics is the one
    // request that goes elsewhere (MsubConn).
    lib_x2cli::FConn *MainConn();

    // Subscribe the app to the metrics whose names match REGX, from every node of the
    // gateway set, coalesced to RATE reports a second, under the app's REQUEST_ID.  The call
    // returns at once and sends nothing itself.  Call once, after BeginConnect; the
    // subscription lasts for the life of the process.
    // A gateway serves a metric subscription from its own node's monitor, so the library
    // picks one gateway per node to hold that node's subscription (the control gateway for
    // its own node), dials each, and sends the rate and the subscribe on each session after
    // every login.  RATE becomes the watch rate of each such session, the control session
    // included.  Every definition and update reaches the app through h_msg under
    // REQUEST_ID.  A holder that stops answering is redialed, and once its dial budget is
    // spent its node's subscription moves to another gateway of that node.
    void SubscribeMetric(x2::RequestId request_id, algo::strptr regx, u32 rate);

    // Return the connection that holds the metric subscription of the node PROC_ID runs on,
    // once the app's subscription has gone out on it, or NULL otherwise.  An ask about one of
    // that node's metrics, such as a sample boost, goes out here, because the gateway judges
    // it against the subscription of the session it arrives on.
    lib_x2cli::FConn *MsubConn(ams::ProcId proc_id);

    // End the app's open request REQUEST_ID: the library forgets the request and the
    // streams it holds, so no reconnect opens them again for it.  A stream no other open
    // holds is closed on the gateway carrying it, once no open out there could select it; a
    // stream another open holds stays open with that open's roles.  An unknown request id is
    // ignored.  An app that closes a stream mid-run ends the request that opened it.
    void CloseOpen(x2::RequestId request_id);

    // Ask where stream STREAM_ID ends once every publish this client sent on it before the
    // call is sequenced, and return at once.  STREAM_ID is the stream's id or its write
    // handle.  The sync goes out now when the stream can be published on (StreamConn),
    // behind every publish already written there, and the gateway's GUSyncMsg reaches the
    // app through h_msg, naming the stream by its real id and giving its eof.
    // A stream the app opened through the library (OpenStream) holds the sync until an
    // answer names the stream, and when the stream opens again, after a lost connection or
    // on its attached gateway, the sync goes out there ahead of the app's answer under the
    // new write handle.  A stream open nowhere at the call is synced once it opens; a stream
    // with no row is synced once on the control connection.
    // One sync per stream is out at a time, because the GUSyncMsg names no request and two
    // answers could not be told apart.  So the call refuses a sync while the stream's last
    // sync is unanswered, while the app's close of the stream is owed, or when the client no
    // longer holds the stream's write role (WriteRoleQ).  A refused sync sends nothing and
    // the call returns false; otherwise true.
    bool Sync(x2::StreamId stream_id);

    // True unless the client holds stream STREAM_ID, its id or its write handle, and no
    // write role on it.  A gateway close (revoked, deleted, partclose or preempted), a
    // refused write reopen or a lapse took the role, and the gateway refuses every publish
    // and sync under it, so the library refuses them first (PubWrite, Sync) and WriteRefused
    // reports it.  The library closes a stream that nothing holds, so the role the gateway's
    // close took is then found among the lost roles (FLostwrite), which last as long as the
    // open that held the role.  A stream with no row, such as one the app opened with its own
    // UGOpenStreamMsg, is not refused.
    bool WriteRoleQ(x2::StreamId stream_id);

    // Record that the gateway's close took the write role of stream OS from the session
    // while OPEN, an open of the app's, held it (FLostwrite).  The record outlives the
    // stream's row, so a publish on the stream's write handle is refused after the library
    // closed the stream, and it ends with OPEN or when an answer grants the role again.
    void LostwriteInsert(lib_x2cli::FOpenstream &os, lib_x2cli::FOpen &open);

    // Report a refusal or a gateway error as the error policy says.  Exit prints LINE on
    // stderr and, when END holds, ends the client with exit code 1, naming ENDREASON, when
    // not empty, as why the current connection ended.  Report prints LINE and goes on.  App
    // prints nothing, because the app learns of the refusal from the call that returned it.
    // An empty LINE prints nothing under any policy.
    void PolicyReport(algo::strptr line, bool end, algo::strptr endreason);

    // Report as the error policy says (PolicyReport) that a publish or a sync of stream
    // STREAM_ID, its id or its write handle, was refused because the client no longer holds
    // the stream's write role (WriteRoleQ): the line is <procname>.write_refused, and exit
    // ends the client.  The line prints once until an answer grants the role again, so a
    // producer that publishes on prints one line, not one per record.
    void WriteRefused(x2::StreamId stream_id);

    // Close stream STREAM_ID for writing, and return at once.  STREAM_ID is the stream's id
    // or its write handle.  The gateway drops every role this session holds on the stream,
    // the write role once every publish sent before the close is sequenced, and answers a
    // GUCloseStreamMsg with reason userreq, which reaches the app through h_msg and is the
    // app's evidence that its records got past the gateway.
    // The close goes out now when the stream can be published on (StreamConn).  A stream the
    // app opened through the library holds the close until the userreq answer comes, and
    // sends it again when the stream opens again, as Sync does.  The stream stays open in the
    // library, so a later lost connection opens it again like every stream of a request the
    // app has not ended (CloseOpen).  A stream with no row is closed once on the control
    // connection.  A stream open nowhere and held by nothing, which no answer will come for,
    // is closed when its gateway's connection logs in (GwReconcile).
    void CloseStream(x2::StreamId stream_id);

    // Return the connection a key query of stream STREAM_ID may go out on: that of the gateway
    // the stream is attached to, when that gateway's connection holds the stream open and no
    // read re-open of it is out there (the same test StreamFollow makes before ReadFollow).  NULL otherwise,
    // and the stream's next answer there sends the query.  A read needs no settled stream: a
    // close still draining on another gateway does not race a query.
    lib_x2cli::FConn *ReadConn(x2::StreamId stream_id);

    // Return the connection to publish stream STREAM_ID on: the one held by the gateway the
    // stream is assigned to, or by the gateway the app is connected to for a stream the
    // library knows nothing of.  NULL while that gateway has no authenticated connection or
    // the stream is not open on it; the stream waits, and the answer to its open ends the
    // wait.
    lib_x2cli::FConn *StreamConn(x2::StreamId stream_id);

    // TRUE when every stream the library placed can be published on: its gateway holds an
    // authenticated connection and the stream is open on it.  A producer gates its input on
    // this, so a gateway that goes away pauses the run; the streams attached there are
    // opened again when it answers (GwReconcile), and the app is told each new handle.
    // Cost: O(1); FDb.zd_unready holds the streams that fail the test (StreamSync).
    bool PubReadyQ();

    // TRUE when there is a connection and every connection holds fewer unflushed outbound
    // bytes than the high-water mark (GetHighWater), so a producer on several connections
    // pauses while any one is behind.  Cost: O(1); FDb.zd_conn_full holds the ones behind.
    bool OutRoomQ();
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUConnectMsg(x2::GUConnectMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUConnectMsg

    // The gateway table: every gateway this client may dial, as the gateway it reached names
    // them.  A gateway the rotation already holds, by proc id or by address, stays as it is
    // with its proc id filled in, so a hint can name it.  A gateway the rotation does not
    // hold joins it when -gw named no gateway (gwset_open), so a hint can reach it and a lost
    // connection can fail over to it; a rotation the user named stays what -gw named.
    // void In_GUGatewayMsg(x2::GUGatewayMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUGatewayMsg
    // void In_GUAuthMsg(x2::GUAuthMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUAuthMsg

    // The read REQUEST_ID the library aborted (FDb.abort) on the gateway of the connection
    // being read, or NULL when there is none.  A read aborted on the gateway its stream left
    // goes on under the same request id where the stream opens next, so only the answers of
    // the gateway that carries the abort are the abort's.  Cost: one hash lookup.
    lib_x2cli::FAbort *AbortFind(x2::RequestId request_id);

    // An error from the gateway.  One answering a re-open the library sent is the app's to
    // hear: a stream re-opened after its gateway comes back can be refused (deleted while the
    // connection was down, or the client's right to it taken away).  The error reaches the
    // app under its own request id, once for every open holding the stream through the
    // refused role, each under its own id, and once under the default id when the app's owed
    // close holds that role.  The stream is marked refused so no reconcile asks again.  The
    // end-of-request that follows closes the library's re-open and takes the refused role
    // from the stream with the holds of every open that held it through that role, so a
    // stream held for reading and writing whose write re-open is refused goes on being read.
    // A re-open that timed out is not a refusal.  A client that reconnects during a cluster
    // restart re-opens streams while partitions are still opening, so the request can pass
    // its deadline before any txn answers.  The stream stays, the app hears nothing, and the
    // end-of-request queues the re-open again.
    // An error answering the schema loader is the loader's (SchemaError); the app does not
    // see it, and it costs the app only the fields of the schemas it settles unknown.  An
    // error answering a read the library aborted is that read's own end and is withheld, as
    // is an error under the id of an open the app released.  Any other error is the app's.
    // An error answering a metric's definition (MetricReqQ) reaches the app and is printed as
    // the policy says, but ends neither the client nor its checkpoint: a metric is auxiliary, and
    // the same refusal returns on every login, and one in flight when the app retires the metric
    // is such an error too, since MetricReqQ reads the id's range and no row of the metric.
    // The error policy says what the library does beside handing the error on
    // (PolicyReport): exit prints and ends; report prints and goes on; app prints nothing,
    // because the app reports it itself.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUErrorMsg(x2::GUErrorMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUErrorMsg

    // An open answered, and the request id says whose.  A re-open the library sent
    // (ind_reopen): the stream is open on the gateway that answered with the role the re-open
    // asked for, and the answer reaches the app under the request id of the open that leads
    // that role, with the gateway's handle and the sequence number the cluster holds.  For a
    // stream being placed it is the app's first answer; for a stream the app was reading the
    // read goes out again from the position consumed (Fetch), followed by the owed sync and
    // close (Sync, CloseStream).  A re-open whose role no open holds any more is withheld.
    // An open the app made through the library (OpenStream): under lb the first answer may
    // move the whole connection (GwHintApply); otherwise the open holds the stream with the
    // role its mode asks for, and the stream is recorded as open on the answering gateway.
    // When PlaceTarget names another gateway for a stream no open held before, the stream
    // attaches there, that gateway becomes its placement gateway, and this answer is
    // withheld: the reconciles close it here and open it there.  An open the app already
    // ended (released) holds nothing: the stream it answers is recorded as open so its
    // reconcile closes it when no other open holds it, and the answer is withheld because the
    // app may use the id again.  Anything else is an open the app formatted itself, where the
    // library can only move the whole connection once.
    // Every answer records the stream end it gives (FStreameof), and a direct read of the
    // stream brings that end to the txn.
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUOpenStreamResponseMsg

    // Return the stream attached to a gateway that carries the read the app made under
    // REQUEST_ID (Fetch), or NULL.  Cost: one hash lookup.
    lib_x2cli::FOpenstream *FetchStreamFind(x2::RequestId request_id);

    // An end-of-request.  The end of a re-open the library sent is withheld.  When the gateway
    // refused that re-open, the opens that held the stream through the refused role lose their
    // holds, the other role's opens keep the stream, and a stream no open holds is dropped by
    // its gateway's reconcile.  The end of an open the app made through the library finishes
    // it, so no lost connection sends it again; it is held while any of its streams is still
    // being placed, because the app takes it as "every stream is open", and zd_open_end_Step
    // delivers it after the last answer.  The end of a read the library carries (Fetch) is the
    // app's only when it comes from the gateway the stream is open on and attached to; one
    // from a gateway the stream is leaving is withheld, since the read goes on where the
    // stream opens next.  The end of a read the library aborted itself (FetchEnd) is withheld,
    // because the app has heard it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUEndRequestMsg(x2::GUEndRequestMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUEndRequestMsg

    // Armed step: deliver to the app the end-of-request of every open on zd_open_end, after
    // its last relocated stream has answered: one GUEndRequestMsg under the app's request id,
    // from the main connection.  A request whose streams are placed elsewhere has its end
    // arrive before those streams answer, and the app reads that end as "every stream is
    // open", so the end is held on the request (FOpen.end_held).  The answer that ends the
    // request's last move (FOpenstream.p_relocate cleared on every stream of the request) arms
    // the step.
    // void zd_open_end_Step(); // dmmeta.fstep:lib_x2cli.FDb.zd_open_end

    // An eof report: the only watch this library holds is the checkpoint session's, on its
    // snapshot stream.
    // void In_GUEofMsg(x2::GUEofMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUEofMsg

    // A sync answer MSG, naming the stream by its real id.  It answers the app's sync of that
    // stream (Sync), which is owed no longer, and reaches the app through h_msg.  An answer a
    // stray took is withheld.  A checkpoint shadow learns from it where each of its streams
    // ends before replaying it.
    // void In_GUSyncMsg(x2::GUSyncMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUSyncMsg

    // True when a close for REASON takes every role of the session on the stream, its read
    // role too: the app's own close (userreq) and a preempt.  A revoke, a delete or a
    // partclose takes the write role alone.
    bool CloseEveryQ(x2::Closereason reason);

    // The gateway closed a stream we held.  An involuntary close (preempted by an xwrite
    // open, ACL revoked, or the stream deleted) gets a normal log, so the app sees it without
    // -v.  A userreq close completes the app's own UGCloseStreamMsg and logs at -v level.
    //
    // A close a reconcile sent is answered here.  The answer means every record the stream
    // published here has reached a sequencer and the session holds no role on it, so the
    // stream is open nowhere, and the gateway it is attached to opens it again when an open
    // still holds it.  The answer to a close that moved a stream, or that an open overtook,
    // is withheld from the app.  The answer for a stream no open holds reaches the app when
    // the app removed the last hold (CloseOpen), and is quiet when a gateway close or a
    // refused re-open did (FGwstream.quiet).
    //
    // Any other userreq answer is the app's close (CloseStream): every hold comes off the
    // stream, it is marked closed, and the reconcile takes it off this gateway without a
    // second close.
    //
    // The gateway's own close takes roles from the opens holding the stream and from the
    // app's owed close.  A preempted stream loses every role, since the xwrite open that
    // took it drops the session's read too.  A revoked, deleted or partclose stream loses
    // the write role, and a read open keeps reading.  The app hears the close when an open
    // of the app's loses something by it, except a close of a stream no write open holds
    // while the client keeps its read role (UAWriteEndMsg).
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUCloseStreamMsg
    // void In_GUAckMsg(x2::GUAckMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUAckMsg

    // A record MSG: each read the library carries (Fetch) on one of the record's streams (the
    // stream, its partition, its lane) has consumed it and every position it covers on that
    // stream.  A partition read and a read of one of its children both advance on the one
    // record.  A record of a read the library aborted, which no carried read takes, is
    // withheld (AbortRecordQ).
    // void In_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.Txnmsg

    // A gap MSG: positions [beg,end) of the stream a read carries hold no record for this
    // reader, because retention freed them on every holder asked or the gateway withholds
    // their keys from the reader.  A read whose next position lies inside the gap resumes
    // at its end, so a re-read after a reconnect asks for the first position that can still be
    // delivered.  A gap of a read the library aborted (FetchEnd) is withheld.
    // void In_GapMsg(x2::GapMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GapMsg
    // void In_HbMsg(x2::HbMsg &); // dmmeta.dispatch_msg:lib_x2cli.In/x2.HbMsg

    // Step on cd_conn_read: dispatch a bounded chunk of the conn's framed inbound messages,
    // then yield to the rest of the main loop.  A shm conn's transport hands over up to its
    // slot's burst of messages every cycle, so a step that retired one would fall behind and
    // the backlog would grow in the in-buffer or stall a gateway that had capacity.  The
    // arrival rate sets the departure rate, and the buffer's size limit is a ceiling that only
    // a real overload reaches.  The chunk stays bounded so a saturated conn cannot starve the
    // publish, outflow and timer steps.
    // The chunk ends when the process stops being a live participant: a dispatch that declares
    // the conn dead or asks the main loop to stop ends the pass, and the eof step owns what
    // follows, so a dying one-shot tool does not act on the buffered end-of-request behind a
    // fatal gateway error.  A conn being left for another gateway (move) hands the app nothing
    // more, because the response that carried the hint is answered again on the new connection.
    // A message the library's own handler marked as its business (withhold) is not handed over.
    // A held conn that still reports reads because its TLS handshake was open queues the hold
    // again once the handshake has ended (cd_conn_disarm_Step).
    // void cd_conn_read_Step(); // dmmeta.fstep:lib_x2cli.FDb.cd_conn_read

    // Step on cd_conn_eof: retire a conn that ended, or that the library hung up.  The conn is
    // deleted, and its disconnect line names the socket error, or the gateway answer that made
    // the client end it (FConn.endreason).  The control gateway's connection that ended is told
    // to the app and reconnects through the retry budget.  A pinned gateway's (GwPin) is told to
    // the app too, and its reconcile dials it again.  Any other connection was the library's
    // own: its gateway's reconcile dials it again while the gateway is wanted, and a hung-up
    // connection ends quietly.  The connections to the other gateways of the set stay.
    // void cd_conn_eof_Step(); // dmmeta.fstep:lib_x2cli.FDb.cd_conn_eof

    // lib_ams inbound callback for a shm-backed conn: the ring already
    // delivers one complete framed ams::MsgHeader, so copy it into the
    // conn's in-buffer and queue the conn for the normal read/dispatch
    // step -- the framing/dispatch above the transport is reused verbatim.
    //
    // A message that does not fit the buffer stays in the ring, and the
    // reason is the rate at which the two sides run.  Consider a worker that
    // reads a stream and republishes what it reads: its reads arrive at ring
    // speed while its republishes are paced by the commit-ack return, so for
    // as long as that lasts it retires less than the ring delivers.  A buffer
    // that accepts everything absorbs the difference until the process dies
    // of the memory -- a relay reaches a gigabyte in under a minute.
    //
    // The general fact is that a buffer which grows to fit whatever is
    // pushed into it converts the ring's backpressure into heap.  The ring
    // is already a bounded queue whose writer stalls when it fills; copying
    // it into memory that cannot stall is what removes the bound.
    //
    // So a message that would grow the buffer past its allotted size is left
    // unread -- lib_ams::UnreadMsg, the same refusal a uproc relay makes when
    // its output ring has no room -- and lib_ams re-presents it once the
    // dispatch step has made space.  The ring fills, the gateway writing it
    // stalls, and the conn holds no more than the socket transport's
    // in-buffer does.  An empty buffer accepts unconditionally, so a message
    // larger than the whole buffer is still delivered rather than stuck
    // forever behind a size it can never satisfy.
    //
    // A conn whose input is held (ReadHoldApply) takes nothing from SHM.  The
    // message stays in the ring, and the ring leaves lib_ams's poll list, since a
    // refused ring left there would be presented again on every pass and keep the
    // loop from sleeping for as long as the hold lasts.  The conn keeps the ring
    // in c_in_shm, and the release puts it back (cd_conn_arm).  The gateway
    // writing the ring meets a full ring as a parked writer, the backpressure a
    // socket's closed window gives it.
    void ShmConnRead(lib_ams::FShm &shm, ams::MsgHeader &msg);

    // Drain complete framed messages from CONN's out buffer, a shm conn's, into
    // its outbound ring (c_out_shm), the shm analogue of out_Outflow.  The out
    // buffer is a Msgbuf of ams::MsgHeader records, so the drain peels one header
    // at a time by its length.  Return true when the ring refused a message for
    // want of room: the rest stays buffered, and the caller moves CONN to
    // cd_conn_ringfull.
    //
    // Say the gateway stops reading this ring, because a publish grant holds its
    // framing or because it is stopped outright.  The ring fills, and the next
    // write is refused.  Room is made by the gateway's reads alone, which this
    // process can do nothing to bring about.  A write that waited for that room
    // inside the step would spin a core for as long as the gateway stays away,
    // and every other step of the client, its heartbeat among them, would wait
    // behind it.
    //
    // So a refused write stops the drain.  It has parked this process as the
    // ring's writer (lib_ams::ParkWriter), and the gateway's drain sends the
    // writer's wakeup, which starts the pass on which cd_conn_ringfull retries.
    //
    // Two refusals are not waits, and the drain discards the message to keep
    // them from stalling the conn for good.  A ring that is no longer writable
    // has lost its gateway.  A message larger than the ring's max_msg_size, on a
    // ring with no board, never fits, since no drain makes room for it.
    bool OutflowShm(lib_x2cli::FConn &conn);

    // Send what CONN's out buffer holds toward its gateway, and take CONN off the
    // outflow rotation once it holds nothing or its transport refuses the rest.  A
    // socket conn writes the socket (out_Outflow).  A shm conn writes its ring
    // (OutflowShm), and a refused write moves it to cd_conn_ringfull.  The call
    // ends with the h_outflow hook, which lets a no-ack producer refill the
    // buffer.  cd_conn_outflow calls it for each conn on its rotation, and
    // cd_conn_ringfull for each conn whose ring refused a message.  Return true
    // when bytes left the buffer.
    bool ConnOutflow(lib_x2cli::FConn &conn);

    // Flush the out buffer of every conn on the outflow rotation.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_conn_outflow_Step(); // dmmeta.fstep:lib_x2cli.FDb.cd_conn_outflow

    // Retry the outflow of every shm conn whose out ring refused a message.  The
    // step is a Callback: it pins nothing, and runs on the passes the loop takes
    // anyway.  The pass that the gateway's drain starts, through the writer's
    // wakeup, is the one where the retry writes.  A refused retry parks the writer
    // again.  A retry that moves bytes pins next_loop, since an earlier step of the
    // pass may wait for the room it made.
    // void cd_conn_ringfull_Step(); // dmmeta.fstep:lib_x2cli.FDb.cd_conn_ringfull

    // Post-increment a SeqmsgId cursor: return its current value and advance the seqno by one.
    // A sequenced publisher hands the returned id to the gateway and keeps ID pointing at the
    // next seqno to send.
    x2::SeqmsgId Postincr(x2::SeqmsgId &id);

    // Publish PAYLOAD over CONN as a bare x2.Seqmsg carrying no ack.  ID is the (ephemeral
    // write handle, seqno) the record claims, so the gateway can reject an out-of-order or
    // duplicate write.  The wire message is assembled in SCRATCH, which the caller reuses
    // across publishes.  Shared by the no-ack producers (x2write, x2bench -seqmsg); a write is
    // confirmed by reading the stream back at an ack level.  PubWrite counts the publish
    // against CONN's pubcredit on the handle's partition.  Return false when the publish is
    // refused (PubWrite): the client no longer holds the stream's write role, or PAYLOAD holds a
    // message of a registered layout with no number yet.  A refused record is not sent, so a
    // caller that advanced its seqno past ID rewinds it before it publishes again.
    bool PublishSeqmsg(lib_x2cli::FConn &conn, algo::ByteAry &scratch, x2::SeqmsgId id, ams::MsgHeader *payload);

    // Send a heartbeat on every connection that negotiated them, and write each socket
    // connection's out buffer toward its gateway, reading nothing and calling no app hook.
    // A gateway kills a connection whose client sent nothing for its deadline (10 s by
    // default), and the heartbeat step runs only while the main loop turns, so an app that
    // waits outside the main loop (a child process it runs to its end) calls this at least
    // once a second for the whole wait.  The step's own stall check then reopens its silence
    // window, since nothing was read meanwhile (cd_conn_hb_Step).
    void HeartbeatAll();

    // Run BASH to its end and return its wait status; with OUT, also return its standard output
    // in OUT.  Every child a process linking lib_x2cli waits for goes through here (badline
    // x2cli_child), because the wait holds the main loop, and the main loop sends the
    // heartbeats each gateway judges the process's connections by: the wait sends them itself
    // (HeartbeatAll) every 100 ms until the child exits, so a child that outlasts a gateway's
    // deadline (10 s by default) costs no connection.  The output goes to a file the call reads
    // after the exit, since a read of a pipe would block between heartbeats.  A process with no
    // connection pays one poll interval at most.
    int ChildRun(command::bash_proc &bash, algo::cstring *out = NULL);

    // Run the shell command CMD to its end through ChildRun and return its wait status.
    int ChildRun(strptr cmd);

    // Step lathist, InlineRecur once a second once LathistBegin sets FDb.lathist: close the window
    // of each latency histogram this client records (lib_ams::LathistSnapshotAll), so its
    // metrics publish one reading per window, as a module's main loop closes its own.
    // O(histograms), a handful.
    //     (user-implemented function, prototype is in amc-generated header)
    // void lathist_Step(); // dmmeta.fstep:lib_x2cli.FDb.lathist

    // Arm the lathist step, which closes the windows of the latency histograms this client
    // records once a second.  A client that creates a histogram (lib_ams::LathistCreate) calls
    // it once at setup; one with none leaves the step off.
    void LathistBegin();

    // Send the next connection's heartbeat, and end a TCP connection whose gateway has been
    // silent for the deadline it granted at connect (FConn.hbtimeout), so the rotation moves on and the retry budget decides whether
    // the client survives.  Only a TCP connection judges its gateway's silence.  A
    // native-api userproc reaches its one gateway over the shm bridge, and a gateway that
    // stalls for twelve seconds behind an I/O storm would otherwise exit a client that has
    // no other gateway to rotate to and, with no restart budget, stays down.  A connection is
    // on this step's list only when the gateway's connect reply grants heartbeats: a socket
    // client's -hb asks for them, and a bridged child has them only when its userproc
    // definition sets -hbtimeout, since its supervisor, as its parent, sees it end.
    // The silence counts only once the client itself has run for that deadline.  A step
    // or hook that stops the main loop stops the heartbeat with it, so a gap of more than
    // two seconds since this step's last run logs lib_x2cli.loop_stall to the slowness log
    // category, which atf_x2 turns on in its clusters, since a process under valgrind stops
    // that long as a matter of course.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_conn_hb_Step(); // dmmeta.fstep:lib_x2cli.FDb.cd_conn_hb

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/metric.cpp
    //

    // Define the metric NAME, of TYPE in UNIT, which the app publishes through its
    // session, and return it; a NAME already defined returns the metric it names.
    // NAME is <client>.<name>, and the gateway keeps it under the head client. and the
    // session's principal as client.<principal>.<client>.<name>, a '.' in the principal
    // reading %2E.  LABEL is the metric's label
    // tuple, printed: its head is the Prometheus family and each attribute a
    // label, and empty leaves the metric off the /metrics page.
    //
    // The call records the metric and returns.  The definition is owed to the
    // main connection from here on, and goes out on it once that connection has logged
    // in.  A gateway that refuses it answers a GUErrorMsg under the metric's
    // request_id, which reaches the app through h_msg.  The refusal ends neither
    // the client nor its checkpoint, whatever the error policy, since a metric is
    // auxiliary and the gateway restates the same refusal on each login.
    // A refusal that arrives after the app retired the metric is the same refusal.
    lib_x2cli::FMetric &MetricDef(algo::strptr name, x2_MetricTypeEnum type, x2_UnitEnum unit, algo::strptr label = "");

    // Set METRIC to VALUE with N updates in all, and owe the new value to the main
    // connection, when either differs from what METRIC holds.  A value set again
    // before the next pass replaces the one owed.
    void MetricSetN(lib_x2cli::FMetric &metric, u64 value, u64 n);

    // Set METRIC to VALUE, counting one update, when VALUE differs from the value
    // METRIC holds, since a reader learns only from a change.
    void MetricSet(lib_x2cli::FMetric &metric, u64 value);

    // Return whether REQUEST_ID is in the range of the ids a metric's definition goes
    // out under, so a GUErrorMsg under it is a refused metric definition.  The range
    // holds the id of a live metric and of one the app retired, whose refusal can
    // still be in flight, and no row stands for either.
    bool MetricReqQ(x2::RequestId request_id);

    // Retire METRIC and forget it.  When the main connection's session holds its
    // definition, the retirement goes out on it now; otherwise no session holds the
    // metric, and the row alone goes.  A refusal of the definition that is still in
    // flight comes back under the id the definition went out under, which
    // MetricReqQ still tells from an error of the app's own.
    void MetricUndef(lib_x2cli::FMetric &metric);

    // Owe the whole metric table to CONN, the main connection, which has just
    // logged in on a session that holds none of it.  Every definition and every
    // value goes out again on the next pass, in the order the app defined the metrics, so
    // the gateway's metrics resume where the last session left them, and a gateway that
    // refuses the metrics past its bound refuses the same ones on each login.
    void MetricRestate(lib_x2cli::FConn &conn);

    // Send the main connection what it is owed: each metric's definition, when its
    // session does not hold it yet, and then the metric's value, when it has one.
    // While the main connection is down, or has not been sent the table yet, the
    // list waits, and the step leaves the loop to sleep; the login that brings the
    // connection back restates the table (MetricRestate).  A settle request the app made
    // (MetricSettleAsk) goes out behind everything the list owed.
    // Each definition that goes out is told under -verbose as lib_x2cli.metric_def_out,
    // so a test that must act after the gateway has the definition can wait for it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_metric_send_Step(); // dmmeta.fstep:lib_x2cli.FDb.zd_metric_send

    // Ask to hear that the gateway has handled every definition, value and retirement the app
    // sent so far.  The request goes out behind them on the main connection once its session
    // holds the table, and the gateway's answer, the end of that request, reaches the app through
    // h_msg; MetricSettledQ then answers true.  A refusal of a definition comes back before the
    // answer, since the gateway handles the messages of one connection in order.  An app that
    // ends right after its last set (x2write -payload:metric) waits for this, or it would end
    // with definitions unsent and refusals unheard.  Each ask covers what the app sent before
    // it: an ask after an answer starts a new settle, and an ask while the request is in
    // flight has another request follow its answer (MetricEnd).
    void MetricSettleAsk();

    // Return whether the app asked to settle (MetricSettleAsk), the table is sent, and the gateway
    // answered the request.
    bool MetricSettledQ();

    // The end of request MSG.  The answer to the settle request completes the settle when it
    // comes on the main connection, unless the app asked again while it was in flight: then
    // another request goes out, behind what the app sent since.  The app hears the end as
    // every other end.  Return whether MSG answers the settle request.
    bool MetricEnd(x2::GUEndRequestMsg &msg);

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/pubcredit.cpp
    //

    // Write MSG, a formatted publish to the partition of STREAM_ID, to CONN, and count its bytes
    // against CONN's pubcredit there.  Every native publish goes through here, because the
    // gateway counts every publish it reads on a granted partition and the two counts must
    // agree.  A publish after which another of its size would not fit under the limit tells the
    // gateway, ahead of the publish, that the library ran out, with the count; one report is
    // sent per limit.  A partition with no grant counts nothing, and a client whose pubcredit is
    // off (Cmdline.pubcredit) counts nothing at all.
    // Return false, writing and counting nothing, when the client no longer holds the stream's
    // write role (WriteRoleQ; WriteRefused reports it) or when MSG is an app message whose
    // registered layout has no type number yet (lib_x2cli::AppmsgOut).  Otherwise return true.
    bool PubWrite(lib_x2cli::FConn &conn, x2::StreamId stream_id, algo::memptr msg);

    // Report that the app is waiting on CONN's pubcredit for the partition of STREAM_ID,
    // because PubRoomQ said its next publish does not fit.  Call it each time the app decides
    // to wait.  The report goes out once per limit, and the gateway answers it with a limit that
    // admits any one publish once it has let go of everything this client had sent, so the wait
    // ends with a GUPubcreditMsg on CONN.  A partition with no grant sends nothing.
    void PubStall(lib_x2cli::FConn &conn, x2::StreamId stream_id);

    // Take the gateway's grant MSG for the connection it arrived on.  The first grant on a
    // partition comes ahead of the answer to the connection's write open there, so it makes the
    // credit with nothing counted, and that first limit is one window.  The limit only rises, so
    // a grant overtaken by a later one changes nothing.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUPubcreditMsg(x2::GUPubcreditMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUPubcreditMsg

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/read.cpp
    //

    // Compile INC, a reader's -inc regx, into REGX: SQL-style, matched anywhere in the text a
    // record prints.  Return false when INC does not compile, so the reader refuses it.
    bool IncRegxReadMaybe(algo_lib::Regx &regx, algo::strptr inc);

    // The remedy a reader prints when IncRegxReadMaybe refuses its -inc regx.
    algo::strptr IncRegxRemedy();

    // Append MSG to BATCH, as the message at position SEQ of STREAM_ID, at PART_SEQ
    // of its partition, sequenced at SEQ_TIME and produced at EVENT_TIME, one of the
    // NMSG messages of the record that carried it.  The entry is padded to 8 bytes
    // so the next one is aligned.
    void AppendEntry(lib_x2cli::FBatch &batch, x2::StreamId stream_id, u64 seq, u64 part_seq, algo::UnTime seq_time, algo::UnTime event_time, ams::MsgHeader &msg, u32 nmsg = 1);

    // Return the entry at index IDX of BATCH, the layout AppendEntry writes.
    lib_x2cli::Entry &GetEntry(lib_x2cli::FBatch &batch, u32 idx);

    // Return the message ENTRY describes, which AppendEntry wrote right after it.
    ams::MsgHeader &GetEntryMsg(lib_x2cli::Entry &entry);

    // Append MSG to the batch READ is filling, as AppendEntry describes it with
    // STREAM_ID, SEQ, PART_SEQ, SEQ_TIME, EVENT_TIME and NMSG.  A read that took its
    // last batch to its caller starts a new one.
    void AppendMsg(lib_x2cli::FRead &read, x2::StreamId stream_id, u64 seq, u64 part_seq, algo::UnTime seq_time, algo::UnTime event_time, ams::MsgHeader &msg, u32 nmsg = 1);

    // Mark READ done once every stream it reads has reached the end of its range.
    // A read the app hears through h_msg (tell) is owed its one end (zd_read_end).
    void ReadDoneMaybe(lib_x2cli::FRead &read);

    // Fail READ with TEXT because the gateway refused its open or a fetch for REASON, and
    // keep REASON in read.reason, so the app tells a lasting refusal (Unauthorized) from a
    // passing one.  The first failure of a read names it.
    void ReadRefuse(lib_x2cli::FRead &read, x2::Reason reason, algo::strptr text);

    // Mark READSTREAM done: its fetch reached the end of its range or ended.  It
    // leaves the index of live fetches, so the stream is free for another read.
    void ReadstreamDone(lib_x2cli::FReadstream &readstream);

    // Fail READ with TEXT: the gateway refused it, and nothing more arrives for it.  A read
    // the app hears through h_msg (tell) is owed its one end (zd_read_end).
    void ReadFail(lib_x2cli::FRead &read, algo::strptr text);

    // Inline step, which runs in each pass while zd_read_end is not empty: tell the app the
    // one end of the first read on the list, a read it hears through h_msg (tell), under the
    // read's open_req, with retcode 0 once the read took every answer and 1 when it failed:
    // with the reason when the library failed it, and with no text when the gateway's error,
    // which the app heard, refused it (FRead.refused).  The read leaves the list.
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_read_end_Step(); // dmmeta.fstep:lib_x2cli.FDb.zd_read_end

    // True when KEYSPEC, the key part of an address, names one plain key of the keyed index,
    // s[k]: no range, history, prefix or named index.  Several such addresses of one stream
    // read together (ReadOpenList), and one key query looks them all up.
    bool KeyPlainQ(x2::Keyspec &keyspec);

    // Return why the address with key part KEYSPEC and position range RANGE, as
    // lib_x2prot::SplitKeyAddr split it, cannot be read by key, or an empty string when a read
    // takes it.  A key names no position, so a position range beside it is refused; a history
    // window must be one KeyWindowMaybe reads; and a window beside a prefix must be the follow
    // `@..`, since every other window names the history of one key.  A plain key longer than
    // a key query's chunk (max_key_get_bytes) is refused too, since no chunk could carry it;
    // the gateway may refuse a shorter one by its own bound, as Message_too_large, which fails
    // the read.  An address that names no key is no key read, and is not judged here.
    tempstr KeyAddrRefusal(x2::Keyspec &keyspec, algo::strptr range);

    // Return the offset in KEY, packed x2.Key records, past the chunk of keys that starts at
    // offset BEG: as many keys as one query carries, at most max_key_get of them in at most
    // max_key_get_bytes.  The gateway refuses a query of more keys, and tears the connection
    // down for a frame past its inbound cap.  A chunk holds one key at least, which
    // KeyAddrRefusal bounded; BEG at the end of KEY returns BEG.
    u32 KeyChunkEnd(algo::ByteAry &key, u32 beg);

    // The connection named CONN was lost.  The key query of each read out on it is owed a
    // send: at once when the stream is attached to a gateway still connected, or with the
    // stream's next answer there (ReadFollow).  The answers of the page or the chunk out may
    // arrive twice.
    void ReadConnLost(algo::strptr conn);

    // Stream OS just answered on CONN, the connection of the gateway it is attached to, and
    // no read re-open of it is out there.  The key query of each read of OS owed a send goes
    // out on CONN.
    // One stream carries one live read (ind_readstream), so the lookup is O(1).
    void ReadFollow(lib_x2cli::FConn &conn, lib_x2cli::FOpenstream &os);

    // Stream STREAM_ID will not open again: its read re-open was refused, or it was dropped.
    // The one read of it (ind_readstream), when its key query is owed a send, fails with TEXT,
    // so no caller waits on a query nothing sends.
    void ReadStreamEnd(x2::StreamId stream_id, algo::strptr text);

    // Return the read whose key query REQUEST_ID is, or NULL: a tool that hears a read through
    // h_msg (tell) finds the read an answer belongs to.
    lib_x2cli::FRead *ReadOfQuery(x2::RequestId request_id);

    // An answer MSG to the open of READ: one stream the spec names.  The stream joins
    // the read with the range the spec states, resolved against the positions the
    // answer gives, or with the key part of its key address.  A stream the read
    // already holds is the library re-opening it after a lost connection, which
    // carries a fetch on (Fetch) and asks a lost key query again (ReadConnLost,
    // ReadFollow).  A stream another read of this connector holds fails this one: the
    // gateway labels records with their stream alone, so two reads of one stream on
    // one session could not tell their records apart.
    void ReadOpenAnswer(lib_x2cli::FRead &read, x2::GUOpenStreamResponseMsg &msg);

    // The open of READ ended, with RETCODE and TEXT when the gateway refused it: every
    // stream it answered with is known, so each one starts.  An open that matched no
    // stream fails.
    void ReadOpenEnd(lib_x2cli::FRead &read, i32 retcode, algo::strptr text);

    // The fetch or key query of READSTREAM ended, with RETCODE and TEXT when the
    // gateway refused it.  The gateway writes a request's records before its end, so
    // every record it asked for has arrived.  A chunk of plain keys is followed by the
    // next chunk, and a page that closed with a resume key by the next page, each on the
    // connection of the gateway the stream is attached to now.  A range raised while the fetch was out
    // (ReadExtend) is fetched on from there.  The request of a closed read was
    // aborted, and its end means no record of it is still on the way, so the row goes.
    void ReadFetchEnd(lib_x2cli::FReadstream &readstream, i32 retcode, algo::strptr text);

    // Release READ: abort each fetch or key query that has not ended, end its open so
    // no lost connection opens its streams again, and delete it with what it buffered.
    //
    // A fetch that is aborted still delivers the records the gateway had on the way,
    // and a record names its stream alone, so a new read of the stream would take
    // them for its own.  So the stream of an aborted fetch stays held, by a row that
    // belongs to no read and drops what arrives, until the gateway ends the fetch
    // (ReadFetchEnd).  A key query's records name its request id, which no later read
    // takes, so its row goes at once, and its stream is free even when the lost
    // session took the query's end with it; the query is aborted on the connection it
    // is out on (ReadstreamAbort).  A read the app hears through h_msg hears no end
    // once it is released.
    void ReadRelease(lib_x2cli::FRead &read);

    // Open a read of SPEC, name[@range] or a key address as x2read takes it, with the
    // fetch asking for ACKLEVEL, and return it.  A bare name reads from the beginning
    // and follows the stream, name@0..eof reads what the stream holds at the open and
    // ends, name@eof.. follows new records only.  A name that matches several streams
    // reads each.  SPEC may be a key address instead:
    //
    // name[k]          the newest record of key k; a key that stands nowhere answers at
    // once and adds no record
    // name[a]..[b]     the newest record of each key from a up to b, in key order;
    // name[p%] each key that starts with p, name[] every key
    // name[k]@window   the history of key k: positions (N, N..M, ..M, -N.., eof-1) or
    // a time window (<time>..<time>)
    // name[k]@..       a follow: the newest record, then each newer one as it lands;
    // name[p%]@.. follows every key under p
    // name:index[...]  the same over a declared index, a dense index taking an id
    //
    // A key read ends at its last answer, and a follow never ends.  A key query that a lost
    // connection took is asked again, so its answers may arrive twice.  The open goes out on
    // the next pass of the main loop.  Throw with the reason when SPEC does not parse, or names
    // a key part KeyAddrRefusal refuses.
    lib_x2cli::FRead &ReadOpen(algo::strptr spec, u8 acklevel);

    // Open one read of every address in SPECS, as ReadOpen opens one, with the fetch asking
    // for ACKLEVEL, and return it.  Several addresses read together when each names one
    // plain key of one stream name, s[k] (KeyPlainQ), as x2read reads `s[a] s[b]`: their keys
    // ride one key query, a chunk at a time (max_key_get, max_key_get_bytes), and a key given
    // twice is asked once.  With TELL the app hears the read through h_msg in place of a
    // batch: each record as the gateway sent it, a key's miss as a del-flagged x2.KeyedMsg,
    // and one x2.GUEndRequestMsg under the read's open_req once the read ends (zd_read_end),
    // retcode 0, or 1 with the reason when the library failed it (zd_read_end_Step); the ends
    // of the read's open and queries are the library's.  Throw with the reason for an empty SPECS, a spec that does not parse or
    // that KeyAddrRefusal refuses, and several specs that are not all plain keys of one name.
    lib_x2cli::FRead &ReadOpenList(algo::aryptr<algo::cstring> specs, u8 acklevel, bool tell);

    // Subscribe to the metrics whose names match REGX, from every node of the gateway
    // set, coalesced to RATE reports a second, and return the read that receives the
    // definitions and updates.  A process subscribes once; throw when it has.
    lib_x2cli::FRead &MetricOpen(algo::strptr regx, u32 rate);

    // Return true when READ holds something for its caller: a batch, or its end.
    bool ReadReadyQ(lib_x2cli::FRead &read);

    // Raise the end of READ, a range read of one stream, to END, and return an empty
    // string, or the reason READ takes no raise.  The positions the raise adds are
    // fetched at once, or once the fetch that is out ends.  A read that took its range
    // waits for more instead of ending, so a program that paces its reading asks for
    // each step its pace releases, and the gateway delivers at that pace.  A read whose
    // open has not answered, a failed read, a read of several streams and a key read
    // take no raise.
    tempstr ReadExtend(lib_x2cli::FRead &read, u64 end);

    // Return the body MSG carries for a program: the data of a raw, a text or a JSON
    // message, looking through every wrapper lib_x2cli::UnwrapMsg removes (a keyed
    // record, headers, an event time), and the whole message for any other.  The span
    // points into MSG.
    algo::strptr GetMsgData(ams::MsgHeader &msg);

    // Return why a read that has nothing may not wait: the other reads hold readbuf
    // bytes that no caller has taken, and it names them.  Its records come over the
    // same connection, so waiting for them would let the others grow past the bound.
    tempstr GetReadFullText();

    // Hold the connections' input while the reads hold readbuf bytes or more that no
    // caller has taken, and read on once a caller took some (lib_x2cli::ReadPause).  A
    // client calls it before each pass of the main loop.
    void ReadHoldUpdate();

    // Take the batch READ is filling, for its caller, who owns it from then on and
    // deletes it; the read starts a new one with its next message.  Return NULL when
    // the read holds no batch.
    lib_x2cli::FBatch *ReadTake(lib_x2cli::FRead &read);

    // The client dropped READ: release it now, or once the checkpoint callback that runs
    // has returned, since a release aborts fetches and closes the open, which a callback
    // running inside a step must not do (zd_read_drop).
    void ReadDrop(lib_x2cli::FRead &read);

    // Inline step, which runs in each pass while zd_read_drop is not empty; ReadDrop
    // arms it inside a checkpoint callback.  Release the first read on the list, which a
    // client dropped while the callback ran.  The release deletes the read, and the list
    // with it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_read_drop_Step(); // dmmeta.fstep:lib_x2cli.FDb.zd_read_drop

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/req.cpp
    //

    // Return the request id of the app's next request: the process's proc id, which
    // lib_ams::InitProcspec sets for a -proc attach and which is 0 over a socket, and the next
    // number from 2.  Value 1 is the default request id,
    // which names no request, so under proc id 0 an issued id never equals an unissued one.  A txn stamps a userproc's direct read
    // with the proc id of its lane and answers under that id (lib_x2prot::UserprocReadreqStamp),
    // so an id under another proc id never finds its answer.
    x2::RequestId NextAppRequestId();

    // Tell the client that a handler changed what a caller may wait on (h_wake).
    void Wake();

    // Return the bytes the reads hold that no caller has taken: the batch each read is
    // filling.  A batch the client took is the client's, and is not counted.
    u64 UntakenBytes();

    // Return true when the reads hold readbuf bytes or more untaken.
    bool ReadFullQ();

    // A connection drained its out-buffer: a publish may wait for it, held or in a
    // caller, and it reaches the app as no message.
    void ReqOutflow();

    // A connection logged in: wake, since a caller may wait for the login, send the
    // commands that waited for it (CmdStartHeld), and start
    // the resume of a checkpoint reader whose run the client armed (CkptArm), whose
    // first request may go out now and not before.
    void ReqAuthOk();

    // The connection CONN dropped: settle the acked publishes.  When it retires, its
    // commands end (CmdDisconnect), the writers stalled on its grants wake, and the
    // room its out-buffer held comes free (WriteWakeRoom), all in ConnRetire.
    void ReqDisconnect(lib_x2cli::FConn &conn);

    // Return why the reads may not hold READBUF bytes that no caller has taken, or an
    // empty string when they may: a batch indexes its records by u32 offset, and a pass
    // may read past readbuf, so readbuf stays at half the range.  A client asks before
    // it loads anything, so a refused connect leaves the process as it was.
    tempstr GetReadbufError(u64 readbuf);

    // Start serving requests once the client began its connect: the reads may hold READBUF
    // bytes no caller has taken (GetReadbufError).
    void ReqStart(u64 readbuf);

    // Ask to leave the cluster once every writer has sent what it holds, or at
    // DEADLINE (none when zero), whichever comes first (LeaveMaybe).
    void LeaveRequest(algo::SchedTime deadline);

    // Leave the cluster when a leave was asked for and no writer holds or owes
    // anything, or its deadline came: every connection is closed and none is dialed
    // again.  A client whose caller never waits calls it before and after each pass.
    void LeaveMaybe();

    // Record whether the library gave up the connection for good (ENDED), as the
    // client that runs the loop learns it; the change marks every wait due, since
    // each fails once the connection ended.
    void ReqEndSet(bool ended);

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/reqin.cpp
    //

    // An open answered with stream MSG, and the request id says whose: a read's or a
    // writer's.
    //     (user-implemented function, prototype is in amc-generated header)
    // void ReqIn_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUOpenStreamResponseMsg

    // An end-of-request MSG: the end of a read's open, of the fetch of one of its
    // streams, of a writer's open, or of a command.  A read the app hears through h_msg
    // (tell) hears one end, the library's (zd_read_end_Step), so the ends of its open and
    // of its queries are kept from h_msg (FDb.untold).
    // void ReqIn_GUEndRequestMsg(x2::GUEndRequestMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUEndRequestMsg

    // An error MSG from the gateway, which refuses the request it names: a read's
    // open or fetch, a writer's open, or a command.  The read, the writer or the
    // command fails with the gateway's words.
    // void ReqIn_GUErrorMsg(x2::GUErrorMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUErrorMsg

    // A record MSG: each message it carries joins the batch of the read that reads
    // one of its streams -- the stream, its partition or its lane -- at the position
    // it holds there, and the read moves past every position the record covers.  A
    // message below the position the read has reached was delivered already.
    // void ReqIn_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.Txnmsg

    // One answer MSG to a stream's key query, found by the query's request id.  Each
    // record joins the batch of the stream's read at the position it holds, in the order
    // the index answers, unless the app hears the read through h_msg (tell).  A key that
    // stands nowhere answers as a del-flagged x2.KeyedMsg, which adds no record to a batch.
    // An x2.Key closing a full page is the key the stream's next page starts at, which its
    // end sends (ReadFetchEnd).
    // void ReqIn_GUQueryRecMsg(x2::GUQueryRecMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUQueryRecMsg

    // A gap MSG: positions of a stream a read reads are gone, freed by retention, and
    // the read resumes past them.
    // void ReqIn_GapMsg(x2::GapMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GapMsg

    // A metric definition MSG, for the metric subscription.
    // void ReqIn_GUDefMetricMsg(x2::GUDefMetricMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUDefMetricMsg

    // A metric update MSG, for the metric subscription.
    // void ReqIn_GUUpdateMetricMsg(x2::GUUpdateMetricMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUUpdateMetricMsg

    // A metric withdrawal MSG, for the metric subscription.
    // void ReqIn_GUUndefMetricMsg(x2::GUUndefMetricMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUUndefMetricMsg

    // An ack MSG.  The gateway answers each publish of an acked writer with one, and
    // a publish of any other writer only when it rejects it.  A repeat of a record
    // the gateway already holds is no rejection.  Any other reason is counted, with
    // the first one's reason kept (FWrite.nreject, FWrite.reject_reason), and fails the
    // writer of the stream, since the records after the rejected one would not
    // follow on.
    // void ReqIn_GUAckMsg(x2::GUAckMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUAckMsg

    // A sync answer MSG: every publish of the connection on the stream reached its
    // txn, and the stream's eof then.
    // void ReqIn_GUSyncMsg(x2::GUSyncMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUSyncMsg

    // The gateway closed a stream, MSG says why.  The app's own close is expected.
    // Any other close fails the writer that holds the stream, and fails the read only
    // when the close takes the read role (CloseEveryQ), as In_GUCloseStreamMsg decides.
    // A read of a revoked, deleted or partclose stream stays open, as the C++ client's
    // does (atf_x2cli.Hold): the app hears the close through the writer's failure, and
    // a deleted stream's read ends when a reconnect's reopen is refused.
    // void ReqIn_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.ReqIn/x2.GUCloseStreamMsg

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/schema.cpp
    //

    // Make REQUEST_ID the id of the key query out for SCHEMA, the null id when none is out.
    // This is the one place the id changes, so FDb.ind_schema_req finds each query out.
    void SchemaReqSet(lib_x2cli::FSchema &schema, x2::RequestId request_id);

    // Step (InlineRecur, each second while a key query is out; SchemaAskDrain arms it by the
    // insert into zd_schema_asked): expire each query out past schema_wait_sec, the oldest first.
    // A schema_wait_sec of 0 expires none.  zd_schema_asked holds the queries in the order they
    // went out, so the pass stops at the first one still in time.  Cost: one call per query
    // expired, then one compare.
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_schema_asked_Step(); // dmmeta.fstep:lib_x2cli.FDb.zd_schema_asked

    // Begin loading schemas the way LOAD says, for a client that reads records naming them.  The
    // call opens /sys/schema for read under a request id of the library's own and returns; the
    // open goes out at the control gateway's login when the client is not connected yet, and the
    // app never sees its answers.  Under preload, the open's end sends a snapshot of /sys/schema.
    // Call it once, after BeginConnect.  A checkpointing client is refused, because its input
    // goes to the checkpoint layer as it arrives and cannot be parked.
    void SchemaInit(x2::Schemaload load);

    // Return whether REQUEST_ID is a request of the schema loader's: the open of /sys/schema,
    // its snapshot, or a key query, out or expired (KEY_QUERY_BASE).  The range of a metric's
    // ids lies below it, so no metric's answer reads as a key query's.
    bool SchemaReqQ(x2::RequestId request_id);

    // /sys/schema answered the loader's open with MSG, on its first login or after a lost
    // connection: the queries waiting for it go out.
    void SchemaOpenAnswer(x2::GUOpenStreamResponseMsg &msg);

    // The loader's open of /sys/schema ended.  Under preload, the first end sends the snapshot,
    // whose records each settle a schema.  It is a warm-up: a record arriving before the
    // snapshot asks for its schema as it would without.
    void SchemaOpenEnd();

    // An error from the gateway MSG, answering a request of the loader's.  A refused open of
    // /sys/schema makes every id unknown from now on.  A failed key query makes its id unknown.
    // A failed snapshot costs only the warm-up.
    void SchemaError(x2::GUErrorMsg &msg);

    // Read record MSG for the schema loader.  A record of /sys/schema answers a key query or the
    // snapshot: each keyed SchemaMsg it holds settles its id, a tombstone settles its id unknown,
    // and the app does not see it.  Any other record is parked when its stream's park holds
    // messages already or when it names a schema still missing; otherwise the app reads it now.
    // DELIVER is the message the app is handed for MSG: MSG itself for a read, and for an answer
    // to a query the x2.GUQueryRecMsg that carries it, parked once for all the records it carries.
    void SchemaRecord(x2::Txnmsg &msg, ams::MsgHeader &deliver);

    // Queue the end-of-request MSG of the read the library carries on stream STREAM behind the
    // records parked for that stream, so the app does not end the read before it has them.
    void SchemaReadEnd(x2::StreamId stream, x2::GUEndRequestMsg &msg);

    // Queue the end-of-request MSG of a key or key range query behind the answer to that query
    // that the loader parked, and return whether it did.  The answer, an x2.GUQueryRecMsg, parks
    // while its layout is asked for, and the query's end arrives right behind it.  An app takes
    // the end as "the query is complete", so an end handed over at once would lose the parked
    // answer.  A query is not one of the reads the library carries, so SchemaReadEnd does not see
    // it; the answer names the query by request id, and that finds its park.
    bool SchemaQueryEnd(x2::GUEndRequestMsg &msg);

    // The key query REQUEST_ID of the loader ended.  An answer arrives ahead of its end, so a
    // schema it asked for that is still asked found nothing under its key, and it settles
    // unknown: ANSWERED for an end the gateway sent, not for a query that failed.  A gateway
    // may end a key query with no record, and without this the records parked behind the
    // schema would wait for good.  The end or error of an expired query finds no schema.
    void SchemaAskEnd(x2::RequestId request_id, bool answered);

    // The connection CONN was lost.  A key query out on it is answered nowhere, so each such
    // query goes back on zd_schema_ask and is sent again: at once when /sys/schema is still open
    // on a connection, or by the answer to its re-open.  A query out on another connection stays
    // out under its request id, because its answer and end still arrive there, and the row lets
    // SchemaAskEnd find the schema (ind_schema_req); the range of the request id alone keeps
    // the answer from the app (SchemaReqQ).
    void SchemaConnLost(algo::strptr conn);

    // A key query of the loader's found nothing: MSG is a keyed message with no payload, a
    // tombstone naming the key.  When the key is an id the loader is asking for, the id is
    // unknown.
    void SchemaKeyMiss(x2::KeyedMsg &msg);

    // The head of a snapshot answer MSG.  The loader's snapshot of /sys/schema is its own, and
    // the app does not see it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_Indexrec(x2::Indexrec &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.Indexrec

    // One record of a query answer MSG, stamped with the request it answers.  An answer to a
    // query of the schema loader's is the loader's: its record settles the schemas it names, and
    // the app does not see it.  A record answering the app's query advances no read, because a
    // query names no position, and it is checked for a schema still missing like any record, so
    // the app is handed MSG now or once the schema is learned.
    // void In_GUQueryRecMsg(x2::GUQueryRecMsg &msg); // dmmeta.dispatch_msg:lib_x2cli.In/x2.GUQueryRecMsg

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/wait.cpp
    //

    // Put WAIT on the due heap, so the next WaitDecide decides it.  The cost is
    // logarithmic in the due waits.
    void WaitDue(lib_x2cli::FWait &wait);

    // The subject READ changed: mark each wait on it due.  The cost is one step per
    // wait on READ.
    void WaitDueRead(lib_x2cli::FRead &read);

    // The subject WRITE changed: mark each wait on it due.  The cost is one step per
    // wait on WRITE.
    void WaitDueWrite(lib_x2cli::FWrite &write);

    // The command CMD ended or lost its connection: mark its wait due.
    void WaitDueCmd(lib_x2cli::FCmd &cmd);

    // The process changed (a login, a close, the checkpoint run): mark each wait on it
    // due.  The cost is one step per process wait.
    void WaitDueProc();

    // Something every wait reads changed (the connection ended, readbuf filled): mark
    // every wait due.  It runs once per such event, and the cost is one step per wait.
    void WaitDueAll();

    // Out-buffer room came: mark each room wait that waited for it due.  The caller
    // calls it only when the out-buffers hold less than the high-water mark, so each
    // wait it marks goes on, unless its writer published or failed since.
    void WaitDueRoom();

    // Make a wait for KIND that ends at DEADLINE (no deadline when zero), for the
    // caller the client names TOKEN, and return it.
    lib_x2cli::FWait &WaitMake(lib_x2cli::WaitKind kind, algo::SchedTime deadline, u64 token);

    // Make a wait for KIND, room or flush, on WRITE, as WaitMake makes one; a flush
    // waits for the sync after every publish made so far (FlushStart).
    lib_x2cli::FWait &WaitMakeWrite(lib_x2cli::WaitKind kind, algo::SchedTime deadline, u64 token, lib_x2cli::FWrite &write);

    // Make a wait for KIND, batch or open, on READ, as WaitMake makes one.
    lib_x2cli::FWait &WaitMakeRead(lib_x2cli::WaitKind kind, algo::SchedTime deadline, u64 token, lib_x2cli::FRead &read);

    // Make a wait for the cluster command LINE, as WaitMake makes one.  The command
    // goes out now when the main connection is logged in, else it waits on
    // zd_wait_cmdheld for the login (CmdStartHeld).
    lib_x2cli::FWait &WaitMakeCmd(algo::SchedTime deadline, u64 token, algo::strptr line);

    // Decide the due waits after a pass of the main loop, in two rounds.  The first
    // settles what the pass decided, and the batches it hands out leave the reads; the
    // second refuses a batch wait that would wait behind a full readbuf, so the
    // refusal reads the bytes left untaken once every caller took its batch, whatever
    // the order of the waits.  A wait whose deadline has come is late, never refused,
    // so a program polls several reads with a timeout of 0.  The end of a checkpoint
    // stop, which a clock decides, is read once here (FDb.ckpt_stopped), so the
    // decision and its check see one instant, and its edge marks the process waits.
    // The due waits leave the heap in the order they were made.  The cost is
    // logarithmic per due wait.
    void WaitDecide();

    // -------------------------------------------------------------------
    // cpp/lib_x2cli/write.cpp
    //

    // Send a sync on WRITE's stream: the gateway answers once every publish this
    // connection made on the stream has reached its txn, with the stream's eof.  The
    // sync goes out on the connection that carries the stream; while there is none,
    // the re-open answer sends it again (WriteOpenAnswer).
    void WriteSync(lib_x2cli::FWrite &write);

    // Fail WRITE with TEXT: its open was refused, a publish was rejected, or the
    // gateway closed the stream.  Every later publish raises TEXT, and what the writer
    // holds stays unsent: it leaves the drain lists.  A writer its client dropped
    // (release_drained) goes to zd_write_drop, whose step releases it, since the
    // caller still reads WRITE.
    void WriteFail(lib_x2cli::FWrite &write, algo::strptr text);

    // An answer MSG to the open of WRITE.  The first names the stream, its write
    // handle and the position the first publish takes.  A later one is the library
    // opening the stream again, with a new handle, and publishing goes on there.  An
    // append writer numbers its own records, so an answer whose eof stands below the
    // next position means records it published into the outage reached no
    // sequencer: the stream would read as whole and hold a hole, so the writer fails.
    // A sync that was out is sent again, since its answer went with the old session.
    void WriteOpenAnswer(lib_x2cli::FWrite &write, x2::GUOpenStreamResponseMsg &msg);

    // The open of WRITE ended, with RETCODE and TEXT when the gateway refused it.  An
    // open that answered with no stream fails the writer.
    void WriteOpenEnd(lib_x2cli::FWrite &write, i32 retcode, algo::strptr text);

    // The connection CONN dropped.  An acked publish that went out on it gets no
    // answer now, so every acked writer whose stream rides CONN moves the answers it
    // still waits for to nlost.  A writer whose stream rides another connection
    // keeps them, since that connection still answers.  The library reports the
    // drop of the control and pinned connections alone, so a writer on a placement
    // connection that drops keeps its pending answers, and the app judges them by
    // a deadline of its own, as pyx2bench does.
    void WriteDisconnect(lib_x2cli::FConn &conn);

    // Release WRITE: end its open, which closes the stream on the gateway, and delete
    // it.  A wait on WRITE loses its writer and fails, except a flush wait whose sync
    // the gateway answered (FWait.flushed).  Records already in an out-buffer still go
    // out; publishes the writer holds are dropped (WriteDrop keeps them).
    void WriteRelease(lib_x2cli::FWrite &write);

    // Open PATH for publishing and return its writer.  MODE is lane, where many
    // writers publish and the partition appender merges them, or append, where this
    // writer numbers its records and the gateway drops a repeat, so a producer that
    // publishes a record twice stores it once.  ACK sends each publish as a UGPubMsg,
    // which the gateway answers with a GUAckMsg once the appender has placed it, and
    // the writer counts the answers (nack, npending, nlost).  An acked publish carries
    // no position, so ACK takes the lane mode alone.  The open goes out at once; the
    // first publish waits for its answer.  Throw with the reason when MODE is wrong.
    lib_x2cli::FWrite &WriteOpen(algo::strptr path, algo::strptr mode, bool ack);

    // Return the connection that carries WRITE's stream while the stream is open on a
    // logged-in session, else NULL: the open has not answered, the session is gone,
    // or the writer failed.
    lib_x2cli::FConn *WriteConn(lib_x2cli::FWrite &write);

    // Return the bytes a publish of MSG on WRITE puts in the out-buffer, the measure
    // the gateway's pubcredit counts.
    i64 PublishBytes(lib_x2cli::FWrite &write, ams::MsgHeader &msg);

    // Format MSG into the out-buffer of CONN as WRITE's next record: a Seqmsg at the
    // writer's next position, or on an acked writer a UGPubMsg, which owes an answer
    // (npending).  The caller has checked the pubcredit (lib_x2cli::PubRoomQ); the
    // main loop sends the buffer.
    void PublishOut(lib_x2cli::FWrite &write, lib_x2cli::FConn &conn, ams::MsgHeader &msg);

    // Format BYTES in BUF as a raw message, which a reader gets back as the record's
    // data, and return the message, or NULL when it is too large for one frame.
    ams::MsgHeader *FmtRaw(algo::ByteAry &buf, algo::strptr bytes);

    // Format TEXT, one JSON value, in BUF as an x2 JSON message, whose members a
    // reader reads by path, and return the message, or NULL when it is too large for
    // one frame.
    ams::MsgHeader *FmtJson(algo::ByteAry &buf, algo::strptr text);

    // Format VALUE under KEY in BUF as an x2 keyed record, as x2write -payload:keyval
    // writes it, and return the record, or NULL when it is too large for one frame.
    // The record sets the key whether or not it exists.  A keyed index over the
    // stream serves the record by its key.
    ams::MsgHeader *FmtKeyed(algo::ByteAry &buf, algo::strptr key, algo::strptr value);

    // Format in BUF the x2 keyed record that deletes KEY, a tombstone that a keyed
    // index over the stream reads as the key's removal, and return it, or NULL when
    // it is too large for one frame.
    ams::MsgHeader *FmtKeyedDel(algo::ByteAry &buf, algo::strptr key);

    // Return true when BYTES are one whole framed x2 message: a header whose length
    // is the size of BYTES.  A publish then copies the message once, into the
    // out-buffer.
    bool MsgFrameQ(algo::strptr bytes);

    // Return the bytes the out-buffers, and a writer's held publishes, may hold before
    // a publish waits: a caller that waits in the loop waits above it, and a caller
    // that never waits is told to wait for room.  It is FDb.high_water, 1 MB unless the
    // client raised it before it connected.
    i64 GetHighWater();

    // Return true while WRITE holds publishes or owes a flush its sync.
    bool WriteOwesQ(lib_x2cli::FWrite &write);

    // Return true while any writer holds publishes or owes a flush: a client whose
    // caller never waits keeps its process alive until they went out.
    bool WriteBusyQ();

    // The client dropped WRITE: release it now when it owes nothing, else once the
    // drain step has sent what it holds and its flush's sync (release_drained).  A
    // failed writer, or one whose connection ended, releases now.  Inside a checkpoint
    // callback, which runs inside a step, the drop waits until the callback returned
    // (zd_write_drop).
    void WriteDrop(lib_x2cli::FWrite &write);

    // Return the bytes WRITE holds that have not gone out yet.
    i64 HeldBytes(lib_x2cli::FWrite &write);

    // Hold MSG as WRITE's next publish, for a client whose caller never waits: the
    // drain step sends it once the stream is open, the pubcredit admits it and the
    // out-buffers have room.  Each held publish is padded to 8 bytes, so the next
    // header is aligned.
    void PublishHold(lib_x2cli::FWrite &write, ams::MsgHeader &msg);

    // Ask WRITE's caller to be told once every publish made so far reached the
    // cluster: the drain step sends a sync after the held publishes, and the answer to
    // it ends the flush.  Return the sync the caller waits for (FWait.nsync).
    u64 FlushStart(lib_x2cli::FWrite &write);

    // Put WRITE back on the drain list, off the stall lists, once the event it waited
    // for came (its open answered, its sync answered, its grant rose, room came, a
    // login).  The cost is one step.
    void WriteWake(lib_x2cli::FWrite &write);

    // Take WRITE off zd_write_stalled and off the list of the event it waits for.
    void WriteUnstall(lib_x2cli::FWrite &write);

    // The gateways of stream OS changed (StreamOn, StreamOff): once OS is settled on
    // one connection again, wake its writer that stalled for lack of one.
    void WriteSettleWake(lib_x2cli::FOpenstream &os);

    // The grant PUBCREDIT rose, or its connection retires: wake each writer stalled on
    // it.  The cost is one step per such writer.
    void WriteWakeCredit(lib_x2cli::FPubcredit &pubcredit);

    // The out-buffers drained: when they hold less than the high-water mark, wake each
    // writer and mark each room wait that waits for room, all of which go on.
    void WriteWakeRoom();

    // A connection logged in: wake each writer whose stream had no connection.  It runs
    // once per login, and the cost is one step per such writer.
    void WriteWakeNoconn();

    // Inline step, which runs in each pass of the main loop while zd_write_held is not
    // empty; PublishHold, FlushStart and WriteWake arm it.  Each run takes one
    // writer and costs one PublishOut per publish it sends.
    // Send what the first writer on the drain list holds, its oldest publish first,
    // while the stream is open, the pubcredit admits the next publish and the
    // out-buffers hold less than the high-water mark; a publish the pubcredit stops
    // calls PubStall, so the grant wakes the writer.  Then compact held, and send the
    // sync a flush waits for once nothing is held and no earlier sync is unanswered,
    // since a sync's answer names no request.  The writer then leaves the list; one
    // that still holds work stalls on the list of the event it waits for (WriteStall),
    // and that event alone puts it back (WriteWake).  The waits on the writer are then
    // due.  A writer its client dropped is released once it owes nothing (WriteDrop).
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_write_held_Step(); // dmmeta.fstep:lib_x2cli.FDb.zd_write_held

    // Inline step, which runs in each pass while zd_write_drop is not empty; WriteDrop
    // arms it inside a checkpoint callback, and WriteFail for a dropped writer.  Drop
    // the first writer on the list as WriteDrop does outside a callback.
    // void zd_write_drop_Step(); // dmmeta.fstep:lib_x2cli.FDb.zd_write_drop

    // -------------------------------------------------------------------
    // include/lib_x2cli.inl.h
    //

    // True while the app has stopped taking input.  A client between connections
    // answers false: the hold is a property of the conn that carries it, and a
    // freshly made conn starts idle until the app states what it wants.
    inline bool ReadHeldQ();

    // True while the library holds an open request the app made (OpenStream).  The
    // library sends such a request again after a lost connection, so an app that
    // opens from its auth hook opens only while this is false.  The schema loader's
    // open of /sys/schema is the library's own and does not count.
    inline bool OpenHeldQ();

    // True while the app holds a metric subscription (SubscribeMetric), which the
    // library sends to one gateway of each node of the set.
    inline bool MsubQ();

    // Return the stream HANDLE names.  A lane open answers with a write handle whose
    // lane axis is the issuing node, so two gateways answer one lane open with two
    // handles, and the stream's id is the handle with that lane taken off.  Every
    // other handle is the stream's id itself.
    inline x2::StreamId HandleStream(x2::StreamId handle);

    // True when stream OS is open on the gateway it is attached to and on no other.
    // Only then may the app publish on it: a close still draining on another
    // gateway would otherwise race the records sent here, and the cluster's count
    // would come up short of what the stream sent.
    inline bool StreamSettledQ(lib_x2cli::FOpenstream &os);

    // True while the app's sync of stream OS waits to go out: the app owes it, it
    // is out on no connection, and the client still holds the write role that it
    // waits for.  The app made the sync before any close it owes on OS, since Sync
    // refuses a sync while a close is owed, so that close goes out behind it
    // (StreamResend, CloseStream).
    inline bool SyncWaitQ(lib_x2cli::FOpenstream &os);

    // Return the grant CONN holds on the partition of STREAM_ID, or NULL when no
    // publish to that partition has gone out on CONN.
    inline lib_x2cli::FPubcredit *PubcreditFind(lib_x2cli::FConn &conn, x2::StreamId stream_id);

    // TRUE when a publish of NBYTE wire bytes to the partition of STREAM_ID fits
    // under the grant the gateway on CONN holds for it, or when the connection holds
    // no grant there.  A publish that does not fit would overdraw the grant, and the
    // gateway would then read nothing more from CONN, so the connection's other
    // partitions would wait too.  FALSE is the partition's congestion as this
    // connection sees it, and it lasts until the gateway hands earlier publishes on
    // to the partition's appender.  A publish made anyway is still sent.
    //
    // A publish larger than the grant's first limit also answers TRUE.  A window
    // holds the largest publish the gateway takes, so no limit would ever admit
    // such a publish, and a client waiting for one would wait forever.  Sent, it
    // is refused as too large, and the client hears why.
    inline bool PubRoomQ(lib_x2cli::FConn &conn, x2::StreamId stream_id, u64 nbyte);
}

#include "include/lib_x2cli.inl.h"
