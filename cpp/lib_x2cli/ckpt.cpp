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
// Source: cpp/lib_x2cli/ckpt.cpp
//
// The checkpoint sequence: how a client resumes from a checkpoint, reads its input and
// takes a new checkpoint.  The app-facing surface is CkptInit, CkptAddInput,
// CkptAddOutput, CkptBegin, CkptEmit, CkptPublishSnap, CkptSnapRoomQ, CkptSnapMore,
// CkptNow, CkptInputPause, an input's fetch_max and the four h_ckpt_* hooks.  All state
// is one lib_x2cli.FCkpt that CkptInit creates; a client that does not checkpoint holds
// a null pointer.
//
// The state stream is an output like any other: every record and its position follows
// from the input.  A snapshot is taken only at an input position, so twins write the
// same bytes at the same positions and the appender keeps one copy.  Every input must
// ride one partition, since inputs on several partitions arrive in an unrecorded order.
//
// The sequence runs in the phases of lib_x2cli.Ckptphase, each ending when the gateway
// answers the step it waits for:
// hold    -- (hot-warm member) waiting for the lease on the state stream
// resume  -- opened <cut>/, collecting the components the cut names
// resolve -- opening each input and the snapshot for read, to learn their ids
// snap    -- fetching the snapshot, delivering it up to its terminator
// write   -- taking the append opens that let this incarnation write
// sync    -- (shadow) learning the end of each input and of the output
// fold    -- delivering input, checkpointing when the app or an x2.SnapReqMsg asks
// Opens go out one at a time; c_pending and pending_req name the record an answer
// belongs to.  A cut
// entry with no checkpoint skips snap: Reason:No_checkpoint is the one refusal read as
// "start empty".

#include "include/algo.h"
#include "include/lib_x2cli.h"

// Allocate the next request id for a checkpoint protocol message: the checkpoint
// reader is the library's own, so its ids come from the library's counter, apart
// from the app's (NextLibRequestId).
static x2::RequestId CkptRequestId() {
    return lib_x2cli::NextLibRequestId();
}

// Send the message accumulated in the checkpoint sequence's scratch buffer to the
// gateway.
static void CkptSend() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::SendMsg(*lib_x2cli::_db.cur_conn, ary_Getary(ckpt.msgbuf));
}

// Ask the gateway to open SPEC in MODE.  A spec ending in '/' is a reference open:
// it asks for the streams that the named entry's address holds, at their positions.
// REPLICA is the append replica tag: distinct tags coexist, a reopen under the same
// tag preempts the prior holder.  A read open ignores it.
static void CkptSendOpen(algo::strptr spec, x2::Openmode mode, char replica, x2::RequestId request_id) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ary_RemoveAll(ckpt.msgbuf);
    lib_x2cli::UGOpenStreamMsg_FmtByteAry(ckpt.msgbuf, request_id, mode, replica, spec);
    CkptSend();
}

// Ask the gateway to open STREAM in MODE under replica tag REPLICA, and record that
// its answer is owed.  One open is in flight, so c_pending finds the record.
static void CkptSendStreamOpen(lib_x2cli::FCkptstream &stream, x2::Openmode mode, char replica) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ckpt.c_pending = &stream;
    ckpt.pending_req = CkptRequestId();
    CkptSendOpen(stream.name, mode, replica, ckpt.pending_req);
}

// Return the acklevel this reader fetches at: the one it asked for, or the
// cluster's promise when it asked for none.
static u8 CkptAcklevel() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    return ckpt.acklevel > 0 ? ckpt.acklevel : lib_x2cli::_db.cluster_acklevel;
}

// Return whether every output of this client lies on STREAM_ID's partition, so
// that derived records land where that partition's epoch ends judge them.  A
// client with no output returns false.
bool lib_x2cli::CkptOutPartQ(x2::StreamId stream_id) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    bool ret = lib_x2cli::zd_out_N(ckpt) > 0;
    ind_beg(lib_x2cli::c_ckpt_zd_out_curs, out, ckpt) {
        ret = ret && x2::LogOf(stream_id) == x2::LogOf(out.stream_id);
    }ind_end;
    return ret;
}

// Ask under REQUEST_ID for STREAM_ID's records from BEG up to END, END excluded;
// INT64_MAX reads on past the live edge.  Input on the partition every output
// shares is read at the reader's acklevel, everything else at the cluster's
// promise, because a record derived from speculative input and written to another
// partition survives a forced close that cancels the input.  The read goes out as
// every read does (SendFetch), on the direct lanes of a native-api client.
static void CkptSendFetch(x2::RequestId request_id, x2::StreamId stream_id, algo::SeqType beg, u64 end) {
    bool own = lib_x2cli::CkptOutPartQ(stream_id);
    x2::FetchFlags flags;
    x2::acklevel_Set(flags, own ? CkptAcklevel() : lib_x2cli::_db.cluster_acklevel);
    lib_x2cli::SendFetch(*lib_x2cli::_db.cur_conn, request_id, stream_id, beg.value, end, flags);
}

// The declaration standing on STREAM_ID, or NULL when this client declared none.
// The null id never matches: a declaration carries it until its open answers.
static lib_x2cli::FCkptstream *CkptFindId(x2::StreamId stream_id) {
    return x2::IdPresentQ(stream_id) ? lib_x2cli::ind_ckptstream_Find(stream_id) : NULL;
}

// Make STREAM_ID the id of checkpoint stream STREAM, the null id while it has none.  This
// is the one place a checkpoint stream's id changes, so FDb.ind_ckptstream finds each
// stream by id, and each stream with an id points at the row of its partition (p_log),
// which CkptClearBook empties.
void lib_x2cli::CkptStreamIdSet(lib_x2cli::FCkptstream &stream, x2::StreamId stream_id) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::ind_ckptstream_Remove(stream);
    lib_x2cli::c_member_RemoveAll(ckpt);
    stream.stream_id = stream_id;
    stream.p_log = NULL;
    if (x2::IdPresentQ(stream_id)) {
        (void)lib_x2cli::ind_ckptstream_InsertMaybe(stream);
        stream.p_log = lib_x2cli::ind_ckptlog_Find(x2::LogOf(stream_id));
    }
    if (x2::IdPresentQ(stream_id) && !stream.p_log) {
        lib_x2cli::FCkptlog &log = lib_x2cli::log_Alloc(ckpt);
        log.log = x2::LogOf(stream_id);
        vrfy_(lib_x2cli::ind_ckptlog_InsertMaybe(log));
        stream.p_log = &log;
    }
}

// The component of the cut standing on STREAM_ID, or NULL when the cut named no
// such stream.  The resolve phase asks it once an open has answered with an id.  A
// declaration and a component meet on the id, never on a path: an ordinary open echoes
// the path it was asked for, while a reference open resolves each component's id back to
// the stream's canonical name, so the client sees a name it never typed.  Comparing
// paths would read the input from its beginning over the restored state.
static lib_x2cli::Ckptcomp *CkptFindComp(x2::StreamId stream_id) {
    return x2::IdPresentQ(stream_id) ? lib_x2cli::ind_ckptcomp_Find(stream_id) : NULL;
}

// A declaration standing on a stream that another declaration already stands on, or
// NULL; the other one is CkptFindId's answer for the id.  A path becomes a stream only at the gateway, so the collision shows
// once every declaration holds an id, after the output's append open answers.
static lib_x2cli::FCkptstream *CkptFindDup() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream *ret = NULL;
    ind_beg(lib_x2cli::c_ckpt_stream_curs, stream, ckpt) {
        lib_x2cli::FCkptstream *first = CkptFindId(stream.stream_id);
        if (first && first != &stream) {
            ret = &stream;
            break;
        }
    }ind_end;
    return ret;
}

// True when this client runs as a shadow (-proc shadow:Y): it replays its input
// from the cut, writes what it would publish beside what its output already holds,
// and publishes nothing.
static bool ShadowQ() {
    return lib_x2cli::_db.procspec.shadow;
}

// Whether this client can publish a checkpoint now: it is folding, it is not a
// shadow, and it has a connection to write to.  The phase survives an outage
// (the reconnect resumes the same cut), so the connection needs its own test.
static bool CkptSendableQ() {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    return ckpt != NULL
        && ckpt->phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_fold)
        && !ckpt->failed
        && !ShadowQ()
        && lib_x2cli::_db.cur_conn != NULL;
}

// Append PAYLOAD to the file FILE as one line of ssim text.
static void ShadowWriteLine(algo_lib::FFildes &file, ams::MsgHeader &payload) {
    tempstr line;
    line << lib_ams::ToString(payload) << eol;
    algo::WriteFile(file.fd, (u8*)line.ch_elems, line.ch_n);
}

// Create the shadow's directory, temp/shadow/<procname>-<pid>, and open its two
// files there: old.ssim for the output as stored, new.ssim for the output this
// client emits.  Both sides go to disk as they arrive, so memory holds no
// unpaired records.
static void ShadowOpen() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ckpt.shadow_dir << "temp/shadow/" << lib_x2cli::_db.cmdline.procname << "-" << getpid();
    algo::CreateDirRecurse(ckpt.shadow_dir);
    ckpt.shadow_old.fd = algo::OpenWrite(algo::DirFileJoin(ckpt.shadow_dir, "old.ssim"), algo_FileFlags__throw);
    ckpt.shadow_new.fd = algo::OpenWrite(algo::DirFileJoin(ckpt.shadow_dir, "new.ssim"), algo_FileFlags__throw);
}

