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
// Source: cpp/lib_x2cli/dirread.cpp
//
// A native-api client reads a stream from its node's txn directly, on lanes of its
// own, so records skip the gateway.  This file is the client's half: it opens the
// lanes, turns a fetch into read requests on the request lane, and turns responses on
// the delivery lanes into the records and end-of-request the app already expects.
// The read conversation is begin, a half-window top-up that keeps the txn's credit
// ahead of the app, and the end request, which the client sends at the range's end as
// at an abort, since the txn keeps a cursor until its reader ends it.  The txn owns delivery, gap healing and
// acklevel gating, as it does for a socket client.
// A read talks to one txn (FDirread.txnidx): it starts at the txn its partition picks modulo
// the number of txns, and moves when that txn answers with an x2.ReissueMsg naming the
// handler, so one txn receives every later request in order.  Each request carries the
// stream's end that the open answered (FStreameof), because a restarted txn knows no end of a
// stream it has not seen.  A parent read goes through the gateway (ParentStreamQ), and so does
// a read that needs a cross-stream merge or a transfer suspend.
// A lane message can carry a run of a hundred records or more, and the library dispatches the
// whole run inside one loop turn.  An app whose work per record takes time queues the records
// in its handler and works on them in a step of its own, bounded per pass, as ams_bridge does.

#include "include/algo.h"
#include "include/lib_x2cli.h"

// Send on CONN a read of STREAM_ID over [BEG_SEQ, END_SEQ) under REQUEST_ID and
// FLAGS: on a native-api client's own lanes to the txns, or as a UGFetchMsg to the
// gateway over a socket.  The app reads x2.Txnmsg records ended by a GUEndRequestMsg
// either way.
void lib_x2cli::SendFetch(lib_x2cli::FConn &conn, x2::RequestId request_id, x2::StreamId stream_id, u64 beg_seq, u64 end_seq, x2::FetchFlags flags) {
    lib_x2cli::FOpenstream *os = ind_openstream_Find(HandleStream(stream_id));
    bool parent = os && ParentStreamQ(*os);
    if (DirreadQ(conn) && !parent) {
        DirreadBegin(request_id, stream_id, beg_seq, end_seq, flags);
    } else {
        algo::ByteAry buf;
        lib_x2cli::UGFetchMsg_FmtByteAry(buf, request_id, stream_id, beg_seq, end_seq, ams::ProcId(), flags);
        lib_x2cli::SendMsg(conn, ary_Getary(buf));
    }
}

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
bool lib_x2cli::Fetch(x2::RequestId request_id, x2::StreamId stream_id, u64 beg_seq, u64 end_seq, x2::FetchFlags flags) {
    lib_x2cli::FOpenstream *os = ind_openstream_Find(HandleStream(stream_id));
    bool ret = !os || os->fetch_req == x2::RequestId();
    if (!ret) {
        PolicyReport(tempstr() << _db.cmdline.procname<<".fetch_refused"
                     <<Keyval("stream_id",os->stream_id)
                     <<Keyval("comment","the stream carries a read"), true, "");
    } else if (os) {
        OpenstreamFetchSet(*os, request_id);
        os->fetch_next = algo::SeqType(beg_seq);
        os->fetch_end = end_seq;
        os->fetch_flags = flags;
    }
    lib_x2cli::FConn *conn = !ret ? NULL : os ? StreamConn(stream_id) : _db.cur_conn;
    if (ret && os) {
        os->fetch_out = conn != NULL;
    }
    if (conn) {
        SendFetch(*conn, request_id, stream_id, beg_seq, end_seq, flags);
    }
    return ret;
}

