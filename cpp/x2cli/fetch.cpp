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
// Target: x2cli (exe) -- X2 command-line client
// Exceptions: yes
// Source: cpp/x2cli/fetch.cpp
//
// Client-side `read <stream@range>` verb: the whole fetch lifetime.  An "opening"
// placeholder FFetch holds the range until the open-ack, then each matched stream
// becomes a real FFetch.  Foreground reads run one at a time in zd_fetch and block
// the prompt; a background read (-bg, -showlog) moves to zd_bgfetch once sent, and
// `read <pattern> -stop` closes it.

#include "include/algo.h"
#include "include/x2cli.h"
#include "include/gen/x2db_gen.h"
#include "include/gen/x2db_gen.inl.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// Begin a read of SPEC (stream name, @range and key part): park the parsed range on
// an "opening" placeholder FFetch keyed by the open request_id and send the
// UGOpenStreamMsg.  BG marks a background read.  Return true if the open was sent,
// false on a parse error.
bool x2cli::ReadBegin(algo::strptr spec, bool quiet, bool bg) {
    bool ret = false;
    algo::tempstr name, suffix;
    x2::Keyspec keyspec;
    bool addr_ok = lib_x2prot::SplitKeyAddr(spec, name, suffix, keyspec);
    x2::Msgrange range;
    u64 lastn = 0;
    u64 start = 0;
    u64 end = 0;
    if (name == "") {
        prerr("x2cli.read  comment:\"missing stream name\"");
    } else if (!addr_ok || (keyspec.keyed && suffix != "")) {
        prerr("x2cli.read  "<<Keyval("bad_addr", spec)<<Keyval("comment","a key address is name[key], name[prefix%], name[key]@range, name[a]..[b], name:index[...] or name:index[id]@range, a key encoded with %XX, with no position range"));
    } else if (keyspec.hist && !lib_x2prot::KeyHistWindowMaybe(keyspec.histrange, lastn, start, end)) {
        prerr("x2cli.read  "<<Keyval("bad_range", keyspec.histrange)<<Keyval("comment","a key's history takes N, N..M, ..M, -N.. or eof-1"));
    } else if (keyspec.hist && keyspec.prefix && !lib_x2prot::KeyFollowQ(keyspec)) {
        prerr("x2cli.read  "<<Keyval("bad_range", keyspec.histrange)<<Keyval("comment","a history window names one key; a prefix reads each key's newest value, and @.. follows it"));
    } else if (!lib_x2prot::Msgrange_ParseStr(suffix, range)) {
        prerr("x2cli.read  "<<Keyval("bad_range", suffix));
    } else {
        x2cli::FFetch &openmark = fetch_Alloc();
        openmark.opening = true;
        openmark.bg = bg;
        openmark.request_id = NextRequestId();
        openmark.range = range;
        openmark.keyspec = keyspec;
        openmark.quiet = quiet;
        vrfy(fetch_XrefMaybe(openmark), algo_lib::_db.errtext);
        x2cli::UGOpenStreamMsg_FmtByteAry(_db.msgbuf, openmark.request_id, x2::Openmode(x2_Openmode_read), 'A', name);
        out_WriteReserve(*lib_x2cli::_db.cur_conn, _db.msgbuf.ary_elems, _db.msgbuf.ary_n);
        ret = true;
    }
    return ret;
}

// Turn one matched stream of a read's open-ack into a queued fetch with its own
// request_id, not yet sent.  OPENMARK supplies the symbolic range, resolved against
// CURRENT_EOF and OPEN_BEG, plus the quiet/bg flags.  SINGLE says the ack answered
// one message because the read named an address, which settles both ends.
void x2cli::FetchCreate(x2cli::FFetch &openmark, x2::StreamId stream_id, algo::strptr name, i64 current_eof, i64 open_beg, bool single) {
    x2cli::FFetch &fetch = fetch_Alloc();
    fetch.stream_id = stream_id;
    fetch.name = name;
    fetch.request_id = NextRequestId();
    fetch.quiet = openmark.quiet;
    fetch.bg = openmark.bg;
    i64 beg_seq = 0, end_seq = 0;
    lib_x2prot::Msgrange_Resolve(openmark.range, current_eof, open_beg, beg_seq, end_seq);
    if (single) {
        beg_seq = open_beg;
        end_seq = open_beg + 1;
    }
    fetch.beg_seq = beg_seq;
    fetch.end_seq = end_seq;
    // a key address reads a range of an index's keys, in key order: a prefix
    // with no window is the range of the keys it starts (KeyAddrRange)
    fetch.keyspec = openmark.keyspec;
    lib_x2prot::KeyAddrRange(fetch.keyspec);
    if (!fetch_XrefMaybe(fetch)) {
        fetch_Delete(fetch);
    }
}

