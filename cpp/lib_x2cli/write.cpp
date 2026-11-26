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
// Source: cpp/lib_x2cli/write.cpp
//
// A writer: one open of a stream for writing.  Its answer names the write handle
// and the position the next publish takes, and lib_x2cli opens the stream again on
// another gateway or after a lost connection, answering with a new handle.  A
// publish is formatted into the connection's out-buffer (PublishOut), so it costs
// a copy and no system call; the main loop sends the buffer.  A publish must wait
// in three cases, each ended by an event the loop sees: the stream is not open on
// a logged-in session yet (the open's answer ends it); the gateway's pubcredit for
// the partition is spent (its grant ends it); and the out-buffers hold the
// high-water mark (the outflow that drains them ends it).  A client whose caller
// waits in the main loop (pyx2) waits itself and calls PublishOut.  A client whose
// caller never waits (napix2) holds each publish in the writer (PublishHold), and
// the drain step sends it when the three allow.
// The record formats a publish takes (FmtRaw, FmtJson, FmtKeyed, and a framed
// message that MsgFrameQ checks in place) are the ones a checkpoint reader emits,
// too.

#include "include/algo.h"
#include "include/lib_x2cli.h"
#include "include/lib_prot.h"


// Send a sync on WRITE's stream: the gateway answers once every publish this
// connection made on the stream has reached its txn, with the stream's eof.  The
// sync goes out on the connection that carries the stream; while there is none,
// the re-open answer sends it again (WriteOpenAnswer).
void lib_x2cli::WriteSync(lib_x2cli::FWrite &write) {
    write.sync_wait = true;
    if (lib_x2cli::FConn *conn = lib_x2cli::StreamConn(write.next_id.stream_id)) {
        algo::ByteAry &buf = lib_x2cli::_db.msgbuf;
        (void)lib_x2cli::UGSyncMsg_FmtByteAry(buf, write.next_id.stream_id);
        lib_x2cli::SendMsg(*conn, ary_Getary(buf));
    }
}

// Fail WRITE with TEXT: its open was refused, a publish was rejected, or the
// gateway closed the stream.  Every later publish raises TEXT, and what the writer
// holds stays unsent: it leaves the drain lists.  A writer its client dropped
// (release_drained) goes to zd_write_drop, whose step releases it, since the
// caller still reads WRITE.
void lib_x2cli::WriteFail(lib_x2cli::FWrite &write, algo::strptr text) {
    if (write.state != lib_x2cli_WriteStage_failed) {
        write.state = lib_x2cli::WriteStage(lib_x2cli_WriteStage_failed);
        lib_x2cli::WaitDueWrite(write);
        write.err = text;
    }
    lib_x2cli::WriteUnstall(write);
    lib_x2cli::zd_write_held_Remove(write);
    if (write.release_drained) {
        lib_x2cli::zd_write_drop_Insert(write);
    }
    lib_x2cli::Wake();
}