// Abort the read REQUEST_ID: cancel the txn's cursor when the read is direct, or ask
// the gateway it is out on to end it, with TEXT on the socket path.  A read the
// library carries for a stream (Fetch) is aborted where it is out (FetchAbortCarry);
// any other read aborts on the current connection.  Return TRUE when a request was
// addressed.  The end that the abort causes for a read out nowhere, or for a read whose
// connection the library retires inside the app's CancelConnect, reaches the app from a
// step (FDb.cd_fetchend), so no app call runs an app hook.  An app that releases its read
// after the call returns, as pyx2's ReadRelease does, never hears the end of the read it
// is releasing (atf_unit lib_x2cli.AbortEndFromStep).
bool lib_x2cli::FetchAbort(x2::RequestId request_id, algo::strptr text) {
    lib_x2cli::FOpenstream *carried = FetchStreamFind(request_id);
    bool direct = DirreadEnd(request_id);
    bool sent = false;
    if (carried && direct) {
        // a direct read ends through its lanes: one out stays carried until that end, and
        // one not out is forgotten
        carried->fetch_aborted = carried->fetch_out;
        OpenstreamFetchSet(*carried, carried->fetch_out ? carried->fetch_req : x2::RequestId());
    } else if (carried) {
        FetchAbortCarry(*carried, text);
    } else if (!direct && _db.cur_conn) {
        algo::ByteAry buf;
        lib_x2cli::UGEndRequestMsg_FmtByteAry(buf, request_id, text);
        lib_x2cli::SendMsg(*_db.cur_conn, ary_Getary(buf));
        sent = true;
    }
    return direct || carried != NULL || sent;
}

// TRUE when CONN reads its records directly from the txns: a shm conn whose read
// lanes opened.  Any other conn reads through the gateway.
bool lib_x2cli::DirreadQ(lib_x2cli::FConn &conn) {
    return conn.shm && c_shm_req_N() > 0;
}

// Open this native-api client's read lanes, keyed by its own proc id: a request lane
// toward each txn and a delivery lane per txn.  x2sup made the files before the fork
// and registered this process as the delivery lanes' reader, so the opens find their
// segments.  A delivery lane's hook resolves each response into records for the app.
// Leaves the request lane table empty when the lanes are absent, and reads then go
// through the gateway.
// The client holds no topo, so the lanes x2sup made give the txn count: one request
// and one delivery lane per txn, numbered by txn index from zero, opened until the
// next index has none.
void lib_x2cli::DirreadInit() {
    ams::ProcId self = lib_ams::_db.proc_id;
    i32 nodeidx = nodeidx_Get(self);
    ams::ShmFlags rflags;
    read_Set(rflags, true);
    ams::ShmFlags wflags;
    write_Set(wflags, true);
    bool ok = true;
    bool more = true;
    for (i32 txnidx = 0; ok && more; txnidx++) {
        ams::GrpId reqgrp = lib_x2prot::UserprocPrtxnGrp(self, txnidx);
        more = txnidx == 0 || lib_ams::ShmExistsQ(reqgrp);
        if (more) {
            lib_ams::FShm *req = lib_ams::ind_shm_GetOrCreate(reqgrp);
            ams::ProcId txn = lib_ams::MakeProcId(ams_Proctype_x2txn, nodeidx, txnidx);
            lib_ams::FShm *del = lib_ams::ind_shm_GetOrCreate(lib_x2prot::UserprocTxnprGrp(self, txn));
            if (del) {
                // This process owns the delivery lane and the txn writes it, so a reference arriving
                // on it resolves in the txn's board.
                del->writer = txn;
            }
            ok = req && lib_ams::ShmOpen(*req, wflags);
            ok = ok && del && lib_ams::ShmOpen(*del, rflags);
            if (ok) {
                c_shm_req_Insert(*req);
                h_amsmsg_Set2(*del, *del, lib_x2cli::DirreadRecv);
            }
        }
    }
    if (!ok) {
        prerr(_db.cmdline.procname << ".dirread_off"
              << Keyval("nopen", c_shm_req_N()));
        c_shm_req_RemoveAll();
    }
}