// Diff the old output against the new one, print where both files are, and leave.
// The diff aligns the two, so a dropped record shows as a deletion and an added one
// as an insertion.  It runs once, as the client leaves.
static void ShadowFinish() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    tempstr old_path = algo::DirFileJoin(ckpt.shadow_dir, "old.ssim");
    tempstr new_path = algo::DirFileJoin(ckpt.shadow_dir, "new.ssim");
    tempstr cmd;
    cmd << "git diff --no-index --word-diff --color=auto -- " << algo::strptr_ToBash(old_path) << " " << algo::strptr_ToBash(new_path);
    (void)lib_x2cli::ChildRun(cmd);
    prlog(lib_x2cli::_db.cmdline.procname<<".shadow_report"
          <<Keyval("old", old_path)
          <<Keyval("new", new_path)
          <<Keyval("n_old", lib_x2cli::_db.trace.n_shadow_old)
          <<Keyval("n_new", lib_x2cli::_db.trace.n_shadow_new));
    ckpt.stop_time = algo::CurrUnTime();
    algo_lib::ReqExitMainLoop();
}

// Put input IN on FCkpt.zd_in_short while the sync has answered for it and it is read
// short of the end the answer named.  Every change to an input's resume or shadow_end
// calls this.
static void CkptShortSync(lib_x2cli::FCkptstream &in) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    bool shorted = lib_x2cli::ckpt_zd_in_InLlistQ(in) && in.shadow_synced && in.resume.value < in.shadow_end;
    if (shorted) {
        lib_x2cli::zd_in_short_Insert(ckpt, in);
    } else {
        lib_x2cli::zd_in_short_Remove(ckpt, in);
    }
}

// Finish the shadow once every input has been read to the end its appender answered
// a sync with (FCkpt.zd_in_short), and the stored output has arrived up to its own.  A shadow that has
// begun leaving is not finished twice.
static void ShadowFinishMaybe() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    bool done = ckpt.stop_time == algo::UnTime() && ckpt.shadow_stored >= lib_x2cli::zd_out_First(ckpt)->shadow_end
        && lib_x2cli::zd_in_short_EmptyQ(ckpt);
    if (done) {
        ShadowFinish();
    }
}

// Write PAYLOAD, the stored record at output position SEQ, to the old file.
static void ShadowStore(u64 seq, ams::MsgHeader &payload) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ShadowWriteLine(ckpt.shadow_old, payload);
    lib_x2cli::_db.trace.n_shadow_old++;
    ckpt.shadow_stored = seq + 1;
}

// Write PAYLOAD, which this client would have published, to the new file.
static void ShadowEmit(ams::MsgHeader &payload) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ShadowWriteLine(ckpt.shadow_new, payload);
    lib_x2cli::_db.trace.n_shadow_new++;
}

// True while this client folds a checkpoint sequence and some connection's out-buffer
// holds its high water (FDb.zd_conn_full).
bool lib_x2cli::CkptOutFullQ() {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    return ckpt && ckpt->phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_fold)
        && !lib_x2cli::zd_conn_full_EmptyQ();
}

// Hold the client's input (FCkpt.out_held, ReadHoldApply) while CkptOutFullQ holds, and
// end the hold once the out-buffers drain, so a reader whose records publish more than its
// gateway takes waits instead of growing the out-buffer.  n_ckpt_hold counts the holds.
static void CkptOutHoldSync() {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    bool full = lib_x2cli::CkptOutFullQ();
    if (ckpt && full != ckpt->out_held) {
        ckpt->out_held = full;
        lib_x2cli::_db.trace.n_ckpt_hold += full ? 1 : 0;
        lib_x2cli::ReadHoldApply();
    }
}

// Ask for the next range of the input IN, unless a range is in flight, the app
// pauses the input, or nothing is left to read.  The range starts where the last
// one ended.  An input with no fetch_max asks once for everything from its resume
// position; a shadow's input asks up to the end its appender answered.  An input
// with fetch_max asks for FETCH_MAX positions at a time and asks again at the end
// of the range, so a fast input does not pile up in memory.  A pause lets the range
// in flight arrive and asks for no further one.  n_ckpt_fetch counts ranges asked
// for; n_ckpt_defer counts ranges a pause kept back.
static void CkptInputFetchMaybe(lib_x2cli::FCkptstream &in) {
    u64 last = ShadowQ() ? in.shadow_end : u64(INT64_MAX);
    u64 end = in.fetch_max > 0 && in.fetch_end + in.fetch_max < last ? in.fetch_end + in.fetch_max : last;
    bool due = !in.fetch_open && in.fetch_end < end;
    if (due && in.pause && !in.defer) {
        lib_x2cli::_db.trace.n_ckpt_defer++;
    }
    in.defer = due && in.pause;
    if (due && !in.pause) {
        lib_x2cli::_db.trace.n_ckpt_fetch++;
        lib_x2cli::ind_ckptstream_fetch_Remove(in);
        in.fetch_req = CkptRequestId();
        vrfy_(lib_x2cli::ind_ckptstream_fetch_InsertMaybe(in));
        in.fetch_open = true;
        CkptSendFetch(in.fetch_req, in.stream_id, algo::SeqType(in.fetch_end), end);
        in.fetch_end = end;
    }
}

// Begin folding input, from the position the checkpoint named for each input or
// from the beginning when there was no checkpoint.  A shadow reads each input up to
// the end its appender answered a sync with, and fetches its stored output from the
// checkpoint's position up to the output's end.
static void CkptBeginFold() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ckpt.phase = lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_fold);
    bool shadow = ShadowQ();
    ind_beg(lib_x2cli::c_ckpt_zd_in_curs, in, ckpt) {
        prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_resume"
              <<Keyval("stream", in.name)
              <<Keyval("seq", in.resume));
        in.fetch_end = in.resume.value;
        CkptInputFetchMaybe(in);
    }ind_end;
    if (shadow) {
        lib_x2cli::FCkptstream &out = *lib_x2cli::zd_out_First(ckpt);
        ShadowOpen();
        ckpt.shadow_stored = out.next_id.seq.value;
        if (ckpt.shadow_stored < out.shadow_end) {
            CkptSendFetch(CkptRequestId(), out.next_id.stream_id, out.next_id.seq, out.shadow_end);
        }
        ShadowFinishMaybe();
    }
}

// Ask the appender of STREAM for the eof it holds.  The answer arrives as a sync
// answer (CkptSync), keyed by the stream id alone.
static void CkptSendSync(lib_x2cli::FCkptstream &stream) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ary_RemoveAll(ckpt.msgbuf);
    lib_x2cli::UGSyncMsg_FmtByteAry(ckpt.msgbuf, stream.stream_id);
    CkptSend();
}

// Enter the sync phase: a shadow syncs every input and the output to learn where
// each ends before it replays.  An open answers with the eof the gateway sees,
// which is zero for a stream the gateway holds no session on, so only the
// appender's sync answer gives the true eof.
static void CkptBeginSync() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ckpt.phase = lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_sync);
    ind_beg(lib_x2cli::c_ckpt_zd_in_curs, in, ckpt) {
        lib_x2cli::zd_unsynced_Insert(ckpt, in);
        CkptSendSync(in);
    }ind_end;
    lib_x2cli::FCkptstream &out = *lib_x2cli::zd_out_First(ckpt);
    lib_x2cli::zd_unsynced_Insert(ckpt, out);
    CkptSendSync(out);
}

// True when this client is a hot-warm member: one of two twins of a cut position
// that hold the position's state stream in turn, by a lease.
static bool CkptHotwarmQ() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    return ckpt.member && lib_x2cli::_db.procspec.ha == "hotwarm";
}

// True when CKPT's client is the one writer of its state stream: it opens the
// stream held (state_held), or it is a hot-warm member holding the lease.  A held
// stream's write cursor starts at the stream's end, so its records need not follow
// from the input.
static bool CkptHeldQ(lib_x2cli::FCkpt &ckpt) {
    return ckpt.state_held || CkptHotwarmQ();
}

// End the client over a checkpoint it must not take or restore.  Log TEXT as an
// error and mark the sequence failed (CkptFail), so no cut names what the client
// wrote since its last seal.  Then ask the loop to exit with code 1; the supervisor
// restarts the client from the last cut.
static void CkptRefuse(algo::strptr text) {
    prerr(lib_x2cli::_db.cmdline.procname<<"."<<text);
    lib_x2cli::CkptFail();
    algo_lib::_db.exit_code = 1;
    algo_lib::ReqExitMainLoop();
}