// An answer MSG to the open of WRITE.  The first names the stream, its write
// handle and the position the first publish takes.  A later one is the library
// opening the stream again, with a new handle, and publishing goes on there.  An
// append writer numbers its own records, so an answer whose eof stands below the
// next position means records it published into the outage reached no
// sequencer: the stream would read as whole and hold a hole, so the writer fails.
// A sync that was out is sent again, since its answer went with the old session.
void lib_x2cli::WriteOpenAnswer(lib_x2cli::FWrite &write, x2::GUOpenStreamResponseMsg &msg) {
    x2::StreamId stream_id = lib_x2prot::StripEphemeralId(msg.stream_id);
    if (write.state == lib_x2cli_WriteStage_opening) {
        write.stream_id = stream_id;
        write.name = name_Getary(msg);
        write.next_id = x2::SeqmsgId(msg.stream_id, algo::SeqType(msg.end_seq));
        if (lib_x2cli::ind_write_stream_InsertMaybe(write)) {
            write.state = lib_x2cli::WriteStage(lib_x2cli_WriteStage_open);
            lib_x2cli::WaitDueWrite(write);
        } else {
            lib_x2cli::WriteFail(write, tempstr() << "stream " << write.name << " is written by another writer of this process"); // ignore:cmd_splice
        }
    } else if (write.state == lib_x2cli_WriteStage_open && stream_id == write.stream_id) {
        if (write.mode == x2_Openmode_append && msg.end_seq < write.next_id.seq.value) {
            lib_x2cli::WriteFail(write, tempstr() << "records published into the outage reached no sequencer"
                                 << Keyval("held", msg.end_seq) << Keyval("sent", write.next_id.seq.value));
        }
        write.next_id = x2::SeqmsgId(msg.stream_id, algo::SeqType(msg.end_seq));
        if (write.sync_wait) {
            lib_x2cli::WriteSync(write);
        }
    }
    if (write.state != lib_x2cli_WriteStage_failed) {
        lib_x2cli::WriteWake(write);
    }
    lib_x2cli::Wake();
}

// The open of WRITE ended, with RETCODE and TEXT when the gateway refused it.  An
// open that answered with no stream fails the writer.
void lib_x2cli::WriteOpenEnd(lib_x2cli::FWrite &write, i32 retcode, algo::strptr text) {
    if (retcode != 0) {
        lib_x2cli::WriteFail(write, text);
    } else if (write.state == lib_x2cli_WriteStage_opening) {
        lib_x2cli::WriteFail(write, "no stream matches the path");
    }
}

// The connection CONN dropped.  An acked publish that went out on it gets no
// answer now, so every acked writer whose stream rides CONN moves the answers it
// still waits for to nlost.  A writer whose stream rides another connection
// keeps them, since that connection still answers.  The library reports the
// drop of the control and pinned connections alone, so a writer on a placement
// connection that drops keeps its pending answers, and the app judges them by
// a deadline of its own, as pyx2bench does.
void lib_x2cli::WriteDisconnect(lib_x2cli::FConn &conn) {
    ind_beg(lib_x2cli::_db_zd_write_ack_curs, write, lib_x2cli::_db) {
        lib_x2cli::FOpenstream *os = lib_x2cli::ind_openstream_Find(write.stream_id);
        if (os && os->p_gw && os->p_gw->p_conn == &conn) {
            write.nlost += write.npending;
            write.npending = 0;
        }
    }ind_end;
    lib_x2cli::Wake();
}

// Release WRITE: end its open, which closes the stream on the gateway, and delete
// it.  A wait on WRITE loses its writer and fails, except a flush wait whose sync
// the gateway answered (FWait.flushed).  Records already in an out-buffer still go
// out; publishes the writer holds are dropped (WriteDrop keeps them).
void lib_x2cli::WriteRelease(lib_x2cli::FWrite &write) {
    while (lib_x2cli::FWait *wait = lib_x2cli::zd_wait_First(write)) {
        lib_x2cli::zd_wait_Remove(write, *wait);
        wait->flushed = wait->kind == lib_x2cli_WaitKind_flush && write.nsync_done >= wait->nsync;
        wait->p_write = NULL;
        lib_x2cli::WaitDue(*wait);
    }
    lib_x2cli::CloseOpen(write.open_req);
    lib_x2cli::write_Delete(write);
}

// -----------------------------------------------------------------------------