// Queue the read request DIRREAD owes its request lane (OP is begin, setlimit or
// end) on cd_dirread_send, so the step sends it once the lane has room.  A request
// already owed is replaced only by one that says at least as much: begin resets the
// txn's cursor and grants a window, end closes the read, and setlimit grants a window
// alone, so a setlimit owed after either leaves it standing.
//
// While the input is held (ReadHoldApply), a request that grants a window
// waits on zd_dirread_held instead, and the release moves it to
// cd_dirread_send.  Take a checkpointing reader that reads its input in ranges
// and holds it because its store's writes are about to block.  Each range ends,
// and the next one opens with a begin.  A begin sent during the hold would
// grant the txn a fresh window, and the records would keep arriving as though
// no hold stood.  So a held read gets no window from any request, and the txn
// stops at the end of the window it already holds.  An end closes a window
// and goes out at once.  The records of that window stop between records
// (DirreadHoldLane).
static void DirreadOwe(lib_x2cli::FDirread &dirread, x2::ReadreqOp op) {
    bool owed = lib_x2cli::cd_dirread_send_InLlistQ(dirread) || lib_x2cli::zd_dirread_held_InLlistQ(dirread);
    bool keep = owed && op == x2_ReadreqOp_setlimit && dirread.op != x2_ReadreqOp_setlimit;
    // a read that took its range owes its end and nothing else: a begin a reissue or a bad
    // reference asks for then would open it again, and it would never end
    if (dirread.ended) {
        dirread.op = x2::ReadreqOp(x2_ReadreqOp_end);
    } else if (!keep) {
        dirread.op = op;
    }
    if (op == x2_ReadreqOp_begin && !dirread.ended) {
        dirread.reopen = true;
    }
    bool park = lib_x2cli::_db.read_held && dirread.op != x2_ReadreqOp_end;
    if (park) {
        lib_x2cli::cd_dirread_send_Remove(dirread);
        lib_x2cli::zd_dirread_held_Insert(dirread);
    } else {
        lib_x2cli::zd_dirread_held_Remove(dirread);
        lib_x2cli::cd_dirread_send_Insert(dirread);
    }
}

// Take a delivery that reached DIRREAD's head as the txn's answer to the read's
// latest begin: records ahead of the head count as a gap again (DirreadRecord).
static void DirreadAnswer(lib_x2cli::FDirread &dirread) {
    dirread.reopen = false;
}

// Open a direct read of STREAM_ID over [BEG_SEQ, END_SEQ) under REQUEST_ID and FLAGS:
// make the cursor and queue its begin to the request lane.  Records reach the app as
// x2.Txnmsg and the range ends with a GUEndRequestMsg, as a gateway fetch delivers.
void lib_x2cli::DirreadBegin(x2::RequestId request_id, x2::StreamId stream_id, u64 beg_seq, u64 end_seq, x2::FetchFlags flags) {
    lib_x2cli::FDirread *dirread = ind_dirread_Find(request_id);
    if (dirread) {
        // a restated read: drop the old cursor's window and begin afresh
        cd_dirread_send_Remove(*dirread);
        zd_dirread_held_Remove(*dirread);
    } else {
        // the client holds no topology, so a new read starts at the txn at its partition modulo
        // the number of txns, or the first for a device stream; a txn that does not handle the
        // partition answers with a reissue naming the one that does
        i32 ntxn = i32(lib_x2cli::c_shm_req_N());
        dirread = &dirread_Alloc();
        dirread->request_id = request_id;
        dirread->txnidx = x2::PartPresentQ(stream_id) && ntxn > 0 ? i32(x2::part_Get(stream_id) % u64(ntxn)) : 0;
        vrfy_(dirread_XrefMaybe(*dirread));
    }
    // a restated read begins afresh, so it has not ended, whatever its last range did
    dirread->ended = false;
    dirread->stream_id = stream_id;
    dirread->member_id = x2::MemberId(lib_ams::_db.proc_id, stream_id, x2::MemberRole(x2_MemberRole_read));
    dirread->next_seq.value = beg_seq;
    dirread->end_seq.value = end_seq;
    dirread->flags = flags;
    dirread->respwindow = 1u << 20;
    dirread->nbyte = 0;
    DirreadOwe(*dirread, x2::ReadreqOp(x2_ReadreqOp_begin));
}