// Issue the next append open the write phase owes -- each output in declaration
// order, then the state stream -- or begin folding when it owes none.  Inputs are
// already open from the resolve phase.  A shadow opens its output for read and
// leaves the state stream alone.
// Outputs go out under the sequence's replica tag, so twins co-append.  The state
// stream does too, unless the app made it its own (state_held): then it goes out
// held under tag A, and a twin's open under the same tag is refused.
// The duplicate check runs at the end of this phase, the first moment every
// declaration holds an id.  Nothing is fetched or published yet, so a client that
// exits on it leaves the streams as it found them.
static void CkptOpenNext() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    // outputs open one at a time in declaration order, so the next one to open follows
    // the output just answered (c_pending): the phase walks the outputs once
    lib_x2cli::FCkptstream *pending = ckpt.c_pending;
    bool after = pending && lib_x2cli::ckpt_zd_out_InLlistQ(*pending);
    lib_x2cli::FCkptstream *out = after ? lib_x2cli::ckpt_zd_out_Next(*pending) : lib_x2cli::zd_out_First(ckpt);
    while (out && x2::IdPresentQ(out->next_id.stream_id)) {
        out = lib_x2cli::ckpt_zd_out_Next(*out);
    }
    lib_x2cli::FCkptstream *state = ckpt.c_snap;
    bool want_out = out != NULL;
    bool want_state = !ShadowQ() && state && !x2::IdPresentQ(state->next_id.stream_id);
    lib_x2cli::FCkptstream *next = want_out ? out : want_state ? state : NULL;
    lib_x2cli::FCkptstream *dup = next ? NULL : CkptFindDup();
    lib_x2cli::FCkptstream *orig = dup ? CkptFindId(dup->stream_id) : NULL;
    // A hot-warm member writes only while it holds the state stream's lease, so its
    // outputs are held too.
    bool held = (next == state && ckpt.state_held) || (next && CkptHotwarmQ());
    x2_OpenmodeEnum mode = ShadowQ() ? x2_Openmode_read : held ? x2_Openmode_held : x2_Openmode_append;
    if (next) {
        CkptSendStreamOpen(*next, x2::Openmode(mode), held ? 'A' : ckpt.replica);
    } else if (dup) {
        prerr(lib_x2cli::_db.cmdline.procname<<".ckpt_dup_stream"
              <<Keyval("stream", dup->name)
              <<Keyval("same_as", orig->name)
              <<Keyval("stream_id", dup->stream_id));
        algo_lib::ReqExitMainLoop();
    } else if (ShadowQ()) {
        CkptBeginSync();
    } else {
        CkptBeginFold();
    }
}

// Enter the write phase, where this incarnation takes the opens that let it
// write.
static void CkptOpenForWrite() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ckpt.phase = lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_write);
    CkptOpenNext();
}

// Enter the snap phase, and fetch the snapshot from STREAM_ID at SEQ with no
// end.  CkptRecord ends the fetch at the run's x2.SnapEndMsg.
static void CkptBeginSnap(x2::StreamId stream_id, algo::SeqType seq) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ckpt.phase = lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_snap);
    ckpt.snap_from = stream_id;
    ckpt.snap_req = CkptRequestId();
    CkptSendFetch(ckpt.snap_req, stream_id, seq, u64(INT64_MAX));
}

// True when every input this client declares rides one partition, whose appender
// records the order of the inputs' records, so every copy and replay reads them in
// that order.  A client with no input passes.
static bool CkptOnePartQ() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream *first = lib_x2cli::zd_in_First(ckpt);
    bool ret = true;
    ind_beg(lib_x2cli::c_ckpt_zd_in_curs, in, ckpt) {
        ret = ret && x2::LogOf(in.stream_id) == x2::LogOf(first->stream_id);
    }ind_end;
    return ret;
}

// Leave the resolve phase: fetch the snapshot when the cut named one, otherwise
// take the append opens.  A component no declaration stands on is logged and passed
// over, unless it is the snapshot.
// Twins share one cut entry, so the cut may name the other twin's state stream where
// the client's own would stand.  The one undeclared component is then the snapshot,
// and the client restores from it while it writes its own.  A cut that names several
// undeclared streams and not the client's state stream holds no snapshot the client
// can call its own; the client refuses it and exits, because inputs resumed over an
// empty state produce wrong numbers.  A member of a shared cut passes over every
// component that is not its own.
// A client whose inputs ride several partitions is refused here too (CkptOnePartQ).
// FCkptstream.incut says whether a stream's id came from the cut, which for the state
// stream decides whether the resume has a snapshot to fetch.  It is a field and no test
// on the id, because every declaration carries an id by then.  An input a cut did not
// name resumes at zero, where it would have started anyway.
static void CkptEndResolve() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream *state = ckpt.c_snap;
    lib_x2cli::Ckptcomp *other = NULL;
    i32 n_other = 0;
    ind_beg(lib_x2cli::c_ckpt_comp_curs, comp, ckpt) {
        if (!CkptFindId(comp.stream_id)) {
            other = &comp;
            n_other++;
        }
    }ind_end;
    // A shared cut names the other members' inputs and state streams, none of them this
    // member's snapshot: it restores from its own state stream or starts empty.
    bool split = !CkptOnePartQ();
    bool own = state && state->incut;
    bool from_other = state && !own && n_other == 1 && !ckpt.member;
    bool none = state && !own && n_other > 1 && !ckpt.member;
    ind_beg(lib_x2cli::c_ckpt_comp_curs, comp, ckpt) {
        if (!CkptFindId(comp.stream_id) && !(from_other && &comp == other)) {
            prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_skip"
                  <<Keyval("stream_id", comp.stream_id)
                  <<Keyval("seq", comp.seq));
        }
    }ind_end;
    if (split) {
        prerr(lib_x2cli::_db.cmdline.procname<<".ckpt_input_part"
              <<Keyval("cut", ckpt.cut)
              <<Keyval("comment", "every input of a checkpointing reader rides one partition; create the inputs with -parent naming one partition"));
    } else if (own) {
        CkptBeginSnap(state->stream_id, state->resume);
    } else if (from_other) {
        prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_state_other"
              <<Keyval("stream_id", other->stream_id)
              <<Keyval("seq", other->seq)
              <<Keyval("state", state->name));
        CkptBeginSnap(other->stream_id, other->seq);
    } else if (none) {
        prerr(lib_x2cli::_db.cmdline.procname<<".ckpt_no_state"
              <<Keyval("cut", ckpt.cut)
              <<Keyval("state", state->name)
              <<Keyval("n_undeclared", n_other)
              <<Keyval("comment", "the cut names several streams this client does not declare, and not its state stream"));
    } else {
        CkptOpenForWrite();
    }
    if (split || none) {
        algo_lib::_db.exit_code = 1;
        algo_lib::ReqExitMainLoop();
    }
}

// Issue the next read open the resolve phase owes -- the inputs, then the state
// stream, each under the name the app declared -- or move on when it owes none.
// Read opens preempt no appender and seed no write cursor.
static void CkptResolveNext() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream *unopened = NULL;
    ind_beg(lib_x2cli::c_ckpt_zd_in_curs, in, ckpt) {
        if (!unopened && !x2::IdPresentQ(in.stream_id)) {
            unopened = &in;
        }
    }ind_end;
    lib_x2cli::FCkptstream *state = ckpt.c_snap;
    bool want_state = state && !x2::IdPresentQ(state->stream_id);
    lib_x2cli::FCkptstream *next = unopened ? unopened : want_state ? state : NULL;
    if (next) {
        CkptSendStreamOpen(*next, x2::Openmode(x2_Openmode_read), ckpt.replica);
    } else {
        CkptEndResolve();
    }
}

// Enter the resolve phase, whether the cut arrived or was refused.  A cold start
// reaches it with no components, so every declaration gets an id and no position.
// The reference open goes out before any open of the client's own, and the order is not
// free to change: the gateway records which container an open came through only when it
// creates the open-stream row, and a cut's listing finds the member reading each
// component by that container.  A cold start's reference open is refused and creates no
// row, so a first incarnation's cut reports no reader where every later one's does.
static void CkptBeginResolve() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ckpt.phase = lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_resolve);
    CkptResolveNext();
}

// The lowest position this checkpoint still needs on the partition carrying STREAM:
// where STREAM's own open said it starts, lowered to any input on the same
// partition that needs something older.  An input that has read nothing counts at
// its open's start position, so retention keeps the records it is about to read.
static algo::SeqType CkptPartFloor(lib_x2cli::FCkptstream &stream) {
    algo::SeqType ret = stream.part_resume;
    if (stream.p_log && stream.p_log->part_floor.value < ret.value) {
        ret = stream.p_log->part_floor;
    }
    return ret;
}

// Set the part_floor of each partition to the lowest part_resume of the inputs on it,
// for CkptPartFloor.  Cost: O(inputs + partitions), once per cut.
static void CkptPartFloorSet() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ind_beg(lib_x2cli::c_ckpt_log_curs, log, ckpt) {
        log.part_floor = algo::SeqType(~u64(0));
    }ind_end;
    ind_beg(lib_x2cli::c_ckpt_zd_in_curs, in, ckpt) {
        if (in.p_log && in.part_resume.value < in.p_log->part_floor.value) {
            in.p_log->part_floor = in.part_resume;
        }
    }ind_end;
}