// Open PATH for publishing and return its writer.  MODE is lane, where many
// writers publish and the partition appender merges them, or append, where this
// writer numbers its records and the gateway drops a repeat, so a producer that
// publishes a record twice stores it once.  ACK sends each publish as a UGPubMsg,
// which the gateway answers with a GUAckMsg once the appender has placed it, and
// the writer counts the answers (nack, npending, nlost).  An acked publish carries
// no position, so ACK takes the lane mode alone.  The open goes out at once; the
// first publish waits for its answer.  Throw with the reason when MODE is wrong.
lib_x2cli::FWrite &lib_x2cli::WriteOpen(algo::strptr path, algo::strptr mode, bool ack) {
    x2::Openmode openmode;
    bool ok = value_SetStrptrMaybe(openmode, mode)
        && (openmode.value == x2_Openmode_lane || openmode.value == x2_Openmode_append);
    vrfy(ok, tempstr() << "bad mode " << mode << "; a writer opens in lane or append mode");
    vrfy(!ack || openmode.value == x2_Openmode_lane, "an acked publish carries no position, so an acked writer opens in lane mode");
    lib_x2cli::FWrite &write = lib_x2cli::write_Alloc();
    write.open_req = lib_x2cli::NextAppRequestId();
    write.mode = openmode;
    write.name = path;
    write.ack = ack;
    tempstr err;
    try {
        vrfy(lib_x2cli::write_XrefMaybe(write), algo_lib::_db.errtext);
        lib_x2cli::OpenStream(write.open_req, openmode, 'A', path);
    } catch (algo_lib::ErrorX &x) {
        err << x;
    }
    if (ch_N(err) > 0) {
        lib_x2cli::write_Delete(write);
    }
    vrfy(ch_N(err) == 0, err);
    return write;
}

// Return the connection that carries WRITE's stream while the stream is open on a
// logged-in session, else NULL: the open has not answered, the session is gone,
// or the writer failed.
lib_x2cli::FConn *lib_x2cli::WriteConn(lib_x2cli::FWrite &write) {
    return write.state == lib_x2cli_WriteStage_open ? lib_x2cli::StreamConn(write.next_id.stream_id) : NULL;
}

// Return the bytes a publish of MSG on WRITE puts in the out-buffer, the measure
// the gateway's pubcredit counts.
i64 lib_x2cli::PublishBytes(lib_x2cli::FWrite &write, ams::MsgHeader &msg) {
    return (write.ack ? ssizeof(x2::UGPubMsg) : ssizeof(x2::Seqmsg)) + msg.length;
}

// Format MSG into the out-buffer of CONN as WRITE's next record: a Seqmsg at the
// writer's next position, or on an acked writer a UGPubMsg, which owes an answer
// (npending).  The caller has checked the pubcredit (lib_x2cli::PubRoomQ); the
// main loop sends the buffer.
void lib_x2cli::PublishOut(lib_x2cli::FWrite &write, lib_x2cli::FConn &conn, ams::MsgHeader &msg) {
    if (write.ack) {
        ary_RemoveAll(write.scratch);
        x2::UGPubMsg_FmtAlloc(ary_GetAlloc(write.scratch), lib_ams::_db.proc_id, lib_x2cli::NextAppRequestId(), write.next_id.stream_id
                              , algo::CurrUnTime(), algo::memptr((u8*)&msg, i64(msg.length)));
        write.npending += lib_x2cli::PubWrite(conn, write.next_id.stream_id, ary_Getary(write.scratch)) ? 1 : 0;
    } else {
        lib_x2cli::PublishSeqmsg(conn, write.scratch, lib_x2cli::Postincr(write.next_id), &msg);
    }
}

// -----------------------------------------------------------------------------

// Format BYTES in BUF as a raw message, which a reader gets back as the record's
// data, and return the message, or NULL when it is too large for one frame.
ams::MsgHeader *lib_x2cli::FmtRaw(algo::ByteAry &buf, algo::strptr bytes) {
    x2::RawMsg *raw = lib_x2cli::RawMsg_FmtByteAry(buf, algo::strptr_ToMemptr(bytes));
    return raw ? &Castbase(*raw) : NULL;
}

// Format TEXT, one JSON value, in BUF as an x2 JSON message, whose members a
// reader reads by path, and return the message, or NULL when it is too large for
// one frame.
ams::MsgHeader *lib_x2cli::FmtJson(algo::ByteAry &buf, algo::strptr text) {
    x2::JsonMsg *json = lib_x2cli::JsonMsg_FmtByteAry(buf, algo::aryptr<char>((char*)text.elems, text.n_elems));
    return json ? &Castbase(*json) : NULL;
}

