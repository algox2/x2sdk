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
// Source: cpp/lib_x2cli/read.cpp
//
// A read: one open of a stream spec, name[@range] as x2read takes it, and one
// fetch per stream the open answers with.  lib_x2cli carries both across a lost
// connection, so a read sees each message once however often its stream moved.
// A read of a key address asks each stream's index in place of the fetch; the
// address picks the query (ReadstreamQuery), and the read ends at its last answer.
// Each message a read receives is copied once, into the read's current batch: an
// Entry saying where the message sits, followed by the message.  The client takes
// the batch whole, and the read starts a new one.

#include "include/algo.h"
#include "include/lib_x2cli.h"


// Compile INC, a reader's -inc regx, into REGX: SQL-style, matched anywhere in the text a
// record prints.  Return false when INC does not compile, so the reader refuses it.
bool lib_x2cli::IncRegxReadMaybe(algo_lib::Regx &regx, algo::strptr inc) {
    algo_lib::Regx_ReadSql(regx, inc, false);
    return valid_Get(regx.flags);
}

// The remedy a reader prints when IncRegxReadMaybe refuses its -inc regx.
algo::strptr lib_x2cli::IncRegxRemedy() {
    return "-inc is an SQL-style regx: % any run of characters, _ any one, \\d \\w \\s a digit, word or space, \\ before any other character makes it literal; close each ( and [";
}

// Append MSG to BATCH, as the message at position SEQ of STREAM_ID, at PART_SEQ
// of its partition, sequenced at SEQ_TIME and produced at EVENT_TIME, one of the
// NMSG messages of the record that carried it.  The entry is padded to 8 bytes
// so the next one is aligned.
void lib_x2cli::AppendEntry(lib_x2cli::FBatch &batch, x2::StreamId stream_id, u64 seq, u64 part_seq, algo::UnTime seq_time, algo::UnTime event_time, ams::MsgHeader &msg, u32 nmsg DFLTVAL(1)) {
    u32 len = msg.length;
    u32 off = u32(ary_N(batch.buf));
    algo::aryptr<u8> dst = ary_AllocN(batch.buf, (ssizeof(lib_x2cli::Entry) + len + 7) & ~7);
    lib_x2cli::Entry &entry = *(lib_x2cli::Entry*)dst.elems;
    entry.stream_id = stream_id;
    entry.seq = seq;
    entry.part_seq = part_seq;
    entry.seq_time = seq_time;
    entry.event_time = event_time;
    entry.msglen = len;
    entry.nmsg = nmsg;
    memcpy(dst.elems + sizeof(lib_x2cli::Entry), &msg, len);
    off_Alloc(batch) = off;
}

// Return the entry at index IDX of BATCH, the layout AppendEntry writes.
lib_x2cli::Entry &lib_x2cli::GetEntry(lib_x2cli::FBatch &batch, u32 idx) {
    return *(lib_x2cli::Entry*)(batch.buf.ary_elems + lib_x2cli::off_qFind(batch, idx));
}

// Return the message ENTRY describes, which AppendEntry wrote right after it.
ams::MsgHeader &lib_x2cli::GetEntryMsg(lib_x2cli::Entry &entry) {
    return *(ams::MsgHeader*)((u8*)&entry + sizeof(lib_x2cli::Entry));
}

// Append MSG to the batch READ is filling, as AppendEntry describes it with
// STREAM_ID, SEQ, PART_SEQ, SEQ_TIME, EVENT_TIME and NMSG.  A read that took its
// last batch to its caller starts a new one.
void lib_x2cli::AppendMsg(lib_x2cli::FRead &read, x2::StreamId stream_id, u64 seq, u64 part_seq, algo::UnTime seq_time, algo::UnTime event_time, ams::MsgHeader &msg, u32 nmsg DFLTVAL(1)) {
    if (!read.p_batch) {
        read.p_batch = &lib_x2cli::batch_Alloc();
        (void)lib_x2cli::batch_XrefMaybe(*read.p_batch);
    }
    // cpp.facts: a byte sum over the reads' batches has no Count xref, and a walk would cost O(reads) per wait
    u64 before = u64(ary_N(read.p_batch->buf));
    lib_x2cli::AppendEntry(*read.p_batch, stream_id, seq, part_seq, seq_time, event_time, msg, nmsg);
    bool full = lib_x2cli::ReadFullQ();
    lib_x2cli::_db.untaken += u64(ary_N(read.p_batch->buf)) - before;
    lib_x2cli::WaitDueRead(read);
    if (!full && lib_x2cli::ReadFullQ()) {
        lib_x2cli::WaitDueAll();
    }
}

// Mark READ done once every stream it reads has reached the end of its range.
// A read the app hears through h_msg (tell) is owed its one end (zd_read_end).
void lib_x2cli::ReadDoneMaybe(lib_x2cli::FRead &read) {
    if (read.state == lib_x2cli_ReadStage_reading && lib_x2cli::zd_live_EmptyQ(read)) {
        read.state = lib_x2cli::ReadStage(lib_x2cli_ReadStage_done);
        lib_x2cli::WaitDueRead(read);
        if (read.tell && !read.end_told) {
            lib_x2cli::zd_read_end_Insert(read);
        }
    }
}