// Fill FCkpt.c_member, unless it is filled, with the members of a cut: every input and the
// state stream that holds an id, sorted by id.  CkptStreamIdSet empties it, since the ids
// decide both who is a member and the order.  Cost: O(N log N) after an id changes, else O(1).
static void CkptMemberSort() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    if (lib_x2cli::c_member_EmptyQ(ckpt)) {
        ind_beg(lib_x2cli::c_ckpt_stream_curs, stream, ckpt) {
            bool member = &stream == ckpt.c_snap || lib_x2cli::ckpt_zd_in_InLlistQ(stream);
            if (member && x2::IdPresentQ(stream.stream_id)) {
                lib_x2cli::c_member_Insert(ckpt, stream);
            }
        }ind_end;
        lib_x2cli::c_member_QuickSort(ckpt);
    }
}

// Emit this checkpoint's cut into COMP: one component per input at the position
// consumption resumes, and the state stream at the snapshot just written.
// Components go out sorted by stream id, so two clients that commit to the same
// positions produce the same bytes; the office compares component lists elementwise.
// Every input and the state stream is a member and carries an id, which for an input
// may be a whole partition with no stream axis.  An input's component states both
// axes, because a hold left at zero on the partition axis stops retention.
// The state stream's component leaves the partition axis unset.  Its records get
// partition positions at sequencing, which no publish answer carries back, and a
// guess would differ between twins.  The committer fills the axis in, as it does for a
// component that knows only the stream axis, such as a Kafka group's offset
// (x2cmt::FloorPropose).  Unset (SeqNone) differs from zero: zero reads as a real floor
// at the partition's start and pins the whole log.  The test that every input and the
// state stream is a member must never narrow to "the id names a stream".
static void CkptBuildComp(algo::ByteAry &comp) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    CkptMemberSort();
    CkptPartFloorSet();
    ind_beg(lib_x2cli::c_ckpt_c_member_curs, next, ckpt) {
        bool state = &next == ckpt.c_snap;
        algo::SeqType seq = state ? ckpt.snap_beg : next.resume;
        algo::SeqType part_seq = state ? x2::SeqNone() : CkptPartFloor(next);
        x2::Cutcomp row(next.stream_id, seq, part_seq);
        ary_Addary(comp, algo::BytesOf(row));
    }ind_end;
}

// Point the cut entry's reference at the cut SEAL holds: frame its components into
// an x2.UGCutMsg and send it for the gateway to authorize and the office to record.
// This is the floor, which advances what retention may free; it is sent when a
// reference holds more than its budget, not on every commit.
static void CkptSendCut(lib_x2cli::Ckptseal &seal) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    algo::aryptr<x2::Cutcomp> rows((x2::Cutcomp*)seal.comp.ary_elems, i32(seal.comp.ary_n / sizeof(x2::Cutcomp)));
    ary_RemoveAll(ckpt.msgbuf);
    x2::RequestId request_id = CkptRequestId();
    cut_req_Alloc(ckpt) = request_id;
    lib_x2cli::UGCutMsg_FmtByteAry(ckpt.msgbuf, request_id, ckpt.cut, algo::strptr(), rows);
    CkptSend();
}

// True when SEAL holds a cut that was taken and not yet sent: a held cut, or the
// cut of the open snapshot run (FCkpt.run).  Every cut names the state stream, so a
// taken cut is never empty.
static bool SealTakenQ(lib_x2cli::Ckptseal &seal) {
    return ary_N(seal.comp) > 0;
}

// Write this client's map: the cut's components COMP, as the value of an
// x2.KeyedMsg keyed "offset" on its own state stream, replaced in place on every
// take.  This is the position, not the floor: the frequent, cheap fact that a resume
// reads and an assembly of several members' maps is built from.  Retention carries
// the value forward as the state below it ages out.
// The map goes out right behind the snapshot's terminator, so a resume finds it one
// position past the terminator it restored.
static void CkptWriteMap(algo::ByteAry &comp) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream &state = *ckpt.c_snap;
    algo::ByteAry recbuf;
    x2::KeyedMsg *rec = x2::AllocKeyedRecord(ary_GetAllocAppend(recbuf), algo::UnTime(), x2::KeyedFlags(), x2::CutMapKey(), ToStrPtr(ary_Getary(comp)));
    lib_x2cli::PublishSeqmsg(*lib_x2cli::_db.cur_conn, ckpt.seqbuf, lib_x2cli::Postincr(state.next_id), &Castbase(*rec));
}

// Hold the cut of RUN, a snapshot run just closed, until the cluster has settled
// the snapshot up to the run's state_end.  A cut that names unsettled positions
// could survive a forced close that cancels the snapshot's tail, so the next
// incarnation would resume over a torn snapshot.  The cut waits until the eof watch
// on the state stream reports the snapshot held at the cluster's promise (CkptEof).
// Two slots hold waiting cuts: the oldest waits in seal_wait until it settles, and
// each later take replaces seal_next.  So a reader that takes faster than the
// cluster settles still gets a cut through once per settlement.
// A member of a shared cut holds no cut: the office assembles it from the maps.
static void CkptSealHold(lib_x2cli::Ckptseal &run) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::Ckptseal &seal = SealTakenQ(ckpt.seal_wait) ? ckpt.seal_next : ckpt.seal_wait;
    seal = run;
}

// Send the newest held cut whose snapshot the state stream holds settled, by the
// level the eof watch last reported (FCkpt.settle_level), and drop the held cuts it
// supersedes.  A cut above the level stays held for the next report.  Called on
// every report and right after every close of a run, because a snapshot that lands
// on records already there is a copy the appender drops, the eof never moves, and
// the watch sends no further report.
static void CkptSealSettle() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    algo::SeqType level = ckpt.settle_level;
    // seal_next is newer than seal_wait, so when it has settled so has the other
    bool next = SealTakenQ(ckpt.seal_next) && ckpt.seal_next.state_end.value <= level.value;
    bool wait = !next && SealTakenQ(ckpt.seal_wait) && ckpt.seal_wait.state_end.value <= level.value;
    if (next || wait) {
        CkptSendCut(next ? ckpt.seal_next : ckpt.seal_wait);
        ckpt.seal_wait = next ? lib_x2cli::Ckptseal() : ckpt.seal_next;
        ckpt.seal_next = lib_x2cli::Ckptseal();
    }
}

// True when REQUEST_ID names a seal this client sent and has not heard back on; the
// seal is then struck from the outstanding list.  A moved entry is answered with an
// end and a refused one with an error and then an end, so the first answer settles
// the seal and the end behind an error finds nothing.  A list holds the seals
// because a reader can send the next before the last is answered.
static bool CkptSealQ(lib_x2cli::FCkpt &ckpt, x2::RequestId request_id) {
    int found = -1;
    for (int i = 0; i < cut_req_N(ckpt); i++) {
        if (found < 0 && cut_req_qFind(ckpt, i) == request_id) {
            found = i;
        }
    }
    if (found >= 0) {
        cut_req_Remove(ckpt, u32(found));
    }
    return found >= 0;
}

// Close the open snapshot run: publish its x2.SnapEndMsg, which sets the run's
// state_end, write the map right behind it, then hold the take's cut until the run
// settles (CkptSealHold).  A member holds no cut.  The cut is the one built at the
// take, because the snapshot holds no input read after the take.
static void CkptSnapClose() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream &state = *ckpt.c_snap;
    x2::SnapEndMsg end;
    lib_x2cli::PublishSeqmsg(*lib_x2cli::_db.cur_conn, ckpt.seqbuf, lib_x2cli::Postincr(state.next_id), &Castbase(end));
    ckpt.run.state_end = state.next_id.seq;
    CkptWriteMap(ckpt.run.comp);
    if (!ckpt.member) {
        CkptSealHold(ckpt.run);
        CkptSealSettle();
    }
    ckpt.run = lib_x2cli::Ckptseal();
}

// Return whether the pubcredit of CONN on the state stream of CKPT admits a
// snapshot record whose payload is NBYTE bytes.  The publish counts the payload and
// its x2.Seqmsg (PubRoomQ).
static bool CkptSnapCreditQ(lib_x2cli::FCkpt &ckpt, lib_x2cli::FConn &conn, u64 nbyte) {
    return lib_x2cli::PubRoomQ(conn, ckpt.c_snap->next_id.stream_id, sizeof(x2::Seqmsg) + nbyte);
}

// Run one pass of the open snapshot run: call h_ckpt_snap once, and close the run
// when the hook did not call CkptSnapMore.  Every pass calls the hook, so on the
// take's pass the hook copies the state at the cut.
static void CkptSnapPass() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ckpt.snap_more = false;
    lib_x2cli::h_ckpt_snap_Call(*ckpt.c_snap);
    if (SealTakenQ(ckpt.run) && !ckpt.snap_more) {
        CkptSnapClose();
    }
}