// Bind DIRREAD, a direct read, to the txn of the node with index TXNIDX, with the
// placement PLACED (x2.FetchFlags.placed): every later request of the read goes to
// that txn's request lane and carries the placement.  A reissue binds the read this
// way, and so does x2read -test_placed.
void lib_x2cli::DirreadRebind(lib_x2cli::FDirread &dirread, i32 txnidx, bool placed) {
    dirread.txnidx = txnidx;
    dirread.placed = placed;
}

// Abort the direct read REQUEST_ID: queue the cancel that ends the txn's cursor.  The
// send step hands the app the read's end right after the cancel goes out and deletes
// the cursor, so a late response is dropped.  No-op for a request that is not a
// direct read.
bool lib_x2cli::DirreadEnd(x2::RequestId request_id) {
    lib_x2cli::FDirread *dirread = ind_dirread_Find(request_id);
    bool ret = dirread != NULL;
    if (dirread) {
        DirreadOwe(*dirread, x2::ReadreqOp(x2_ReadreqOp_end));
    }
    return ret;
}

// Return the request lane toward the txn DIRREAD's read talks to (FDirread.txnidx).
// Every request of the read goes there, so the txn sees them in the order posted.  An
// index past the lanes this process holds falls back to the first.
static lib_ams::FShm &DirreadLane(lib_x2cli::FDirread &dirread) {
    lib_ams::FShm *lane = lib_x2cli::c_shm_req_Find(u64(dirread.txnidx));
    return *(lane ? lane : lib_x2cli::c_shm_req_Find(0));
}

// Hand the app the end of DIRREAD's read with RETCODE, the GUEndRequestMsg a gateway
// fetch ends with: 0 once the read took its range, 1 once the app's abort went out.
// The end runs as though it arrived on the connection the read's stream is open on,
// so the library settles the read it carries for the stream (In_GUEndRequestMsg).
// The caller deletes the read.
static void DirreadEndTell(lib_x2cli::FDirread &dirread, i32 retcode) {
    algo::ByteAry buf;
    x2::GUEndRequestMsg &end = *lib_x2cli::GUEndRequestMsg_FmtByteAry(buf, dirread.request_id, ams::ProcId(), retcode, strptr());
    lib_x2cli::FConn *saved = lib_x2cli::_db.cur_conn;
    lib_x2cli::_db.cur_conn = lib_x2cli::StreamConn(dirread.stream_id);
    lib_x2cli::_db.withhold = false;
    lib_x2cli::In_Dispatch(Castbase(end));
    if (!lib_x2cli::_db.withhold) {
        lib_x2cli::AppTell(Castbase(end));
    }
    lib_x2cli::_db.cur_conn = saved;
}