// Fail READ with TEXT because the gateway refused its open or a fetch for REASON, and
// keep REASON in read.reason, so the app tells a lasting refusal (Unauthorized) from a
// passing one.  The first failure of a read names it.
void lib_x2cli::ReadRefuse(lib_x2cli::FRead &read, x2::Reason reason, algo::strptr text) {
    if (read.state != lib_x2cli_ReadStage_failed) {
        read.reason = reason;
    }
    lib_x2cli::ReadFail(read, text);
}

// Mark READSTREAM done: its fetch reached the end of its range or ended.  It
// leaves the index of live fetches, so the stream is free for another read.
void lib_x2cli::ReadstreamDone(lib_x2cli::FReadstream &readstream) {
    readstream.done = true;
    lib_x2cli::ind_readstream_Remove(readstream);
    if (readstream.p_read) {
        lib_x2cli::zd_live_Remove(*readstream.p_read, readstream);
    }
}

// Fail READ with TEXT: the gateway refused it, and nothing more arrives for it.  A read
// the app hears through h_msg (tell) is owed its one end (zd_read_end).
void lib_x2cli::ReadFail(lib_x2cli::FRead &read, algo::strptr text) {
    if (read.state != lib_x2cli_ReadStage_failed) {
        read.state = lib_x2cli::ReadStage(lib_x2cli_ReadStage_failed);
        lib_x2cli::WaitDueRead(read);
        read.err = text;
    }
    if (read.tell && !read.end_told) {
        lib_x2cli::zd_read_end_Insert(read);
    }
    lib_x2cli::Wake();
}

// Inline step, which runs in each pass while zd_read_end is not empty: tell the app the
// one end of the first read on the list, a read it hears through h_msg (tell), under the
// read's open_req, with retcode 0 once the read took every answer and 1 when it failed:
// with the reason when the library failed it, and with no text when the gateway's error,
// which the app heard, refused it (FRead.refused).  The read leaves the list.
void lib_x2cli::zd_read_end_Step() {
    lib_x2cli::FRead &read = *lib_x2cli::zd_read_end_RemoveFirst();
    read.end_told = true;
    bool failed = read.state == lib_x2cli_ReadStage_failed;
    // a refusal the app heard from the gateway is not told twice
    algo::strptr text = failed && !read.refused ? algo::strptr(read.err) : algo::strptr();
    algo::ByteAry buf;
    x2::GUEndRequestMsg &end = *lib_x2cli::GUEndRequestMsg_FmtByteAry(buf, read.open_req, ams::ProcId(), failed ? 1 : 0, text);
    lib_x2cli::_db.read_telling = true;
    lib_x2cli::AppTell(Castbase(end));
    lib_x2cli::_db.read_telling = false;
}

// Set the window of a key's history that RANGE names, and return whether RANGE names
// one.  A range holding T is a time window (lib_x2prot::KeyTimeWindowMaybe) and sets TBEG
// and TEND; any other is a window of positions (lib_x2prot::KeyHistWindowMaybe) and sets
// LASTN, START and END.  The fields the range does not set are 0.
static bool KeyWindowMaybe(algo::strptr range, u64 &lastn, u64 &start, u64 &end, algo::UnTime &tbeg, algo::UnTime &tend) {
    lastn = 0;
    start = 0;
    end = 0;
    tbeg = algo::UnTime();
    tend = algo::UnTime();
    return algo::FindChar(range, 'T') >= 0
        ? lib_x2prot::KeyTimeWindowMaybe(range, tbeg, tend)
        : lib_x2prot::KeyHistWindowMaybe(range, lastn, start, end);
}

// True when KEYSPEC, the key part of an address, names one plain key of the keyed index,
// s[k]: no range, history, prefix or named index.  Several such addresses of one stream
// read together (ReadOpenList), and one key query looks them all up.
bool lib_x2cli::KeyPlainQ(x2::Keyspec &keyspec) {
    return keyspec.keyed && !keyspec.range && !keyspec.hist && !keyspec.prefix && ch_N(keyspec.index) == 0;
}

// Return why the address with key part KEYSPEC and position range RANGE, as
// lib_x2prot::SplitKeyAddr split it, cannot be read by key, or an empty string when a read
// takes it.  A key names no position, so a position range beside it is refused; a history
// window must be one KeyWindowMaybe reads; and a window beside a prefix must be the follow
// `@..`, since every other window names the history of one key.  A plain key longer than
// a key query's chunk (max_key_get_bytes) is refused too, since no chunk could carry it;
// the gateway may refuse a shorter one by its own bound, as Message_too_large, which fails
// the read.  An address that names no key is no key read, and is not judged here.
tempstr lib_x2cli::KeyAddrRefusal(x2::Keyspec &keyspec, algo::strptr range) {
    tempstr ret;
    u64 lastn = 0;
    u64 start = 0;
    u64 end = 0;
    algo::UnTime tbeg;
    algo::UnTime tend;
    if (!keyspec.keyed) {
        // a read of positions
    } else if (ch_N(range) > 0) {
        ret << "a key address takes no position range";
    } else if (lib_x2cli::KeyPlainQ(keyspec) && u32(ch_N(keyspec.beg)) + u32(sizeof(x2::Key)) > lib_x2cli::_db.max_key_get_bytes) {
        ret << "a key is longer than one key query carries (max_key_get_bytes)";
    } else if (keyspec.hist && !KeyWindowMaybe(keyspec.histrange, lastn, start, end, tbeg, tend)) {
        ret << "a key's history takes N, N..M, ..M, -N.., eof-1 or <time>..<time>";
    } else if (keyspec.hist && keyspec.prefix && !lib_x2prot::KeyFollowQ(keyspec)) {
        ret << "a history window names one key; a prefix reads each key's newest value, and @.. follows it";
    }
    return ret;
}