// Take a checkpoint: open a snapshot run, build its cut, and run its first pass
// (CkptSnapPass).  The run closes in this pass unless the hook asks for more, which
// only a client holding its state stream may do (CkptSnapMore); a later pass of
// ckpt_sig_check then closes it.  A take while a run is open takes nothing and
// counts n_ckpt_busy.
// An x2.SnapBegMsg opens the run, the app's records follow, and an x2.SnapEndMsg
// closes it, so a reader tells a complete run from a torn one.  The opening records
// carry the position of each output, which a resume restores its write cursors from:
// x2.SnapBegMsg holds the first output's, one x2.SnapOutMsg per further output, then
// one x2.SnapInMsg per input with the position it was read to.  A restore compares
// these with its cut (CkptSnapInCheck).
// A reader below the cluster's promised acklevel takes no checkpoint, because a cut
// naming records that a forced close can cancel would restore canceled input.
static void CkptTake() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    if (SealTakenQ(ckpt.run)) {
        lib_x2cli::_db.trace.n_ckpt_busy++;
    } else if (CkptAcklevel() < lib_x2cli::_db.cluster_acklevel) {
        prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_skip"
              <<Keyval("acklevel", CkptAcklevel())
              <<Keyval("cluster_acklevel", lib_x2cli::_db.cluster_acklevel));
    } else {
        lib_x2cli::FCkptstream *first = lib_x2cli::zd_out_First(ckpt);
        lib_x2cli::FCkptstream &state = *ckpt.c_snap;
        ckpt.snap_beg = state.next_id.seq;
        x2::SnapBegMsg beg;
        beg.out_seq = first ? first->next_id.seq : algo::SeqType(0);
        lib_x2cli::PublishSeqmsg(*lib_x2cli::_db.cur_conn, ckpt.seqbuf, lib_x2cli::Postincr(state.next_id), &Castbase(beg));
        ind_beg(lib_x2cli::c_ckpt_zd_out_curs, out, ckpt) {
            if (&out != first) {
                x2::SnapOutMsg snapout;
                snapout.stream_id = out.next_id.stream_id;
                snapout.seq = out.next_id.seq;
                lib_x2cli::PublishSeqmsg(*lib_x2cli::_db.cur_conn, ckpt.seqbuf, lib_x2cli::Postincr(state.next_id), &Castbase(snapout));
            }
        }ind_end;
        ind_beg(lib_x2cli::c_ckpt_zd_in_curs, in, ckpt) {
            x2::SnapInMsg snapin;
            snapin.stream_id = in.stream_id;
            snapin.seq = in.resume;
            lib_x2cli::PublishSeqmsg(*lib_x2cli::_db.cur_conn, ckpt.seqbuf, lib_x2cli::Postincr(state.next_id), &Castbase(snapin));
        }ind_end;
        CkptBuildComp(ckpt.run.comp);
        CkptSnapPass();
        // an app that failed in the hook logged its run abandoned (CkptFail)
        if (!ckpt.failed) {
            prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_take"
                  <<Keyval("run_beg", ckpt.snap_beg)
                  <<Keyval("out_seq", beg.out_seq));
        }
    }
}

// Ask for the stop, which ckpt_sig_check_Step performs once the client's
// publishes have left.  This is the client's h_terminate, so a SIGTERM, a SIGINT,
// an ams.TerminateMsg and the stdin EOF of a parent's exit all reach it.  It runs
// from the main loop: lib_ams routes the signals of a process that sets
// h_terminate, and its Terminate calls the hook.  A client whose checkpoint
// sequence is gone takes lib_ams's default and ends its main loop.
//
// A stop takes no checkpoint.  A snapshot taken when the signal arrives would
// land at an input position nothing in the log records, and a twin or a replay
// would write other records at its positions.  A checkpoint only shortens the
// replay a restart performs and never changes what the restart computes, so the
// next incarnation reads again from the last cut and arrives at the same state.
static void CkptOnTerminate() {
    if (lib_x2cli::_db.c_ckpt) {
        lib_x2cli::_db.c_ckpt->sig_stop = true;
    } else {
        algo_lib::ReqExitMainLoop();
    }
}

// Return TRUE when PROC, the -proc argument a supervisor gave this process, makes it
// a member of a shared cut: a template's child.  An app reads the answer before
// CkptInit to choose its checkpointing mode when its own options name no cut.
bool lib_x2cli::CkptProcMemberQ(algo::strptr proc) {
    ams::Procspec spec;
    return ams::Procspec_ReadStrptrMaybe(spec, proc) && ch_N(spec.cut) > 0;
}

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
void lib_x2cli::CkptInit(algo::strptr cut, algo::strptr state) {
    // A checkpointing client's inputs and state skip AppTell, which translates app type
    // numbers, so it registers no layout (AppmsgRegister).
    vrfy(lib_x2cli::appmsg_N() == 0, "lib_x2cli: a client that registered layouts does not checkpoint");
    lib_x2cli::FCkpt &ckpt = lib_x2cli::c_ckpt_Access();
    ckpt.cut = cut;
    if (lib_x2cli::_db.cmdline.error_policy == lib_x2cli_ErrorPolicy_value_exit) {
        lib_x2cli::_db.cmdline.error_policy = lib_x2cli::ErrorPolicy(lib_x2cli_ErrorPolicy_value_report);
    }
    // The signal check is off until a checkpoint sequence exists, then paced at 100 a
    // second: a step with no delay pins next_loop and the main loop never sleeps.
    lib_x2cli::_db.ckpt_sig_check = true;
    lib_x2cli::ckpt_sig_check_SetDelay(algo::ToSchedTime(0.01));
    lib_x2cli::FCkptstream &staterow = lib_x2cli::stream_Alloc(ckpt);
    staterow.name = state;
    ckpt.c_snap = &staterow;
    lib_ams::h_terminate_Set0(CkptOnTerminate);
    lib_ams::SetupTerminateSignal();
}

// Add NAME to the set of streams this client folds, and return the record that
// tracks it.  Call once per input, after CkptInit and before BeginConnect.
// The input resumes from the position the cut gave for the stream NAME leads to (NAME
// may be a link), or from the stream's beginning when the cut did not name it.  So a
// cut entry with no checkpoint, or an input added since the last checkpoint, starts
// from the beginning while its siblings continue.
lib_x2cli::FCkptstream &lib_x2cli::CkptAddInput(algo::strptr name) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream &ret = lib_x2cli::stream_Alloc(ckpt);
    ret.name = name;
    lib_x2cli::zd_in_Insert(ckpt, ret);
    return ret;
}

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
lib_x2cli::FCkptstream &lib_x2cli::CkptAddOutput(algo::strptr name) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream &ret = lib_x2cli::stream_Alloc(ckpt);
    ret.name = name;
    lib_x2cli::zd_out_Insert(ckpt, ret);
    return ret;
}

// Set whether the app PAUSEs the input IN.  A paused input asks for no further range
// once the one in flight is delivered; a resumed one asks at once.  It matters only
// for an input with a fetch_max.  Only the app's own resume ends a pause's wait, so a
// reader that pauses an input resumes it from the event that drains what it buffered.
void lib_x2cli::CkptInputPause(lib_x2cli::FCkptstream &in, bool pause) {
    in.pause = pause;
    if (lib_x2cli::_db.c_ckpt->phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_fold)) {
        CkptInputFetchMaybe(in);
    }
}

// Empty the book a resume fills, so the next resume starts as a new process's does.
// The declarations keep their names and the app's settings.  Everything learned from
// a session goes: the components, each stream's id and positions, the fetches and
// seals in flight, a shadow's sync answers, the open snapshot run and the frontier of
// each output partition (FCkptlog).  A stale book
// would reinstall the snapshot while the input reads on, and send no opens because
// the ids look resolved.
static void CkptClearBook() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::comp_RemoveAll(ckpt);
    lib_x2cli::snapout_RemoveAll(ckpt);
    lib_x2cli::cut_req_RemoveAll(ckpt);
    ckpt.c_pending = NULL;
    ckpt.c_cur = NULL;
    ckpt.snap_from = x2::StreamId();
    ckpt.settle_level = algo::SeqType(0);
    ckpt.seal_wait = lib_x2cli::Ckptseal();
    ckpt.seal_next = lib_x2cli::Ckptseal();
    ckpt.run = lib_x2cli::Ckptseal();
    ind_beg(lib_x2cli::c_ckpt_stream_curs, stream, ckpt) {
        lib_x2cli::CkptStreamIdSet(stream, x2::StreamId());
        stream.resume = algo::SeqType(0);
        // a shadow's sync phase waits for every stream's answer, so an answer from the last
        // login would start the fold before this login's ends arrive
        stream.shadow_synced = false;
        stream.shadow_end = 0;
        stream.fetch_end = 0;
        CkptShortSync(stream);
        stream.next_id = x2::SeqmsgId();
        stream.incut = false;
        stream.part_resume = algo::SeqType(0);
        stream.fetch_open = false;
        stream.defer = false;
        stream.stamp_sent = x2::EpochEof();
    }ind_end;
    lib_x2cli::log_RemoveAll(ckpt);
    lib_x2cli::zd_unsynced_RemoveAll(ckpt);
}

// Enter the resume phase: open the cut entry with a trailing slash, which asks the
// gateway for the streams the cut names and their positions.  The answers arrive as
// CkptOpenResponse and CkptEndRequest.
static void CkptSendResume() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ckpt.phase = lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_resume);
    ckpt.resume_req = CkptRequestId();
    tempstr spec;
    spec << ckpt.cut << "/";
    CkptSendOpen(spec, x2::Openmode(x2_Openmode_read), ckpt.replica, ckpt.resume_req);
}