// Send the read request DIRREAD owes its request lane, by its op: end hands the app
// the read's end once the cancel is out and deletes the cursor, as the gateway does
// for an abort; begin or setlimit restarts the response window.  A sent request
// leaves cd_dirread_send.  Return FALSE when the lane had no room, leaving the cursor
// queued for the next pass.
// A window is a fresh grant of respwindow bytes from the position the txn stands at,
// and the txn restarts its count at every one.  The count kept here restarts with the
// grant, so the half-window top-up asks for the next; a grant of bytes received plus
// a window would grow the bound with every top-up.
// The request carries the stream end the open learned, because after a cluster
// restart a txn has seen none of the stream's records and takes its end for 0, so a
// read of [18,19) would hang.  The appender knows the true end (FStreameof), as for a
// gateway's request.  Below that end the txn fetches history.
static bool DirreadSend(lib_x2cli::FDirread &dirread) {
    bool close = dirread.op == x2_ReadreqOp_end;
    bool begin = dirread.op == x2_ReadreqOp_begin;
    u64 maxbyte = close ? 0 : dirread.respwindow;
    lib_x2cli::FStreameof *streameof = lib_x2cli::ind_streameof_Find(lib_x2cli::HandleStream(dirread.stream_id));
    u32 nbegin = begin ? dirread.nbegin + 1 : dirread.nbegin;
    x2::FetchFlags flags = dirread.flags;
    x2::placed_Set(flags, dirread.placed);
    x2::ReadreqMsg *msg = lib_x2cli::ReadreqMsg_FmtShm(DirreadLane(dirread)
                                                       , dirread.request_id
                                                       , dirread.member_id
                                                       , dirread.next_seq.value
                                                       , dirread.end_seq.value
                                                       , maxbyte
                                                       , flags
                                                       , dirread.op
                                                       , streameof ? streameof->eof : 0
                                                       , nbegin);
    bool ret = msg != NULL;
    if (ret) {
        lib_x2cli::cd_dirread_send_Remove(dirread);
        dirread.nbyte = 0;
        dirread.nbegin = nbegin;
    }
    if (ret && close && !dirread.ended) {
        DirreadEndTell(dirread, 1);
    }
    if (ret && close) {
        lib_x2cli::dirread_Delete(dirread);
    }
    return ret;
}

// Send the read requests owed to the request lanes, in one pass over the queue.  A
// request whose lane has no room stays queued for the next pass, and a full lane
// toward one txn holds back only the reads addressed to that txn.
void lib_x2cli::cd_dirread_send_Step() {
    i64 todo = cd_dirread_send_N();
    while (todo-- > 0) {
        (void)DirreadSend(*cd_dirread_send_RotateFirst());
    }
}

// Move DIRREAD's cursor to NEXT, or leave it when it is already past.  A cursor that
// reaches the end of its range ends the read: the client synthesizes the
// GUEndRequestMsg the app ends on, then owes the txn the end request, as an abort does,
// since the txn keeps a cursor that delivered its whole range until its reader ends it;
// the send step deletes the read once that request is out (DirreadSend).
static void DirreadAdvance(lib_x2cli::FDirread &dirread, u64 next) {
    dirread.next_seq.value = u64_Max(dirread.next_seq.value, next);
    if (!dirread.ended && dirread.next_seq >= dirread.end_seq) {
        DirreadEndTell(dirread, 0);
        dirread.ended = true;
        DirreadOwe(dirread, x2::ReadreqOp(x2_ReadreqOp_end));
    }
}