// Return the offset in KEY, packed x2.Key records, past the chunk of keys that starts at
// offset BEG: as many keys as one query carries, at most max_key_get of them in at most
// max_key_get_bytes.  The gateway refuses a query of more keys, and tears the connection
// down for a frame past its inbound cap.  A chunk holds one key at least, which
// KeyAddrRefusal bounded; BEG at the end of KEY returns BEG.
u32 lib_x2cli::KeyChunkEnd(algo::ByteAry &key, u32 beg) {
    u32 off = beg;
    u32 nkey = 0;
    bool full = false;
    while (off < u32(ary_N(key)) && !full) {
        ams::MsgHeader *hdr = (ams::MsgHeader*)(key.ary_elems + off);
        u32 next = off + hdr->length;
        full = nkey >= lib_x2cli::_db.max_key_get || (nkey > 0 && next - beg > lib_x2cli::_db.max_key_get_bytes);
        if (!full) {
            off = next;
            nkey++;
        }
    }
    return off;
}

// Send on CONN READSTREAM's key query that is due, under a new request id, and mark it out
// on CONN until its end arrives.  The address decides the message:
// - plain keys: x2.UGQueryKeyMsg with the chunk from key_beg (KeyChunkEnd); the committer
//   looks each key up, and a key that stands nowhere answers at once as a del-flagged
//   x2.KeyedMsg, one lookup whatever the stream holds;
// - a follow (`@..`, lib_x2prot::KeyFollowQ): x2.UGFollowKeyMsg, the newest record of the
//   key, or of each key under the prefix, then each newer one as it lands; the gateway
//   ends it only to refuse it;
// - a time window: x2.UGQueryIndexTimeMsg; any other window: x2.UGQueryIndexRecMsg, which
//   a 1.0 gateway answers too;
// - a key range, which a prefix and a key of a named index have become
//   (lib_x2prot::KeyAddrRange): x2.UGQueryRangeMsg for up to 256 keys of the index from
//   keyspec.beg up to keyspec.end, which a full page closes with the key the next page
//   starts at (ReqIn_GUQueryRecMsg).
static void ReadstreamQuery(lib_x2cli::FReadstream &readstream, lib_x2cli::FConn &conn) {
    x2::Keyspec &keyspec = readstream.keyspec;
    algo::ByteAry &key = readstream.p_read->key;
    lib_x2cli::ind_readstream_req_Remove(readstream);
    readstream.fetch_req = lib_x2cli::NextAppRequestId();
    (void)lib_x2cli::ind_readstream_req_InsertMaybe(readstream);
    readstream.more = false;
    algo::ByteAry &buf = lib_x2cli::_db.msgbuf;
    u64 lastn = 0;
    u64 start = 0;
    u64 end = 0;
    algo::UnTime tbeg;
    algo::UnTime tend;
    bool window = keyspec.hist && KeyWindowMaybe(keyspec.histrange, lastn, start, end, tbeg, tend);
    if (ary_N(key) > 0) {
        readstream.key_end = lib_x2cli::KeyChunkEnd(key, readstream.key_beg);
        algo::memptr chunk(key.ary_elems + readstream.key_beg, readstream.key_end - readstream.key_beg);
        (void)lib_x2cli::UGQueryKeyMsg_FmtByteAry(buf, readstream.fetch_req, readstream.stream_id, chunk);
    } else if (lib_x2prot::KeyFollowQ(keyspec)) {
        (void)lib_x2cli::UGFollowKeyMsg_FmtByteAry(buf, readstream.fetch_req, readstream.stream_id, keyspec.index, keyspec.prefix, false, keyspec.beg);
    } else if (window && (tbeg.value != 0 || tend.value != 0)) {
        (void)lib_x2cli::UGQueryIndexTimeMsg_FmtByteAry(buf, readstream.fetch_req, readstream.stream_id, keyspec.index, 0, 0, 0, false, 0, tbeg, tend, keyspec.beg);
    } else if (keyspec.hist) {
        (void)lib_x2cli::UGQueryIndexRecMsg_FmtByteAry(buf, readstream.fetch_req, readstream.stream_id, keyspec.index, 0, lastn, start, false, end, keyspec.beg);
    } else {
        algo::ByteAry bound;
        lib_x2cli::Key_FmtAppend(bound, keyspec.beg);
        lib_x2cli::Key_FmtAppend(bound, keyspec.end);
        (void)lib_x2cli::UGQueryRangeMsg_FmtByteAry(buf, readstream.fetch_req, readstream.stream_id, keyspec.index, 256, false, ary_Getary(bound));
    }
    lib_x2cli::SendMsg(conn, ary_Getary(buf));
    readstream.fetch_out = true;
    readstream.conn = conn.conn;
}