// Make this client the member of a shared cut that its -proc argument says it is,
// and return whether its declarations allow that.  A client whose argument names no
// cut is a reader of its own and passes unchanged.
// The supervisor says which position this is in the -proc argument: the cut entry,
// the assigned input, the position's state stream, the position, and for a twin its
// tag and the pair's redundancy.  These replace what the app declared.  The one
// declared input reads the assigned stream, and a `%` in an output's name becomes the
// position.
// Under hot-hot, twin A reads at acklevel 1 and takes no checkpoint, while twin B
// reads at the promise and writes the checkpoints.  Under hot-warm both read at the
// promise and take turns on the state stream's lease (CkptHotwarmQ).  A member reads
// one input, so an app that declared several is refused and exits.
// The call runs at every resume and takes effect at the first.
static bool CkptMemberApplyMaybe() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    ams::Procspec &spec = lib_x2cli::_db.procspec;
    bool apply = !ckpt.member && ch_N(spec.cut) > 0;
    i32 nin = lib_x2cli::zd_in_N(ckpt);
    bool ok = !apply || nin == 1;
    if (apply && !ok) {
        prerr(lib_x2cli::_db.cmdline.procname<<".ckpt_member_ninput"
              <<Keyval("nin", nin)
              <<Keyval("cut", spec.cut)
              <<Keyval("comment", "a member of a cut reads the one input the cut assigns it"));
    } else if (apply) {
        ckpt.member = true;
        ckpt.cut = spec.cut;
        ckpt.c_snap->name = spec.state;
        lib_x2cli::zd_in_First(ckpt)->name = spec.src;
        ind_beg(lib_x2cli::c_ckpt_zd_out_curs, out, ckpt) {
            (void)algo::Replace(out.name, "%", spec.pos);
        }ind_end;
        if (ch_N(spec.replica) > 0) {
            ckpt.replica = char(ch_First(spec.replica));
        }
        if (spec.ha == "hothot" && spec.replica == "A") {
            ckpt.acklevel = 1;
        }
        prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_member"
              <<Keyval("cut", ckpt.cut)
              <<Keyval("src", spec.src)
              <<Keyval("state", spec.state)
              <<Keyval("pos", spec.pos)
              <<Keyval("replica", spec.replica)
              <<Keyval("ha", spec.ha));
    }
    return ok;
}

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
void lib_x2cli::CkptBegin() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    i32 nout = lib_x2cli::zd_out_N(ckpt);
    if (ShadowQ() && nout != 1) {
        prerr(lib_x2cli::_db.cmdline.procname<<(nout == 0 ? ".shadow_no_output" : ".shadow_many_output")
              <<Keyval("nout", nout)
              <<Keyval("comment", "a shadow compares one output with what is stored"));
        algo_lib::_db.exit_code = 1;
        algo_lib::ReqExitMainLoop();
    } else if (!CkptMemberApplyMaybe()) {
        algo_lib::_db.exit_code = 1;
        algo_lib::ReqExitMainLoop();
    } else {
        CkptClearBook();
        lib_x2cli::h_ckpt_reset_Call(ckpt);
        if (CkptHotwarmQ()) {
            // the lease first: a resume before the grant would restore a snapshot that the hot
            // twin goes on superseding
            ckpt.phase = lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_hold);
            CkptSendStreamOpen(*ckpt.c_snap, x2::Openmode(x2_Openmode_standby), 'A');
        } else {
            CkptSendResume();
        }
    }
}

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
void lib_x2cli::CkptEmit(lib_x2cli::FCkptstream *out, ams::MsgHeader *payload) {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    bool shadow = ckpt && out && ShadowQ();
    bool publish = ckpt && out && !shadow && lib_x2cli::_db.cur_conn;
    if (shadow) {
        ShadowEmit(*payload);
    }
    x2::EpochEof frontier = out && out->p_log ? out->p_log->frontier : x2::EpochEof();
    if (publish && frontier != out->stamp_sent) {
        out->stamp_sent = frontier;
        ary_RemoveAll(ckpt->msgbuf);
        lib_x2cli::UGStampMsg_FmtByteAry(ckpt->msgbuf, x2::LogOf(out->stream_id), frontier);
        CkptSend();
    }
    if (publish) {
        lib_x2cli::PublishSeqmsg(*lib_x2cli::_db.cur_conn, ckpt->seqbuf, lib_x2cli::Postincr(out->next_id), payload);
    }
}

// Append PAYLOAD to this client's snapshot stream as one record of the snapshot
// being written.  Call only from the h_ckpt_snap hook, once per record of state.  The
// library writes the markers and the cut around the hook.  The record is an ordinary
// payload to every process; only the client that wrote it knows what it means.
void lib_x2cli::CkptPublishSnap(ams::MsgHeader *payload) {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    if (ckpt && ckpt->c_snap && lib_x2cli::_db.cur_conn) {
        lib_x2cli::PublishSeqmsg(*lib_x2cli::_db.cur_conn, ckpt->seqbuf, lib_x2cli::Postincr(ckpt->c_snap->next_id), payload);
    }
}

// Return whether the open snapshot run may publish a record whose payload is NBYTE
// bytes now: true while the output buffer holds at most one pass's worth of
// snap_mbps and the pubcredit on the state stream admits the record; false with no
// connection.  A hook that writes state over several passes asks before each record
// and on false calls CkptSnapMore and returns.  txt/rule/lib_x2cli.md gives the rate.
bool lib_x2cli::CkptSnapRoomQ(u64 nbyte) {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    lib_x2cli::FConn *conn = lib_x2cli::_db.cur_conn;
    return ckpt && ckpt->c_snap && conn
        && lib_x2cli::out_N(*conn) <= ckpt->snap_mbps * 1e6 * algo::ToSecs(lib_x2cli::_db.ckpt_sig_check_delay)
        && CkptSnapCreditQ(*ckpt, *conn, nbyte);
}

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
void lib_x2cli::CkptSnapMore(u64 nbyte) {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    lib_x2cli::FConn *conn = lib_x2cli::_db.cur_conn;
    bool held = ckpt && CkptHeldQ(*ckpt);
    if (ckpt && !held) {
        CkptRefuse(tempstr()<<"ckpt_snap_more_unheld"
                   <<Keyval("comment", "a snapshot run that spans passes needs a held state stream:"
                            " write the state in one call, or hold the state stream (state_held)"));
    } else if (ckpt) {
        ckpt->snap_more = true;
    }
    if (held && ckpt->c_snap && conn && !CkptSnapCreditQ(*ckpt, *conn, nbyte)) {
        lib_x2cli::PubStall(*conn, ckpt->c_snap->next_id.stream_id);
    }
}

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
void lib_x2cli::CkptNow() {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    if (ckpt && !ckpt->in_input && !CkptHeldQ(*ckpt)) {
        CkptRefuse(tempstr()<<"ckpt_take_outside_input"
                   <<Keyval("comment", "a snapshot on a shared state stream is taken at an input position:"
                            " call CkptNow from h_ckpt_input, or hold the state stream (state_held)"));
    } else if (CkptSendableQ()) {
        CkptTake();
    }
}

// Mark this client's checkpoint sequence failed: the app could not apply an input
// record or write its state.  Call it from the input or the snapshot hook.  No
// checkpoint is taken after that, and a snapshot being written gets no terminator
// and no cut, so a restart resumes from the last checkpoint sealed and reads the
// failing input again.  The client should end.
void lib_x2cli::CkptFail() {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    if (ckpt && SealTakenQ(ckpt->run)) {
        prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_abandon"
              <<Keyval("run_beg", ckpt->snap_beg));
    }
    if (ckpt) {
        ckpt->failed = true;
        ckpt->run = lib_x2cli::Ckptseal();
    }
    lib_x2cli::WaitDueProc();
}

// A sync answer, MSG, carrying the eof the appender of one of a shadow's streams
// holds.  It becomes that stream's end, and once every input and the output has one
// (FCkpt.zd_unsynced is empty), the fold begins.  An answer outside the sync phase, or
// for a stream the phase does not wait for, is ignored.  Cost: O(1).
void lib_x2cli::CkptSync(x2::GUSyncMsg &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    bool sync = ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_sync);
    lib_x2cli::FCkptstream *stream = sync ? CkptFindId(msg.stream_id) : NULL;
    bool waited = stream && lib_x2cli::ckpt_zd_unsynced_InLlistQ(*stream);
    if (waited) {
        stream->shadow_end = msg.eof;
        stream->shadow_synced = true;
        lib_x2cli::zd_unsynced_Remove(ckpt, *stream);
        CkptShortSync(*stream);
    }
    if (waited && lib_x2cli::zd_unsynced_EmptyQ(ckpt)) {
        CkptBeginFold();
    }
}

// The output position the snapshot named for the output STREAM_ID in an
// x2.SnapOutMsg, or NULL when it named none.
static lib_x2cli::Ckptcomp *CkptFindSnapout(x2::StreamId stream_id) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::Ckptcomp *ret = NULL;
    ind_beg(lib_x2cli::c_ckpt_snapout_curs, row, ckpt) {
        if (!ret && row.stream_id == stream_id) {
            ret = &row;
        }
    }ind_end;
    return ret;
}