// Send FETCH's next page of its key range: up to 256 keys of its index under its
// own request, which a full page closes with the key the next page resumes at.
static void SendKeyRange(x2cli::FFetch &fetch) {
    fetch.more = false;
    algo::ByteAry bound;
    x2cli::Key_FmtAppend(bound, fetch.keyspec.beg);
    x2cli::Key_FmtAppend(bound, fetch.keyspec.end);
    x2cli::UGQueryRangeMsg_FmtByteAry(x2cli::_db.msgbuf, fetch.request_id, fetch.stream_id, fetch.keyspec.index, 256, false, ary_Getary(bound));
    out_WriteReserve(*lib_x2cli::_db.cur_conn, x2cli::_db.msgbuf.ary_elems, x2cli::_db.msgbuf.ary_n);
}

// Send FETCH's read of its key's history: the records of the one key
// FETCH.keyspec.beg names, at the positions FETCH.keyspec.histrange names, oldest
// first, deletes included, under its own request.
static void SendKeyHist(x2cli::FFetch &fetch) {
    fetch.more = false;
    u64 lastn = 0;
    u64 start = 0;
    u64 end = 0;
    (void)lib_x2prot::KeyHistWindowMaybe(fetch.keyspec.histrange, lastn, start, end);
    if (lib_x2prot::KeyFollowQ(fetch.keyspec)) {
        x2cli::UGFollowKeyMsg_FmtByteAry(x2cli::_db.msgbuf, fetch.request_id, fetch.stream_id, fetch.keyspec.index, fetch.keyspec.prefix, false, fetch.keyspec.beg);
    } else {
        x2cli::UGQueryIndexRecMsg_FmtByteAry(x2cli::_db.msgbuf, fetch.request_id, fetch.stream_id, fetch.keyspec.index, 0, lastn, start, false, end, fetch.keyspec.beg);
    }
    out_WriteReserve(*lib_x2cli::_db.cur_conn, x2cli::_db.msgbuf.ary_elems, x2cli::_db.msgbuf.ary_n);
}

// Start the unstarted fetches at the head of the foreground queue.  A foreground
// fetch stays at the head once started, so foreground fetches run serially; a
// background fetch moves to zd_bgfetch on start, so every one drains.
void x2cli::FetchAdvance() {
    x2cli::FFetch *fetch = zd_fetch_First();
    while (fetch && !fetch->opening && !fetch->requested) {
        fetch->requested = true;
        x2::FetchFlags flags;
        x2::acklevel_Set(flags,1);
        if (fetch->keyspec.hist) {
            SendKeyHist(*fetch);
        } else if (fetch->keyspec.keyed) {
            SendKeyRange(*fetch);
        } else {
            lib_x2cli::Fetch(fetch->request_id, fetch->stream_id, u64(fetch->beg_seq), u64(fetch->end_seq), flags);
        }
        if (fetch->bg) {
            zd_fetch_Remove(*fetch);
            zd_bgfetch_Insert(*fetch);
        }
        fetch = zd_fetch_First();
    }
}

// Count and (unless -q) print one fetched message.  Log payloads print as log
// lines; everything else prints as a formatted message.
static void RecvFetchMsg(x2cli::FFetch &fetch, x2::Txnmsg &msg) {
    fetch.nmsg += lib_x2prot::TxnmsgSpan(msg);
    fetch.nbyte += msg.length;
    if (!fetch.quiet) {
        // a log record prints as its lines; any other record prints once, whole
        bool printed = false;
        ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
            if (ams::LogMsg *logmsg = ams::LogMsg_Castdown(payload)) {
                x2cli::In_LogMsg(*logmsg);
            } else if (!printed) {
                algo::MsgFmt fmt;
                fmt.showlen = true;
                tempstr out;
                lib_ams::PrintMsg(fmt, Castbase(msg), out);
                prlog(out);
                printed = true;
            }
        }ind_end;
    }
}