// Send READSTREAM's key query that is due on the connection that may carry it
// (lib_x2cli::ReadConn).  A stream that is not open for read where it is attached, or whose
// read re-open is out there, leaves the query owed: the stream's next answer there sends it
// (ReadFollow), whichever gateway the stream moved to.
static void ReadstreamQueryDue(lib_x2cli::FReadstream &readstream) {
    if (lib_x2cli::FConn *conn = lib_x2cli::ReadConn(readstream.stream_id)) {
        ReadstreamQuery(readstream, *conn);
    }
}

// True when READSTREAM, a stream of a key read, owes its key query a send: the read reads,
// and no query of the stream is out, ended or done.
static bool ReadstreamOwedQ(lib_x2cli::FReadstream &readstream) {
    return readstream.keyspec.keyed && !readstream.fetch_out && !readstream.done
        && readstream.p_read && readstream.p_read->state == lib_x2cli_ReadStage_reading;
}

// Abort READSTREAM's key query, out on the connection its conn names, with TEXT: send the
// abort there, and drop that gateway's records and ends of the query from now on
// (FDb.abort), until the abort's answer or the loss of that connection.  A query out on a
// connection that is gone has nothing to abort.
static void ReadstreamAbort(lib_x2cli::FReadstream &readstream, algo::strptr text) {
    lib_x2cli::FGw *gw = NULL;
    ind_beg(lib_x2cli::_db_zd_gw_curs, each, lib_x2cli::_db) {
        if (each.p_conn && each.p_conn->conn == readstream.conn) {
            gw = &each;
        }
    }ind_end;
    if (gw) {
        algo::ByteAry buf;
        lib_x2cli::UGEndRequestMsg_FmtByteAry(buf, readstream.fetch_req, text);
        lib_x2cli::SendMsg(*gw->p_conn, ary_Getary(buf));
        lib_x2cli::FAbort &abort = lib_x2cli::abort_Alloc();
        abort.request_id = readstream.fetch_req;
        abort.stream_id = readstream.stream_id;
        abort.p_gw = gw;
        if (!lib_x2cli::abort_XrefMaybe(abort)) {
            lib_x2cli::abort_Delete(abort);
        }
    }
}

// The connection named CONN was lost.  The key query of each read out on it is owed a
// send: at once when the stream is attached to a gateway still connected, or with the
// stream's next answer there (ReadFollow).  The answers of the page or the chunk out may
// arrive twice.
void lib_x2cli::ReadConnLost(algo::strptr conn) {
    ind_beg(lib_x2cli::_db_zd_read_curs, read, lib_x2cli::_db) {
        ind_beg(lib_x2cli::read_zd_readstream_curs, readstream, read) {
            if (readstream.keyspec.keyed && readstream.fetch_out && readstream.conn == conn) {
                readstream.fetch_out = false;
                readstream.conn = "";
                ReadstreamQueryDue(readstream);
            }
        }ind_end;
    }ind_end;
}

// Stream OS just answered on CONN, the connection of the gateway it is attached to, and
// no read re-open of it is out there.  The key query of each read of OS owed a send goes
// out on CONN.
// One stream carries one live read (ind_readstream), so the lookup is O(1).
void lib_x2cli::ReadFollow(lib_x2cli::FConn &conn, lib_x2cli::FOpenstream &os) {
    lib_x2cli::FReadstream *readstream = lib_x2cli::ind_readstream_Find(os.stream_id);
    if (readstream && ReadstreamOwedQ(*readstream)) {
        ReadstreamQuery(*readstream, conn);
    }
}

// Stream STREAM_ID will not open again: its read re-open was refused, or it was dropped.
// The one read of it (ind_readstream), when its key query is owed a send, fails with TEXT,
// so no caller waits on a query nothing sends.
void lib_x2cli::ReadStreamEnd(x2::StreamId stream_id, algo::strptr text) {
    lib_x2cli::FReadstream *readstream = lib_x2cli::ind_readstream_Find(stream_id);
    if (readstream && ReadstreamOwedQ(*readstream)) {
        lib_x2cli::FRead &read = *readstream->p_read;
        lib_x2cli::ReadstreamDone(*readstream);
        lib_x2cli::ReadFail(read, text);
    }
}

// Return the read whose key query REQUEST_ID is, or NULL: a tool that hears a read through
// h_msg (tell) finds the read an answer belongs to.
lib_x2cli::FRead *lib_x2cli::ReadOfQuery(x2::RequestId request_id) {
    lib_x2cli::FReadstream *readstream = lib_x2cli::ind_readstream_req_Find(request_id);
    return readstream ? readstream->p_read : NULL;
}