// True when MSG answers an open the checkpoint sent: the open of an input, an output or
// the state stream (pending_req), or the reference open of the resume (resume_req).  An
// open the app sends on the same session, such as a writer's, answers under the app's own
// id, and the checkpoint takes no stream id from it.
bool lib_x2cli::CkptOwnOpenQ(x2::GUOpenStreamResponseMsg &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    return msg.request_id == ckpt.pending_req || msg.request_id == ckpt.resume_req;
}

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
void lib_x2cli::CkptOpenResponse(x2::GUOpenStreamResponseMsg &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    bool resolve = ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_resolve);
    bool resume = ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_resume);
    bool hold = ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_hold);
    lib_x2cli::FCkptstream *pending = resume ? NULL : ckpt.c_pending;
    lib_x2cli::Ckptcomp *comp = resolve && pending ? CkptFindComp(msg.stream_id) : NULL;
    bool state = pending && pending == ckpt.c_snap;
    // Every open answers the partition position its stream starts at, which is what the
    // stream contributes to its partition's hold.  A component states where the cut left it.
    if (pending) {
        lib_x2cli::CkptStreamIdSet(*pending, msg.stream_id);
        pending->part_resume = comp ? comp->part_seq : algo::SeqType(msg.part_beg_seq);
    }
    if (resume) {
        lib_x2cli::Ckptcomp &row = lib_x2cli::comp_Alloc(ckpt);
        row.stream_id = msg.stream_id;
        row.seq = algo::SeqType(msg.beg_seq);
        row.part_seq = algo::SeqType(msg.part_beg_seq);
        (void)lib_x2cli::ind_ckptcomp_InsertMaybe(row);
    } else if (resolve && pending) {
        pending->resume = comp ? comp->seq : algo::SeqType(0);
        CkptShortSync(*pending);
        pending->incut = comp != NULL;
    } else if (state) {
        // Where a stream may have a second writer the cursor follows from the input: two past
        // the terminator of the restored snapshot, or 0 on a cold start.  A held stream (state_held
        // or a hot-warm lease) has one writer, and a snapshot from another stream says nothing
        // about it, so either starts at the stream's end.
        bool held = hold || ckpt.state_held;
        bool foreign = !pending->incut && x2::IdPresentQ(ckpt.snap_from);
        algo::SeqType seq = held || foreign ? algo::SeqType(msg.end_seq) : pending->resume;
        pending->next_id = x2::SeqmsgId(msg.stream_id, seq);
        // The watch counts at the cluster's promise, so each report says how much of the stream
        // is settled, which is when a held cut may go (CkptSealHold).  A member needs no watch.
        if (!ckpt.member) {
            ckpt.watch_req = CkptRequestId();
            ary_RemoveAll(ckpt.msgbuf);
            lib_x2cli::UGWatchMsg_FmtByteAry(ckpt.msgbuf, ckpt.watch_req, x2::Watchverb(x2_Watchverb_add), x2::Watchtype(x2_Watchtype_eof), lib_x2cli::_db.cluster_acklevel, pending->name);
            CkptSend();
        }
    } else if (pending) {
        lib_x2cli::Ckptcomp *snapout = CkptFindSnapout(msg.stream_id);
        if (snapout) {
            pending->resume = snapout->seq;
        }
        pending->next_id = x2::SeqmsgId(msg.stream_id, pending->resume);
    }
    if (resolve && pending) {
        CkptResolveNext();
    } else if (hold && pending) {
        prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_lease"
              <<Keyval("state", pending->name)
              <<Keyval("stream_id", msg.stream_id)
              <<Keyval("eof", msg.end_seq));
        // The write cursor and the watch stand from the grant.  Resolve still opens the stream
        // for read to pair it with the cut's component, so clear the id or the twin skips that open.
        lib_x2cli::CkptStreamIdSet(*pending, x2::StreamId());
        CkptSendResume();
    } else if (pending) {
        CkptOpenNext();
    }
}

// Act on the gateway's end-of-request, which marks the arrival of the whole cut for
// the resume, the delivery of an input's range, or the landing of a seal.
// A reference open is answered by one message per component and then the end, so
// the cut is whole only at the end, and the declarations are then opened against it.
// The phase is tested as well as the request id, because a cold start also ends
// this request: the refusal reads as "start empty", the client moves on to the
// resolve opens, and the end for the refused open arrives after.  Acting on it then
// would open every declaration twice.
void lib_x2cli::CkptEndRequest(x2::GUEndRequestMsg &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    bool resume = ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_resume);
    lib_x2cli::FCkptstream *fetched = lib_x2cli::ind_ckptstream_fetch_Find(msg.request_id);
    if (fetched && !fetched->fetch_open) {
        fetched = NULL;
    }
    if (resume && msg.request_id == ckpt.resume_req) {
        CkptBeginResolve();
    } else if (fetched) {
        fetched->fetch_open = false;
        CkptInputFetchMaybe(*fetched);
    } else if (CkptSealQ(ckpt, msg.request_id)) {
        // the seal landed: the entry now names the cut this checkpoint sent
        verblog(lib_x2cli::_db.cmdline.procname<<".ckpt_sealed"<<Keyval("cut", ckpt.cut));
    }
}

// An eof report MSG on the snapshot stream's watch.  The report's eof_level is how
// far the stream is settled; the level only rises, and a held cut whose snapshot
// ends at or below it goes out.  A report on another stream or watch is ignored.
void lib_x2cli::CkptEof(x2::GUEofMsg &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream *state = ckpt.c_snap;
    if (state && msg.request_id == ckpt.watch_req && msg.stream_id == state->stream_id) {
        u64_UpdateMax(ckpt.settle_level.value, msg.eof_level.value);
        CkptSealSettle();
    }
}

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
void lib_x2cli::CkptError(x2::GUErrorMsg &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    bool resume = ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_resume);
    if (resume && msg.reason.value == x2_Reason_No_checkpoint) {
        prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_cold_start"<<Keyval("cut", ckpt.cut));
        CkptBeginResolve();
    } else if (msg.reason.value == x2_Reason_Stream_held) {
        bool state = ckpt.c_pending && ckpt.c_pending == ckpt.c_snap;
        prerr(lib_x2cli::_db.cmdline.procname<<".ckpt_stream_held"
              <<Keyval("stream", ckpt.c_pending ? algo::strptr(ckpt.c_pending->name) : algo::strptr())
              <<Keyval("comment", state ? "another process writes this state stream; give each process one of its own" : "another process holds this stream"));
        algo_lib::_db.exit_code = 1;
        algo_lib::ReqExitMainLoop();
    } else if (CkptSealQ(ckpt, msg.request_id)) {
        lib_x2cli::_db.trace.n_ckpt_refused++;
        prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_refused"
              <<Keyval("cut", ckpt.cut)
              <<Keyval("reason", msg.reason)
              <<Keyval("text", algo::strptr(text_Getary(msg))));
    } else {
        prerr(lib_x2cli::_db.cmdline.procname<<".ckpt_error"
              <<Keyval("reason", msg.reason)
              <<Keyval("text", algo::strptr(text_Getary(msg))));
        algo_lib::_db.exit_code = 1;
        algo_lib::ReqExitMainLoop();
    }
}

// A publish the gateway refused.  A duplicate seq is idempotent, because the record
// already landed, as a restart's overlap does.  Any other refusal exits, and the
// supervisor brings this client back from its last checkpoint.
void lib_x2cli::CkptAck(x2::GUAckMsg &msg) {
    u16 reason = msg.reason.value;
    if (reason != x2_Reason_Success && reason != x2_Reason_Duplicate_seqno) {
        prerr(lib_x2cli::_db.cmdline.procname<<".ckpt_reject"
              <<Keyval("seq", msg.beg_seq)
              <<Keyval("reason", msg.reason));
        algo_lib::_db.exit_code = 1;
        algo_lib::ReqExitMainLoop();
    }
}

// The input that record MSG belongs to, or NULL, and in SEQ the position MSG holds on
// it.  A record names at most three streams (lib_x2prot::StreamSeq): its stream, its
// partition and its lane, asked in that order.  Cost: three hash lookups.
static lib_x2cli::FCkptstream *CkptInputOf(x2::Txnmsg &msg, algo::SeqType &seq) {
    x2::StreamId axis[3] = {x2::StreamOf(msg.stream_id), x2::LogOf(msg.stream_id), x2::LaneOf(msg.stream_id)};
    lib_x2cli::FCkptstream *ret = NULL;
    seq = x2::SeqNone();
    for (int i = 0; i < 3; i++) {
        lib_x2cli::FCkptstream *in = ret ? NULL : CkptFindId(axis[i]);
        bool input = in && lib_x2cli::ckpt_zd_in_InLlistQ(*in);
        algo::SeqType at = input ? lib_x2prot::StreamSeq(msg, in->stream_id) : x2::SeqNone();
        if (x2::SeqPresentQ(at)) {
            ret = in;
            seq = at;
        }
    }
    return ret;
}