// Format VALUE under KEY in BUF as an x2 keyed record, as x2write -payload:keyval
// writes it, and return the record, or NULL when it is too large for one frame.
// The record sets the key whether or not it exists.  A keyed index over the
// stream serves the record by its key.
ams::MsgHeader *lib_x2cli::FmtKeyed(algo::ByteAry &buf, algo::strptr key, algo::strptr value) {
    x2::KeyedFlags flags;
    if_exists_Set(flags, true);
    if_not_exists_Set(flags, true);
    ary_RemoveAll(buf);
    x2::KeyedMsg *keyed = x2::AllocKeyedRecord(ary_GetAllocAppend(buf), algo::UnTime(), flags, key, value);
    return keyed ? &Castbase(*keyed) : NULL;
}

// Format in BUF the x2 keyed record that deletes KEY, a tombstone that a keyed
// index over the stream reads as the key's removal, and return it, or NULL when
// it is too large for one frame.
ams::MsgHeader *lib_x2cli::FmtKeyedDel(algo::ByteAry &buf, algo::strptr key) {
    x2::KeyedFlags flags;
    del_Set(flags, true);
    ary_RemoveAll(buf);
    x2::KeyedMsg *keyed = x2::AllocKeyedRecord(ary_GetAllocAppend(buf), algo::UnTime(), flags, key, algo::strptr());
    return keyed ? &Castbase(*keyed) : NULL;
}

// Return true when BYTES are one whole framed x2 message: a header whose length
// is the size of BYTES.  A publish then copies the message once, into the
// out-buffer.
bool lib_x2cli::MsgFrameQ(algo::strptr bytes) {
    return bytes.n_elems >= ssizeof(ams::MsgHeader) && i64(((ams::MsgHeader*)bytes.elems)->length) == i64(bytes.n_elems);
}

// -----------------------------------------------------------------------------

// Return the bytes the out-buffers, and a writer's held publishes, may hold before
// a publish waits: a caller that waits in the loop waits above it, and a caller
// that never waits is told to wait for room.  It is FDb.high_water, 1 MB unless the
// client raised it before it connected.
i64 lib_x2cli::GetHighWater() {
    return lib_x2cli::_db.high_water;
}

// Return true while WRITE holds publishes or owes a flush its sync.
bool lib_x2cli::WriteOwesQ(lib_x2cli::FWrite &write) {
    return lib_x2cli::HeldBytes(write) > 0 || write.nflush > write.nsync_sent || write.sync_wait;
}

// Return true while any writer holds publishes or owes a flush: a client whose
// caller never waits keeps its process alive until they went out.
bool lib_x2cli::WriteBusyQ() {
    return !lib_x2cli::zd_write_held_EmptyQ() || !lib_x2cli::zd_write_stalled_EmptyQ();
}

// The client dropped WRITE: release it now when it owes nothing, else once the
// drain step has sent what it holds and its flush's sync (release_drained).  A
// failed writer, or one whose connection ended, releases now.  Inside a checkpoint
// callback, which runs inside a step, the drop waits until the callback returned
// (zd_write_drop).
void lib_x2cli::WriteDrop(lib_x2cli::FWrite &write) {
    bool owes = lib_x2cli::WriteOwesQ(write) && write.state != lib_x2cli_WriteStage_failed && !lib_x2cli::_db.ended;
    if (lib_x2cli::_db.in_ckptcall) {
        lib_x2cli::zd_write_drop_Insert(write);
    } else if (owes) {
        write.release_drained = true;
    } else {
        lib_x2cli::WriteRelease(write);
    }
}

// Return the bytes WRITE holds that have not gone out yet.
i64 lib_x2cli::HeldBytes(lib_x2cli::FWrite &write) {
    return ary_N(write.held) - write.held_beg;
}