// An answer MSG to the open of READ: one stream the spec names.  The stream joins
// the read with the range the spec states, resolved against the positions the
// answer gives, or with the key part of its key address.  A stream the read
// already holds is the library re-opening it after a lost connection, which
// carries a fetch on (Fetch) and asks a lost key query again (ReadConnLost,
// ReadFollow).  A stream another read of this connector holds fails this one: the
// gateway labels records with their stream alone, so two reads of one stream on
// one session could not tell their records apart.
void lib_x2cli::ReadOpenAnswer(lib_x2cli::FRead &read, x2::GUOpenStreamResponseMsg &msg) {
    lib_x2cli::FReadstream *held = lib_x2cli::ind_readstream_Find(msg.stream_id);
    if (held && held->p_read != &read) {
        lib_x2cli::ReadFail(read, tempstr() << "stream " << name_Getary(msg) << " is read by another read of this process; read it once, or from another process");
    } else if (!held && read.state == lib_x2cli_ReadStage_opening) {
        i64 beg_seq = 0;
        i64 end_seq = 0;
        lib_x2prot::Msgrange_Resolve(read.range, i64(msg.end_seq), i64(msg.beg_seq), beg_seq, end_seq);
        if (msg.single) {
            beg_seq = i64(msg.beg_seq);
            end_seq = beg_seq + 1;
        }
        // a key read names keys, and no position for a fetch to read
        if (read.keyspec.keyed) {
            beg_seq = 0;
            end_seq = 0;
        }
        lib_x2cli::FReadstream &readstream = lib_x2cli::readstream_Alloc();
        readstream.stream_id = msg.stream_id;
        readstream.fetch_req = lib_x2cli::NextAppRequestId();
        readstream.name = name_Getary(msg);
        readstream.beg_seq = u64(beg_seq);
        readstream.end_seq = u64(end_seq);
        readstream.open_eof = msg.end_seq;
        readstream.keyspec = read.keyspec;
        // plain keys ride a key query; any other key part but a window reads a key range
        if (!lib_x2cli::KeyPlainQ(readstream.keyspec)) {
            lib_x2prot::KeyAddrRange(readstream.keyspec);
        }
        readstream.p_read = &read;
        vrfy(lib_x2cli::readstream_XrefMaybe(readstream), algo_lib::_db.errtext);
        lib_x2cli::ind_stream_GetOrCreate(msg.stream_id).name = name_Getary(msg);
    }
}

// Send the fetch of READSTREAM's range, from the position it reached to its end,
// under a new request id, and mark it out until its end arrives.  The library
// carries one read of a stream at a time, so a refusal fails the read.
static void ReadstreamFetch(lib_x2cli::FReadstream &readstream) {
    x2::FetchFlags flags;
    x2::acklevel_Set(flags, readstream.p_read->acklevel);
    lib_x2cli::ind_readstream_req_Remove(readstream);
    readstream.fetch_req = lib_x2cli::NextAppRequestId();
    (void)lib_x2cli::ind_readstream_req_InsertMaybe(readstream);
    readstream.fetch_out = lib_x2cli::Fetch(readstream.fetch_req, readstream.stream_id, readstream.beg_seq, readstream.end_seq, flags);
    if (!readstream.fetch_out) {
        lib_x2cli::ReadFail(*readstream.p_read, "the stream carries another read");
    }
}

// Start READSTREAM: send the first query of its key address, or the fetch of its
// range, or end it at once when that range is empty.
static void ReadstreamStart(lib_x2cli::FReadstream &readstream) {
    if (readstream.keyspec.keyed) {
        ReadstreamQueryDue(readstream);
    } else if (readstream.beg_seq < readstream.end_seq) {
        ReadstreamFetch(readstream);
    } else {
        lib_x2cli::ReadstreamDone(readstream);
    }
}

// The open of READ ended, with RETCODE and TEXT when the gateway refused it: every
// stream it answered with is known, so each one starts.  An open that matched no
// stream fails.
void lib_x2cli::ReadOpenEnd(lib_x2cli::FRead &read, i32 retcode, algo::strptr text) {
    if (retcode != 0) {
        lib_x2cli::ReadRefuse(read, x2::Reason(u16(retcode)), text);
    } else if (read.state == lib_x2cli_ReadStage_opening && lib_x2cli::zd_readstream_EmptyQ(read)) {
        lib_x2cli::ReadFail(read, "no stream matches the spec");
    } else if (read.state == lib_x2cli_ReadStage_opening) {
        read.state = lib_x2cli::ReadStage(lib_x2cli_ReadStage_reading);
        lib_x2cli::WaitDueRead(read);
        ind_beg(lib_x2cli::read_zd_readstream_curs, readstream, read) {
            ReadstreamStart(readstream);
        }ind_end;
        lib_x2cli::ReadDoneMaybe(read);
        lib_x2cli::Wake();
    }
}