// Deliver one record of a direct read to the app and advance the cursor.  The app sees
// the whole x2.Txnmsg through the dispatch a gateway fetch uses, so what the library
// withholds there is withheld here.  When the record completes the read's range, the
// client synthesizes the GUEndRequestMsg.  The cursor moves past the run of positions
// the record covers on the read's stream.
//
// The txn serves whole records, so a batch can begin below the read's position or reach
// past its end.  Slice the record to the messages the read is owed (lib_x2prot::
// TxnmsgSlice), as the gateway does for a socket client; a record wholly below the
// position delivers nothing, and one that occupies no position goes whole.  The slice
// bounds are unsigned, because a read that follows the stream ends at the top of u64.
//
// A record that begins above the read head is a gap.  The txn's cursor has moved past
// it, so post the read again from its own head, which resets the cursor, and drop the
// record to arrive again in turn.  lib_x2's ReadreqConsume does the same.  No gap
// counts while a begin is owed or unanswered (FDirread.reopen), because the txn applies
// the begin behind records it already wrote, and each would post another begin.  The
// first record or gap that reaches the head ends the reopen.
//
// A withheld run (lib_x2prot::TxnmsgWithheldQ) stands for messages the read's principal
// may not read: the cursor moves past it and the app is told nothing, as a gateway
// fetch leaves such a message out.
static void DirreadRecord(lib_x2cli::FDirread &dirread, x2::Txnmsg &txnmsg) {
    algo::SeqType first = lib_x2prot::StreamSeq(txnmsg, dirread.stream_id);
    u32 span = lib_x2prot::TxnmsgSpan(txnmsg);
    // a read that took its range waits only for its end request to go out: it takes no
    // record, answers nothing and sees no gap, which would owe a begin
    bool live = !dirread.ended;
    bool placed = x2::SeqPresentQ(first);
    bool ahead = live && placed && first > dirread.next_seq;
    u64 beg = placed ? u64_Min(u64(span), algo::u64_SubClip(dirread.next_seq.value, first.value)) : 0;
    u64 end = placed ? u64_Min(u64(span), algo::u64_SubClip(dirread.end_seq.value, first.value)) : u64(span);
    x2::Txnmsg *part = live && !ahead ? &txnmsg : NULL;
    if (live && placed && !ahead && dirread.next_seq.value < first.value + span) {
        DirreadAnswer(dirread);
    }
    if (ahead && dirread.reopen) {
        lib_x2cli::_db.trace.n_dirread_stale++;
    } else if (ahead) {
        lib_x2cli::_db.trace.n_dirread_gap++;
        DirreadOwe(dirread, x2::ReadreqOp(x2_ReadreqOp_begin));
    } else if (beg > 0 || end < u64(span)) {
        part = lib_x2prot::TxnmsgSlice(txnmsg, u32(beg), u32(end), lib_x2cli::_db.rangebuf);
    }
    if (part) {
        lib_x2cli::FConn *saved = lib_x2cli::_db.cur_conn;
        lib_x2cli::_db.cur_conn = lib_x2cli::StreamConn(dirread.stream_id);
        lib_x2cli::_db.withhold = false;
        if (lib_x2prot::TxnmsgWithheldQ(*part)) {
            lib_x2cli::_db.trace.n_dirread_withheld++;
        } else {
            lib_x2cli::In_Dispatch(Castbase(*part));
            if (!lib_x2cli::_db.withhold) {
                lib_x2cli::AppTell(Castbase(*part));
            }
        }
        algo::SeqType run_end = lib_x2prot::RunEnd(*part, dirread.stream_id);
        DirreadAdvance(dirread, x2::SeqPresentQ(run_end) ? run_end.value : dirread.next_seq.value + 1);
        lib_x2cli::_db.cur_conn = saved;
    }
}

// The next record in the board SPAN, advancing SPAN past it; NULL when the span holds
// no whole record, which a chunk reused under the reader can produce.
static x2::Txnmsg *DirreadNext(algo::memptr &span) {
    x2::Txnmsg *ret = NULL;
    ams::MsgHeader *hdr = (ams::MsgHeader*)span.elems;
    if (ssizeof(ams::MsgHeader) <= span.n_elems && i64(hdr->length) <= span.n_elems) {
        ret = x2::Txnmsg_Castdown(*hdr);
        span = algo::memptr(span.elems + hdr->length, span.n_elems - i64(hdr->length));
    }
    return ret;
}

// Stop LANE, while the client's input is held (ReadHoldApply), at the message DIRREAD is
// walking, after NTAKEN of its records.  The message stays unconsumed (lib_ams::UnreadMsg)
// and the lane leaves cd_poll_read for FDb.c_shm_held until the hold ends; the next
// offer of the message resumes after NTAKEN records.
static void DirreadHoldLane(lib_ams::FShm &lane, lib_x2cli::FDirread &dirread, u32 ntaken) {
    dirread.held_nrec = ntaken;
    lib_ams::UnreadMsg();
    lib_ams::cd_poll_read_Remove(lane);
    lib_x2cli::c_shm_held_Insert(lane);
}