// Advance the reader's frontier on each output's partition past MSG, an input record
// just delivered.  An output's frontier is the source stamp of its next record: one
// past the highest position consumed on that partition, in that position's epoch.
// An appender drops a publish whose stamp lies beyond epoch end.  Delivered records
// that a forced close canceled are the txn's to catch: it disables the read and the
// reader is restarted from outside.
static void CkptAdvanceFrontier(x2::Txnmsg &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    bool fold = ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_fold);
    lib_x2cli::FCkptlog *log = fold ? lib_x2cli::ind_ckptlog_Find(x2::LogOf(msg.stream_id)) : NULL;
    algo::SeqType run_end = log ? lib_x2prot::RunEnd(msg, log->log) : x2::SeqNone();
    if (x2::SeqPresentQ(run_end)) {
        x2::EpochEof_UpdateMax(log->frontier, x2::EpochEof(msg.epoch, run_end.value));
    }
}

// Compare SNAPIN, the position one input had been read to when the restored snapshot
// was taken, with the position the cut resumes that input from, and refuse to resume
// when they differ.  A reader started again over a kept state stream and a reset cut
// entry writes its first snapshot at positions its predecessor filled, and the
// appender keeps the predecessor's records.  The sealed cut would then name the
// predecessor's snapshot beside this run's input positions.
// The check applies to a cut the reader sealed itself: the office assembles a
// member's cut from stored maps, and an assignment that moved a stream between
// members names it at another member's position.
static void CkptSnapInCheck(x2::SnapInMsg &snapin) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    lib_x2cli::FCkptstream *in = ckpt.member ? NULL : CkptFindId(snapin.stream_id);
    bool compare = in && lib_x2cli::ckpt_zd_in_InLlistQ(*in) && in->incut;
    if (compare && in->resume.value != snapin.seq.value) {
        CkptRefuse(tempstr()<<"ckpt_snap_foreign"
                   <<Keyval("stream", in->name)
                   <<Keyval("cut_seq", in->resume)
                   <<Keyval("snap_seq", snapin.seq)
                   <<Keyval("comment", "the cut names a snapshot taken at other input positions,"
                            " which another writer's records hold; reset the state stream with the cut entry"));
    }
}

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
void lib_x2cli::CkptRecord(x2::Txnmsg &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    CkptAdvanceFrontier(msg);
    lib_x2cli::FCkptstream *state = ckpt.c_snap;
    bool in_state = ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_snap);
    bool in_fold = ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_fold);
    algo::SeqType from_seq = x2::SeqNone();
    lib_x2cli::FCkptstream *from = CkptInputOf(msg, from_seq);
    // The snapshot comes from snap_from when the resume named one, else from the
    // client's own state stream.
    x2::StreamId snap_id = x2::IdPresentQ(ckpt.snap_from) ? ckpt.snap_from : state ? state->stream_id : x2::StreamId();
    algo::SeqType snap_seq = x2::IdPresentQ(snap_id) ? lib_x2prot::StreamSeq(msg, snap_id) : x2::SeqNone();
    bool on_state = x2::SeqPresentQ(snap_seq);
    bool state_rec = in_state && on_state;
    bool own_snap = state_rec && state && snap_id == state->stream_id;
    // Drop a state record that the gateway sent before it ended the fetch.
    // A reader of a whole partition keeps its own state records as input.
    if (on_state && !in_state && !from) {
        lib_x2cli::_db.trace.n_ckpt_state_drop++;
    }
    lib_x2cli::FCkptstream *first = lib_x2cli::zd_out_First(ckpt);
    algo::SeqType out_seq = in_fold && ShadowQ() && first ? lib_x2prot::StreamSeq(msg, first->next_id.stream_id) : x2::SeqNone();
    bool out_rec = x2::SeqPresentQ(out_seq);
    bool input = in_fold && from && !out_rec;
    // Deliver each message of the record as its own input at its own position, so a
    // checkpoint inside a hook is exact.  Ask the phase per message: what follows a SnapEnd
    // is the next take, and reading it as state would overwrite the output's resume point.
    u32 idx = 0;
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        bool snap = state_rec && ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_snap);
        x2::SnapBegMsg *beg = snap ? x2::SnapBegMsg_Castdown(payload) : NULL;
        x2::SnapOutMsg *snapout = snap ? x2::SnapOutMsg_Castdown(payload) : NULL;
        x2::SnapInMsg *snapin = snap ? x2::SnapInMsg_Castdown(payload) : NULL;
        bool end = snap && x2::SnapEndMsg_Castdown(payload) != NULL;
        bool snapreq = input && x2::SnapReqMsg_Castdown(payload) != NULL;
        // Take the partition position off the record: the next one this input needs lies
        // above it.  Only an input advances it, since a resume reads the snapshot once.
        if (in_fold && from && x2::SeqPresentQ(msg.part_seq)) {
            from->part_resume = algo::SeqType(msg.part_seq.value + idx + 1);
        }
        if (input) {
            from->resume = algo::SeqType(from_seq.value + idx + 1);
            CkptShortSync(*from);
        }
        if (end && own_snap) {
            state->resume = algo::SeqType(snap_seq.value + idx + 2);
        }
        if (beg) {
            if (first) {
                first->resume = beg->out_seq;
            }
        } else if (snapout) {
            lib_x2cli::Ckptcomp &row = lib_x2cli::snapout_Alloc(ckpt);
            row.stream_id = snapout->stream_id;
            row.seq = snapout->seq;
        } else if (snapin) {
            CkptSnapInCheck(*snapin);
        } else if (end) {
            // the restore needs nothing after the run's end
            lib_x2cli::FetchAbort(ckpt.snap_req, "snapshot read");
            CkptOpenForWrite();
        } else if (snap) {
            ckpt.c_cur = state;
            lib_x2cli::h_ckpt_state_Call(payload);
        } else if (out_rec) {
            ShadowStore(out_seq.value + idx, payload);
        } else if (snapreq || input) {
            // a take from here lands at this input's position (CkptNow)
            ckpt.in_input = true;
            if (snapreq) {
                lib_x2cli::CkptNow();
            } else {
                ckpt.c_cur = from;
                ckpt.seq_time = msg.seq_time;
                ckpt.event_time = x2::GetEventTime(payload, msg.event_time);
                ckpt.part_seq = x2::SeqPresentQ(msg.part_seq) ? algo::SeqType(msg.part_seq.value + idx) : x2::SeqNone();
                lib_x2cli::h_ckpt_input_Call(payload);
            }
            ckpt.in_input = false;
        }
        idx++;
    }ind_end;
    if (in_fold && ShadowQ() && first) {
        ShadowFinishMaybe();
    }
    CkptOutHoldSync();
}

// True when this checkpoint sequence can resume in place after a lost connection: the
// app installed h_ckpt_reset to empty its state, and this is not a shadow, which
// replays once.
bool lib_x2cli::CkptResumableQ() {
    return lib_x2cli::_db.h_ckpt_reset && !ShadowQ();
}

// Finish a checkpoint sequence that cannot resume in place (CkptResumableQ) and whose
// gateway connection is gone for good.  A shadow diffs what it has and says the
// replay was cut short, or only says so when it had not begun.  Any other session
// says that its app installs no h_ckpt_reset; the next incarnation resumes from the
// cut.  The caller ends the process.
void lib_x2cli::CkptLost() {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    bool shadow = ShadowQ();
    bool fold = ckpt.phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_fold);
    prerr(lib_x2cli::_db.cmdline.procname<<(shadow ? ".shadow_lost" : ".ckpt_no_reset")
          <<Keyval("phase", algo::strptr(lib_x2cli::value_ToCstr(ckpt.phase)))
          <<Keyval("comment", shadow ? "the connection ended before the replay did"
                   : "the app installs no h_ckpt_reset, so it cannot resume in place; restart it to resume from the cut"));
    if (shadow && fold && ckpt.stop_time == algo::UnTime()) {
        ShadowFinish();
    }
}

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
void lib_x2cli::ckpt_sig_check_Step() {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    bool fold = ckpt && ckpt->phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_fold);
    CkptOutHoldSync();
    bool leaving = ckpt && ckpt->stop_time != algo::UnTime();
    if (CkptSendableQ() && SealTakenQ(ckpt->run)) {
        CkptSnapPass();
    }
    bool shadow_finish = fold && ckpt->sig_stop && !leaving && ShadowQ();
    if (shadow_finish) {
        ShadowFinish();
    }
    algo::UnTime now = algo::CurrUnTime();
    bool begin = ckpt && ckpt->sig_stop && !leaving && !shadow_finish;
    bool cut = leaving && (SealTakenQ(ckpt->seal_wait) || SealTakenQ(ckpt->run));
    bool patient = leaving && now < ckpt->stop_asked + algo::UnDiffSecs(2.0);
    bool held = cut && patient && lib_x2cli::_db.cur_conn;
    bool leave = !begin && !held && leaving && now >= ckpt->stop_time;
    if (begin) {
        ckpt->stop_asked = now;
    }
    if (begin || held) {
        ckpt->stop_time = now + algo::UnDiffSecs(0.5);
    }
    if (leave && cut) {
        prlog(lib_x2cli::_db.cmdline.procname<<".ckpt_cut_unsent"
              <<Keyval("comment","the snapshot did not settle inside the stop's hold; the next start resumes from the last cut sent"));
    }
    if (leave) {
        algo_lib::ReqExitMainLoop();
    }
}