// The fetch or key query of READSTREAM ended, with RETCODE and TEXT when the
// gateway refused it.  The gateway writes a request's records before its end, so
// every record it asked for has arrived.  A chunk of plain keys is followed by the
// next chunk, and a page that closed with a resume key by the next page, each on the
// connection of the gateway the stream is attached to now.  A range raised while the fetch was out
// (ReadExtend) is fetched on from there.  The request of a closed read was
// aborted, and its end means no record of it is still on the way, so the row goes.
void lib_x2cli::ReadFetchEnd(lib_x2cli::FReadstream &readstream, i32 retcode, algo::strptr text) {
    readstream.fetch_out = false;
    if (!readstream.p_read) {
        // the stream is free for a new read, which a caller may be waiting to open
        lib_x2cli::readstream_Delete(readstream);
        lib_x2cli::Wake();
    } else if (retcode != 0) {
        lib_x2cli::ReadstreamDone(readstream);
        lib_x2cli::ReadRefuse(*readstream.p_read, x2::Reason(u16(retcode)), text);
    } else if (readstream.keyspec.keyed && readstream.key_end < u32(ary_N(readstream.p_read->key)) && readstream.p_read->state == lib_x2cli_ReadStage_reading) {
        readstream.key_beg = readstream.key_end;
        ReadstreamQueryDue(readstream);
    } else if (readstream.more && readstream.p_read->state == lib_x2cli_ReadStage_reading) {
        ReadstreamQueryDue(readstream);
    } else if (readstream.beg_seq < readstream.end_seq && readstream.p_read->state == lib_x2cli_ReadStage_reading) {
        ReadstreamFetch(readstream);
    } else {
        lib_x2cli::ReadstreamDone(readstream);
        lib_x2cli::ReadDoneMaybe(*readstream.p_read);
        lib_x2cli::Wake();
    }
}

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
void lib_x2cli::ReadRelease(lib_x2cli::FRead &read) {
    while (lib_x2cli::FWait *wait = lib_x2cli::zd_wait_First(read)) {
        lib_x2cli::zd_wait_Remove(read, *wait);
        wait->p_read = NULL;
        lib_x2cli::WaitDue(*wait);
    }
    while (lib_x2cli::FReadstream *readstream = lib_x2cli::zd_readstream_First(read)) {
        lib_x2cli::zd_readstream_Remove(read, *readstream);
        lib_x2cli::zd_live_Remove(read, *readstream);
        bool out = !readstream->done && read.state == lib_x2cli_ReadStage_reading;
        if (readstream->keyspec.keyed && readstream->fetch_out) {
            ReadstreamAbort(*readstream, "reader closed");
        } else if (out && !readstream->keyspec.keyed) {
            (void)lib_x2cli::FetchAbort(readstream->fetch_req, "reader closed");
        }
        if (out && !readstream->keyspec.keyed) {
            readstream->p_read = NULL;
        } else {
            lib_x2cli::readstream_Delete(*readstream);
        }
    }
    if (!read.metric) {
        lib_x2cli::CloseOpen(read.open_req);
    }
    if (read.p_batch) {
        lib_x2cli::_db.untaken -= u64(ary_N(read.p_batch->buf));
        lib_x2cli::batch_Delete(*read.p_batch);
    }
    if (lib_x2cli::_db.c_msub == &read) {
        lib_x2cli::_db.c_msub = NULL;
    }
    lib_x2cli::read_Delete(read);
}


// -----------------------------------------------------------------------------