// One record of a key range answer MSG, stamped with the read it answers: it
// prints as a fetched record, and an x2.Key closing a full page is where the next
// page resumes.
void x2cli::In_GUQueryRecMsg(x2::GUQueryRecMsg &msg) {
    x2cli::FFetch *fetch = ind_fetch_Find(msg.request_id);
    ind_beg(x2::GUQueryRecMsg_rec_curs, rec, msg) if (fetch && fetch->keyspec.keyed) {
        if (x2::Key *resume = x2::Key_Castdown(rec)) {
            fetch->keyspec.beg = key_Getary(*resume);
            fetch->more = true;
        } else if (x2::Txnmsg *txnmsg = x2::Txnmsg_Castdown(rec)) {
            RecvFetchMsg(*fetch, *txnmsg);
        }
    }ind_end;
}

// A Seqmsg arrived.  Route it to the foreground fetch at the head of the queue, else
// to a matching background fetch.  Return true if it belonged to a read.
bool x2cli::FetchRecvData(x2::Txnmsg &msg) {
    bool ret = false;
    x2cli::FFetch *fetch = zd_fetch_First();
    if (fetch && fetch->requested && !fetch->opening && !(lib_x2prot::StreamSeq(msg, fetch->stream_id) == algo::SeqType(-1ULL))) {
        RecvFetchMsg(*fetch, msg);
        ret = true;
    } else {
        x2cli::FFetch *bg = NULL;
        ind_beg(_db_zd_bgfetch_curs, f, _db) {
            if (!bg && !(lib_x2prot::StreamSeq(msg, f.stream_id) == algo::SeqType(-1ULL))) {
                bg = &f;
            }
        }ind_end;
        if (bg) {
            RecvFetchMsg(*bg, msg);
            ret = true;
        }
    }
    return ret;
}

// A request ended for one fetch record: a placeholder's open-ack, a bounded
// range draining (or, foreground, our cancel acked), or a key range page, which
// asks for the next page when it ended full and otherwise ends the read (FetchEnd).
void x2cli::FetchComplete(x2cli::FFetch &fetch) {
    if (fetch.keyspec.keyed && fetch.more) {
        SendKeyRange(fetch);
    } else {
        FetchEnd(fetch);
    }
}

// Report FETCH unless it is the placeholder, drop the record, then advance the
// foreground queue and resume the prompt.  Both are no-ops for a background fetch.
void x2cli::FetchEnd(x2cli::FFetch &fetch) {
    if (!fetch.opening) {
        prlog("read.report"
              <<Keyval("stream", fetch.name)
              <<Keyval("nmsg", fetch.nmsg)
              <<Keyval("nbyte", fetch.nbyte)
              <<Keyval("bg", fetch.bg));
    }
    fetch_Delete(fetch);
    FetchAdvance();
    ReadResumeMaybe();
}

// Abort the read behind FETCH; REASON rides along on the socket path.
static void FetchAbort(x2cli::FFetch &fetch, algo::strptr reason) {
    lib_x2cli::FetchAbort(fetch.request_id, reason);
}

// Ctrl-C during a foreground read: abort the in-flight fetch on the gateway, drop
// the foreground queue, and resume.  Background fetches keep running.
void x2cli::ReadCancel() {
    x2cli::FFetch *inflight = zd_fetch_First();
    if (inflight && inflight->requested && !inflight->opening) {
        FetchAbort(*inflight, "cancel");
    }
    while (!zd_fetch_EmptyQ()) {
        fetch_Delete(*zd_fetch_First());
    }
    ReadResumeMaybe();
}

// Close every background read whose stream name matches PATTERN: abort its fetch on
// the gateway, report it, and drop it.
void x2cli::ReadStop(algo::strptr pattern) {
    algo_lib::Regx regx;
    Regx_ReadSql(regx, pattern, true);
    i32 nstop = 0;
    x2cli::FFetch *fetch = NULL;
    do {
        fetch = NULL;
        ind_beg(_db_zd_bgfetch_curs, f, _db) {
            if (!fetch && Regx_Match(regx, f.name)) {
                fetch = &f;
            }
        }ind_end;
        if (fetch) {
            FetchAbort(*fetch, "stop");
            prlog("read.stop"<<Keyval("stream", fetch->name));
            fetch_Delete(*fetch);
            nstop++;
        }
    } while (fetch);
    if (nstop == 0) {
        prlog("read.stop"<<Keyval("pattern", pattern)<<Keyval("comment","no matching background read"));
    }
}

// Resume the prompt once the foreground queue has drained; no-op while foreground
// fetches or an opening placeholder remain.
void x2cli::ReadResumeMaybe() {
    if (zd_fetch_EmptyQ()) {
        u64_UpdateMax(_db.done_request_id.value, _db.next_request_id.value - 1);
        ResumeRead();
        ExitMaybe();
    }
}