// Hold MSG as WRITE's next publish, for a client whose caller never waits: the
// drain step sends it once the stream is open, the pubcredit admits it and the
// out-buffers have room.  Each held publish is padded to 8 bytes, so the next
// header is aligned.
void lib_x2cli::PublishHold(lib_x2cli::FWrite &write, ams::MsgHeader &msg) {
    i64 len = i64(msg.length);
    algo::aryptr<u8> room = ary_AllocN(write.held, (len + 7) & ~i64(7));
    memcpy(room.elems, &msg, size_t(len));
    lib_x2cli::zd_write_held_Insert(write);
}

// Ask WRITE's caller to be told once every publish made so far reached the
// cluster: the drain step sends a sync after the held publishes, and the answer to
// it ends the flush.  Return the sync the caller waits for (FWait.nsync).
u64 lib_x2cli::FlushStart(lib_x2cli::FWrite &write) {
    write.nflush = write.nsync_sent + 1;
    lib_x2cli::zd_write_held_Insert(write);
    return write.nflush;
}

// Put WRITE back on the drain list, off the stall lists, once the event it waited
// for came (its open answered, its sync answered, its grant rose, room came, a
// login).  The cost is one step.
void lib_x2cli::WriteWake(lib_x2cli::FWrite &write) {
    lib_x2cli::WriteUnstall(write);
    lib_x2cli::zd_write_held_Insert(write);
}

// Take WRITE off zd_write_stalled and off the list of the event it waits for.
void lib_x2cli::WriteUnstall(lib_x2cli::FWrite &write) {
    lib_x2cli::zd_write_stalled_Remove(write);
    lib_x2cli::zd_write_room_Remove(write);
    lib_x2cli::zd_write_noconn_Remove(write);
    if (write.p_credit) {
        lib_x2cli::zd_write_credit_Remove(*write.p_credit, write);
        write.p_credit = NULL;
    }
}

// The gateways of stream OS changed (StreamOn, StreamOff): once OS is settled on
// one connection again, wake its writer that stalled for lack of one.
void lib_x2cli::WriteSettleWake(lib_x2cli::FOpenstream &os) {
    lib_x2cli::FWrite *write = lib_x2cli::ind_write_stream_Find(lib_x2prot::StripEphemeralId(os.stream_id));
    if (write && lib_x2cli::zd_write_noconn_InLlistQ(*write) && lib_x2cli::StreamSettledQ(os)) {
        lib_x2cli::WriteWake(*write);
    }
}

// The grant PUBCREDIT rose, or its connection retires: wake each writer stalled on
// it.  The cost is one step per such writer.
void lib_x2cli::WriteWakeCredit(lib_x2cli::FPubcredit &pubcredit) {
    while (lib_x2cli::FWrite *write = lib_x2cli::zd_write_credit_First(pubcredit)) {
        lib_x2cli::WriteWake(*write);
    }
}

// The out-buffers drained: when they hold less than the high-water mark, wake each
// writer and mark each room wait that waits for room, all of which go on.
void lib_x2cli::WriteWakeRoom() {
    if (lib_x2cli::OutRoomQ()) {
        while (lib_x2cli::FWrite *write = lib_x2cli::zd_write_room_First()) {
            lib_x2cli::WriteWake(*write);
        }
        lib_x2cli::WaitDueRoom();
    }
}

// A connection logged in: wake each writer whose stream had no connection.  It runs
// once per login, and the cost is one step per such writer.
void lib_x2cli::WriteWakeNoconn() {
    while (lib_x2cli::FWrite *write = lib_x2cli::zd_write_noconn_First()) {
        lib_x2cli::WriteWake(*write);
    }
}