// Open a read of SPEC, name[@range] or a key address as x2read takes it, with the
// fetch asking for ACKLEVEL, and return it.  A bare name reads from the beginning
// and follows the stream, name@0..eof reads what the stream holds at the open and
// ends, name@eof.. follows new records only.  A name that matches several streams
// reads each.  SPEC may be a key address instead:
//
//   name[k]          the newest record of key k; a key that stands nowhere answers at
//                    once and adds no record
//   name[a]..[b]     the newest record of each key from a up to b, in key order;
//                    name[p%] each key that starts with p, name[] every key
//   name[k]@window   the history of key k: positions (N, N..M, ..M, -N.., eof-1) or
//                    a time window (<time>..<time>)
//   name[k]@..       a follow: the newest record, then each newer one as it lands;
//                    name[p%]@.. follows every key under p
//   name:index[...]  the same over a declared index, a dense index taking an id
//
// A key read ends at its last answer, and a follow never ends.  A key query that a lost
// connection took is asked again, so its answers may arrive twice.  The open goes out on
// the next pass of the main loop.  Throw with the reason when SPEC does not parse, or names
// a key part KeyAddrRefusal refuses.
lib_x2cli::FRead &lib_x2cli::ReadOpen(algo::strptr spec, u8 acklevel) {
    algo::cstring one(spec);
    return lib_x2cli::ReadOpenList(algo::aryptr<algo::cstring>(&one, 1), acklevel, false);
}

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
lib_x2cli::FRead &lib_x2cli::ReadOpenList(algo::aryptr<algo::cstring> specs, u8 acklevel, bool tell) {
    vrfy(specs.n_elems > 0, "a read takes one address at least");
    tempstr name;
    tempstr rangestr;
    x2::Keyspec keyspec;
    algo::ByteAry key;
    bool plain = true;
    for (int i = 0; i < specs.n_elems; i++) {
        tempstr name_i;
        tempstr range_i;
        x2::Keyspec keyspec_i;
        bool addr = lib_x2prot::SplitKeyAddr(specs[i], name_i, range_i, keyspec_i);
        vrfy(addr, tempstr() << "bad key address " << specs[i] << "; it takes name[key], name[key]@window, name[a]..[b], name[p%], name[] or name:index[...]");
        tempstr why(lib_x2cli::KeyAddrRefusal(keyspec_i, range_i));
        vrfy(ch_N(why) == 0, tempstr() << "bad key address " << specs[i] << "; " << why);
        vrfy(i == 0 || name_i == name, tempstr() << "bad key address " << specs[i] << "; the addresses of one read name one stream");
        plain = plain && lib_x2cli::KeyPlainQ(keyspec_i);
        if (i == 0) {
            name = name_i;
            rangestr = range_i;
            keyspec = keyspec_i;
        }
        bool repeat = false;
        for (u32 off = 0; plain && off < u32(ary_N(key)); off += ((ams::MsgHeader*)(key.ary_elems + off))->length) {
            x2::Key *asked = x2::Key_Castdown(*(ams::MsgHeader*)(key.ary_elems + off));
            repeat = repeat || (asked && algo::strptr(key_Getary(*asked)) == algo::strptr(keyspec_i.beg));
        }
        if (plain && !repeat) {
            lib_x2cli::Key_FmtAppend(key, keyspec_i.beg);
        }
    }
    vrfy(specs.n_elems == 1 || plain, "several addresses of one read name plain keys alone, s[k]");
    x2::Msgrange range;
    bool ok = ch_N(rangestr) == 0 || lib_x2prot::Msgrange_ParseStr(rangestr, range);
    if (ch_N(rangestr) == 0) {
        range.beg.symbol = x2_Seqexpr_symbol_open;
        range.follow = true;
        range.end.symbol = x2_Seqexpr_symbol_inf;
    }
    vrfy(ok, tempstr() << "bad range " << rangestr << "; it takes what x2read takes after @");
    lib_x2cli::FRead &read = lib_x2cli::read_Alloc();
    read.open_req = lib_x2cli::NextAppRequestId();
    read.range = range;
    read.keyspec = keyspec;
    read.acklevel = acklevel;
    read.tell = tell;
    if (plain && keyspec.keyed) {
        ary_Setary(read.key, ary_Getary(key));
    }
    tempstr err;
    try {
        vrfy(lib_x2cli::read_XrefMaybe(read), algo_lib::_db.errtext);
        lib_x2cli::OpenStream(read.open_req, x2::Openmode(x2_Openmode_read), 'A', name);
    } catch (algo_lib::ErrorX &x) {
        err << x;
    }
    if (ch_N(err) > 0) {
        lib_x2cli::read_Delete(read);
    }
    vrfy(ch_N(err) == 0, err);
    return read;
}

// Subscribe to the metrics whose names match REGX, from every node of the gateway
// set, coalesced to RATE reports a second, and return the read that receives the
// definitions and updates.  A process subscribes once; throw when it has.
lib_x2cli::FRead &lib_x2cli::MetricOpen(algo::strptr regx, u32 rate) {
    vrfy(!lib_x2cli::MsubQ(), "the process subscribed to metrics already; the subscription lasts for its life");
    lib_x2cli::FRead &read = lib_x2cli::read_Alloc();
    read.open_req = lib_x2cli::NextAppRequestId();
    read.metric = true;
    read.state = lib_x2cli::ReadStage(lib_x2cli_ReadStage_reading);
    tempstr err;
    try {
        vrfy(lib_x2cli::read_XrefMaybe(read), algo_lib::_db.errtext);
        lib_x2cli::SubscribeMetric(read.open_req, regx, rate);
    } catch (algo_lib::ErrorX &x) {
        err << x;
    }
    if (ch_N(err) > 0) {
        lib_x2cli::read_Delete(read);
    } else {
        lib_x2cli::_db.c_msub = &read;
    }
    vrfy(ch_N(err) == 0, err);
    return read;
}

// Return true when READ holds something for its caller: a batch, or its end.
bool lib_x2cli::ReadReadyQ(lib_x2cli::FRead &read) {
    return (read.p_batch && lib_x2cli::off_N(*read.p_batch) > 0)
        || read.state == lib_x2cli_ReadStage_done
        || read.state == lib_x2cli_ReadStage_failed;
}