// The txn delivered a run of records by reference into its board: walk the run and
// deliver each record to the app.  A reference that does not resolve (the board
// unmapped, or a chunk reused under this reader) is counted and its remainder
// dropped, and the read is posted again from its head, because a top-up keeps the
// txn's head.  A hold of the input (ReadHoldApply) stops the walk between records
// (DirreadHoldLane); the records the app took before it are skipped when the message
// comes again.  Return whether the message was consumed, false when the hold stopped it.
static bool DirreadRef(lib_ams::FShm &lane, x2::ReadrefMsg &msg) {
    lib_x2cli::FDirread *dirread = lib_x2cli::ind_dirread_Find(msg.request_id);
    bool held = false;
    if (dirread) {
        u8 *bytes = lib_ams::BoardSpan(lane, msg.offset, msg.nbyte);
        algo::memptr span(bytes, bytes ? i64(msg.nbyte) : 0);
        bool ok = span.elems != NULL;
        u32 skip = dirread->held_nrec;
        u32 i = 0;
        // each turn takes the run's next record, or finds the hold standing before it
        while (ok && !held && i < msg.nrecord && lib_x2cli::ind_dirread_Find(msg.request_id)) {
            held = i >= skip && lib_x2cli::_db.read_held;
            x2::Txnmsg *txnmsg = held ? NULL : DirreadNext(span);
            ok = held || txnmsg != NULL;
            if (txnmsg && i >= skip) {
                DirreadRecord(*dirread, *txnmsg);
            }
            i += held ? 0 : 1;
        }
        bool open = lib_x2cli::ind_dirread_Find(msg.request_id) != NULL;
        if (held) {
            DirreadHoldLane(lane, *dirread, i);
        } else if (open) {
            dirread->held_nrec = 0;
            dirread->nbyte += msg.nbyte;
        }
        if (open && !held && !ok) {
            lib_x2cli::_db.trace.n_dirread_badref++;
            DirreadOwe(*dirread, x2::ReadreqOp(x2_ReadreqOp_begin));
        } else if (open && !held) {
            lib_x2cli::DirreadTopup(*dirread);
        }
    }
    return !held;
}

// The txn delivered a batch of records packed into one response: deliver each record
// to the app.  A hold of the input may stop the batch between records, as it stops a
// run of references (DirreadRef).  Return whether the message was consumed.
static bool DirreadResp(lib_ams::FShm &lane, x2::ReadrespMsg &msg) {
    lib_x2cli::FDirread *dirread = lib_x2cli::ind_dirread_Find(msg.request_id);
    bool held = false;
    if (dirread) {
        u32 skip = dirread->held_nrec;
        u32 i = 0;
        ind_beg(x2::ReadrespMsg_record_curs, hdr, msg) {
            bool open = lib_x2cli::ind_dirread_Find(msg.request_id) != NULL;
            held = held || (open && i >= skip && lib_x2cli::_db.read_held);
            x2::Txnmsg *txnmsg = open && !held && i >= skip ? x2::Txnmsg_Castdown(hdr) : NULL;
            if (txnmsg) {
                DirreadRecord(*dirread, *txnmsg);
            }
            i += held ? 0 : 1;
        }ind_end;
        bool open = lib_x2cli::ind_dirread_Find(msg.request_id) != NULL;
        if (held) {
            DirreadHoldLane(lane, *dirread, i);
        } else if (open) {
            dirread->held_nrec = 0;
            dirread->nbyte += msg.length;
            lib_x2cli::DirreadTopup(*dirread);
        }
    }
    return !held;
}

// The txn reports that positions [beg,end) of a direct read's stream are gone,
// because retention freed them on every holder.  The app sees the gap through the
// record dispatch, so its output can account for the positions, and the read goes on
// at END; a read whose range the gap finishes ends.  A gap covering the read's
// position answers the latest begin (DirreadAnswer).  A gap below or past the
// position changes nothing.
static void DirreadGap(x2::GapMsg &msg) {
    lib_x2cli::FDirread *dirread = lib_x2cli::ind_dirread_Find(msg.request_id);
    if (dirread && msg.beg <= dirread->next_seq && dirread->next_seq < msg.end) {
        DirreadAnswer(*dirread);
        lib_x2cli::In_Dispatch(Castbase(msg));
        lib_x2cli::AppTell(Castbase(msg));
        DirreadAdvance(*dirread, msg.end.value);
    }
}