// Move the publishes WRITE still holds to the front of held, once the sent ones
// fill half of it, so a writer that is never empty holds what it owes and no more.
static void HeldCompact(lib_x2cli::FWrite &write) {
    i64 n = lib_x2cli::HeldBytes(write);
    if (write.held_beg > 0 && write.held_beg >= n) {
        memmove(write.held.ary_elems, write.held.ary_elems + write.held_beg, size_t(n));
        write.held.ary_n = n;
        write.held_beg = 0;
    }
}

// Put WRITE, which owes work the drain step could not send, on zd_write_stalled
// and on the list of the event that lets it go on: no connection for its stream
// (zd_write_noconn, a login or its open answer), the grant of its partition on
// CONN (FPubcredit.zd_write_credit, the next grant), or room in the out-buffers
// (zd_write_room, an outflow with room).  A writer that holds nothing waits for
// the answer to its sync, which wakes it alone.
static void WriteStall(lib_x2cli::FWrite &write, lib_x2cli::FConn *conn) {
    lib_x2cli::zd_write_stalled_Insert(write);
    bool held = lib_x2cli::HeldBytes(write) > 0;
    lib_x2cli::FPubcredit *pubcredit = NULL;
    if (conn && held) {
        ams::MsgHeader &msg = *(ams::MsgHeader*)(write.held.ary_elems + write.held_beg);
        bool credit = lib_x2cli::PubRoomQ(*conn, write.next_id.stream_id, u64(lib_x2cli::PublishBytes(write, msg)));
        pubcredit = credit ? NULL : lib_x2cli::PubcreditFind(*conn, write.next_id.stream_id);
    }
    if (!conn) {
        lib_x2cli::zd_write_noconn_Insert(write);
    } else if (pubcredit) {
        write.p_credit = pubcredit;
        lib_x2cli::zd_write_credit_Insert(*pubcredit, write);
    } else if (held) {
        lib_x2cli::zd_write_room_Insert(write);
    }
}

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
void lib_x2cli::zd_write_held_Step() {
    lib_x2cli::FWrite &write = *lib_x2cli::zd_write_held_First();
    lib_x2cli::FConn *conn = lib_x2cli::WriteConn(write);
    bool go = conn != NULL;
    while (go && lib_x2cli::HeldBytes(write) > 0) {
        ams::MsgHeader &msg = *(ams::MsgHeader*)(write.held.ary_elems + write.held_beg);
        bool credit = lib_x2cli::PubRoomQ(*conn, write.next_id.stream_id, u64(lib_x2cli::PublishBytes(write, msg)));
        go = credit && lib_x2cli::OutRoomQ();
        if (go) {
            lib_x2cli::PublishOut(write, *conn, msg);
            write.held_beg += (i64(msg.length) + 7) & ~i64(7);
        } else if (!credit) {
            lib_x2cli::PubStall(*conn, write.next_id.stream_id);
        }
    }
    HeldCompact(write);
    if (conn && lib_x2cli::HeldBytes(write) == 0 && write.nflush > write.nsync_sent && !write.sync_wait) {
        write.nsync_sent = write.nflush;
        lib_x2cli::WriteSync(write);
    }
    lib_x2cli::zd_write_held_Remove(write);
    bool owes = lib_x2cli::WriteOwesQ(write);
    if (owes && (lib_x2cli::HeldBytes(write) > 0 || write.nflush > write.nsync_sent)) {
        WriteStall(write, conn);
    }
    lib_x2cli::WaitDueWrite(write);
    if (!owes && write.release_drained) {
        lib_x2cli::WriteRelease(write);
    }
}

// Inline step, which runs in each pass while zd_write_drop is not empty; WriteDrop
// arms it inside a checkpoint callback, and WriteFail for a dropped writer.  Drop
// the first writer on the list as WriteDrop does outside a callback.
void lib_x2cli::zd_write_drop_Step() {
    lib_x2cli::FWrite &write = *lib_x2cli::zd_write_drop_First();
    lib_x2cli::zd_write_drop_Remove(write);
    lib_x2cli::WriteDrop(write);
}