// Raise the end of READ, a range read of one stream, to END, and return an empty
// string, or the reason READ takes no raise.  The positions the raise adds are
// fetched at once, or once the fetch that is out ends.  A read that took its range
// waits for more instead of ending, so a program that paces its reading asks for
// each step its pace releases, and the gateway delivers at that pace.  A read whose
// open has not answered, a failed read, a read of several streams and a key read
// take no raise.
tempstr lib_x2cli::ReadExtend(lib_x2cli::FRead &read, u64 end) {
    lib_x2cli::FReadstream *readstream = lib_x2cli::zd_readstream_First(read);
    bool one = readstream && lib_x2cli::zd_readstream_N(read) == 1;
    bool open = read.state == lib_x2cli_ReadStage_reading || read.state == lib_x2cli_ReadStage_done;
    tempstr ret;
    if (!open) {
        ret << (read.state == lib_x2cli_ReadStage_failed ? algo::strptr(read.err) : algo::strptr("the read's open has not answered; wait for the open first"));
    } else if (!one) {
        ret << "extend takes a read of one stream";
    } else if (read.keyspec.keyed) {
        ret << "extend takes a range read; a key read ends at its last key";
    } else if (end > readstream->end_seq) {
        readstream->end_seq = end;
        if (readstream->done && !lib_x2cli::ind_readstream_InsertMaybe(*readstream)) {
            lib_x2cli::ReadFail(read, tempstr() << "stream " << readstream->name << " is read by another read of this process"); // ignore:cmd_splice
        } else {
            readstream->done = false;
            lib_x2cli::zd_live_Insert(read, *readstream);
            read.state = lib_x2cli::ReadStage(lib_x2cli_ReadStage_reading);
            lib_x2cli::WaitDueRead(read);
            if (!readstream->fetch_out) {
                ReadstreamFetch(*readstream);
            }
        }
        if (read.state == lib_x2cli_ReadStage_failed) {
            ret << read.err;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the body MSG carries for a program: the data of a raw, a text or a JSON
// message, looking through every wrapper lib_x2cli::UnwrapMsg removes (a keyed
// record, headers, an event time), and the whole message for any other.  The span
// points into MSG.
algo::strptr lib_x2cli::GetMsgData(ams::MsgHeader &msg) {
    ams::MsgHeader *body = &lib_x2cli::OutermostMsg(msg);
    x2::RawMsg *raw = x2::RawMsg_Castdown(*body);
    x2::TextMsg *text = raw ? NULL : x2::TextMsg_Castdown(*body);
    x2::JsonMsg *json = raw || text ? NULL : x2::JsonMsg_Castdown(*body);
    return raw ? algo::memptr_ToStrptr(data_Getary(*raw))
        : text ? algo::strptr(data_Getary(*text))
        : json ? algo::strptr(data_Getary(*json))
        : algo::strptr((char*)&msg, i32(msg.length));
}

// Return why a read that has nothing may not wait: the other reads hold readbuf
// bytes that no caller has taken, and it names them.  Its records come over the
// same connection, so waiting for them would let the others grow past the bound.
tempstr lib_x2cli::GetReadFullText() {
    tempstr ret;
    ret << "the reads of";
    ind_beg(lib_x2cli::_db_zd_read_curs, read, lib_x2cli::_db) {
        if (read.p_batch && ary_N(read.p_batch->buf) > 0) {
            ret << (read.metric ? algo::strptr(" (metrics)") : algo::strptr(""));
            ind_beg(lib_x2cli::read_zd_readstream_curs, readstream, read) {
                ret << " " << readstream.name;
            }ind_end;
        }
    }ind_end;
    ret << " hold " << lib_x2cli::UntakenBytes() << " bytes no Reader has taken, and readbuf is "
        << lib_x2cli::_db.readbuf << "; take their records or close them, or raise readbuf";
    return ret;
}

// Hold the connections' input while the reads hold readbuf bytes or more that no
// caller has taken, and read on once a caller took some (lib_x2cli::ReadPause).  A
// client calls it before each pass of the main loop.
void lib_x2cli::ReadHoldUpdate() {
    bool hold = lib_x2cli::ReadFullQ();
    if (hold != lib_x2cli::_db.read_paused) {
        lib_x2cli::ReadPause(hold);
    }
}

// Take the batch READ is filling, for its caller, who owns it from then on and
// deletes it; the read starts a new one with its next message.  Return NULL when
// the read holds no batch.
lib_x2cli::FBatch *lib_x2cli::ReadTake(lib_x2cli::FRead &read) {
    lib_x2cli::FBatch *ret = read.p_batch && lib_x2cli::off_N(*read.p_batch) > 0 ? read.p_batch : NULL;
    if (ret) {
        lib_x2cli::_db.untaken -= u64(ary_N(ret->buf));
        read.p_batch = NULL;
    }
    return ret;
}

// The client dropped READ: release it now, or once the checkpoint callback that runs
// has returned, since a release aborts fetches and closes the open, which a callback
// running inside a step must not do (zd_read_drop).
void lib_x2cli::ReadDrop(lib_x2cli::FRead &read) {
    if (lib_x2cli::_db.in_ckptcall) {
        lib_x2cli::zd_read_drop_Insert(read);
    } else {
        lib_x2cli::ReadRelease(read);
    }
}

// Inline step, which runs in each pass while zd_read_drop is not empty; ReadDrop
// arms it inside a checkpoint callback.  Release the first read on the list, which a
// client dropped while the callback ran.  The release deletes the read, and the list
// with it.
void lib_x2cli::zd_read_drop_Step() {
    lib_x2cli::ReadRelease(*lib_x2cli::zd_read_drop_First());
}