// Open a fresh response window for DIRREAD once it has consumed half the last, so the
// txn holds unspent credit.  A held read (ReadHoldApply) gets no fresh window,
// which stops its records at the txn; the release tops it up.
void lib_x2cli::DirreadTopup(lib_x2cli::FDirread &dirread) {
    if (dirread.next_seq < dirread.end_seq && dirread.nbyte >= dirread.respwindow / 2) {
        DirreadOwe(dirread, x2::ReadreqOp(x2_ReadreqOp_setlimit));
    }
}

// Count one delivery that LANE carried to this client for the direct read REQUEST_ID:
// NBYTE bytes charged to the shm channel keyed KEY.  A delivery charged to no channel
// (KEY 0) claims the channel of the read's partition, with a window of half the ring,
// as a module's lane reader does (lib_x2::DeliveryRead).
// The channel paces a read by the bytes its records weigh.  A reference is 64 bytes
// of lane for a record of any size, so the lane's own room would park the txn for
// seconds behind a stretch of references while the reader kept reading.
static void DirreadDeliveryRead(lib_ams::FShm &lane, u64 key, u64 nbyte, x2::RequestId request_id) {
    lib_ams::ChannelReadKey(lane, key, nbyte);
    lib_x2cli::FDirread *dirread = key == 0 ? lib_x2cli::ind_dirread_Find(request_id) : NULL;
    lib_ams::FChannel *channel = dirread && x2::PartPresentQ(dirread->stream_id) ? lib_ams::ChannelOpen(lane, x2::PartOf(dirread->stream_id).value) : NULL;
    if (channel && !lib_ams::ChannelClaimedQ(*channel)) {
        lib_ams::ChannelSetWindow(*channel, (lane.offset_mask + 1) / 2);
    }
}

// A delivery lane LANE handed this client one message MSG: a run of records by
// reference, a batch of copies, a gap, a reissue, or a boost on one of this process's
// metrics.  A delivery is counted on the shm channel it names once it is consumed, and
// the first one claims the read's partition channel (DirreadDeliveryRead); a delivery
// a hold of the input stopped is counted when the lane offers it again.  Bound per lane
// as its lib_ams hook, so a response reaches here the moment the txn writes it.
void lib_x2cli::DirreadRecv(lib_ams::FShm &lane, ams::MsgHeader &msg) {
    if (x2::ReadrefMsg *ref = x2::ReadrefMsg_Castdown(msg)) {
        if (DirreadRef(lane, *ref)) {
            DirreadDeliveryRead(lane, ref->channel, ref->length + u64(ref->nbyte), ref->request_id);
        }
    } else if (x2::ReadrespMsg *resp = x2::ReadrespMsg_Castdown(msg)) {
        if (DirreadResp(lane, *resp)) {
            DirreadDeliveryRead(lane, resp->channel, resp->length, resp->request_id);
        }
    } else if (x2::GapMsg *gap = x2::GapMsg_Castdown(msg)) {
        DirreadGap(*gap);
    } else if (x2::ReissueMsg *reissue = x2::ReissueMsg_Castdown(msg)) {
        // the txn no longer serves the read: its partition moved, or the read reached a txn that
        // does not handle it.  Post it again from where it stands at the txn the reissue names,
        // with the placement it gives (x2.FetchFlags.placed); a reissue for an older begin is stale.
        lib_x2cli::FDirread *dirread = lib_x2cli::ind_dirread_Find(reissue->request_id);
        if (dirread && reissue->nbegin == dirread->nbegin) {
            lib_x2cli::DirreadRebind(*dirread, i32(reissue->txnidx), reissue->placed);
            DirreadOwe(*dirread, x2::ReadreqOp(x2_ReadreqOp_begin));
        }
    } else if (x2::BoostMetricMsg *boost = x2::BoostMetricMsg_Castdown(msg)) {
        lib_ams::ApplyBoostMsg(*boost);
    }
}
