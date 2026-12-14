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
// `read <pattern> -stop` closes it.  A key address is read by lib_x2cli's read
// (ReadOpenList), which x2cli hears through h_msg: one FFetch holds it from the begin to
// the read's one end.

#include "include/algo.h"
#include "include/x2cli.h"
#include "include/gen/x2db_gen.h"
#include "include/gen/x2db_gen.inl.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// Begin a read of SPEC (stream name, @range and key part).  A range read parks the
// parsed range on an "opening" placeholder FFetch keyed by the open request_id and sends
// the UGOpenStreamMsg.  A key address opens the library's read of it, which the FFetch
// holds under the read's open_req; the library refuses what it would not read
// (lib_x2cli::KeyAddrRefusal), and the refusal prints as bad_addr with its reason.  BG
// marks a background read.  INC, the -inc regx, compiles once here, and each fetch of the
// read takes the compiled regx; an INC that does not compile prints as bad_inc and sets
// exit code 1.  Return true when the prompt waits for the read: a foreground read that was
// sent, or a background range read until its open ends.  A background key read returns the
// prompt at once, since its one end comes only when the read is done, which a follow never is.
bool x2cli::ReadBegin(algo::strptr spec, bool quiet, bool bg, algo::strptr inc) {
    bool ret = false;
    algo::tempstr name, suffix;
    x2::Keyspec keyspec;
    bool addr_ok = lib_x2prot::SplitKeyAddr(spec, name, suffix, keyspec);
    tempstr refusal(addr_ok ? lib_x2cli::KeyAddrRefusal(keyspec, suffix) : tempstr());
    x2::Msgrange range;
    algo_lib::Regx inc_regx;
    bool inc_ok = lib_x2cli::IncRegxReadMaybe(inc_regx, inc);
    if (!inc_ok) {
        prerr("x2cli.read  "<<Keyval("bad_inc", inc)<<Keyval("comment", lib_x2cli::IncRegxRemedy()));
        algo_lib::_db.exit_code = 1;
    } else if (name == "") {
        prerr("x2cli.read  comment:\"missing stream name\"");
    } else if (!addr_ok) {
        prerr("x2cli.read  "<<Keyval("bad_addr", spec)<<Keyval("comment","a key address is name[key], name[prefix%], name[key]@range, name[a]..[b], name:index[...] or name:index[id]@range, a key encoded with %XX, with no position range"));
    } else if (ch_N(refusal) > 0) {
        prerr("x2cli.read  "<<Keyval("bad_addr", spec)<<Keyval("comment",refusal));
    } else if (!keyspec.keyed && !lib_x2prot::Msgrange_ParseStr(suffix, range)) {
        prerr("x2cli.read  "<<Keyval("bad_range", suffix));
    } else if (keyspec.keyed) {
        algo::cstring one(spec);
        lib_x2cli::FRead &read = lib_x2cli::ReadOpenList(algo::aryptr<algo::cstring>(&one, 1), 1, true);
        x2cli::FFetch &fetch = fetch_Alloc();
        fetch.bg = bg;
        fetch.quiet = quiet;
        fetch.regx_inc = inc_regx;
        fetch.request_id = read.open_req;
        fetch.p_read = &read;
        fetch.name = name;
        // the library sends the read's queries itself, so the fetch counts as started
        fetch.requested = true;
        vrfy(fetch_XrefMaybe(fetch), algo_lib::_db.errtext);
        if (fetch.bg) {
            zd_fetch_Remove(fetch);
            zd_bgfetch_Insert(fetch);
        } else {
            NoteRequestId(read.open_req);
        }
        ret = !bg;
    } else {
        x2cli::FFetch &openmark = fetch_Alloc();
        openmark.opening = true;
        openmark.bg = bg;
        openmark.request_id = NextRequestId();
        openmark.range = range;
        openmark.quiet = quiet;
        openmark.regx_inc = inc_regx;
        vrfy(fetch_XrefMaybe(openmark), algo_lib::_db.errtext);
        x2cli::UGOpenStreamMsg_FmtByteAry(_db.msgbuf, openmark.request_id, x2::Openmode(x2_Openmode_read), 'A', name);
        out_WriteReserve(*lib_x2cli::_db.cur_conn, _db.msgbuf.ary_elems, _db.msgbuf.ary_n);
        lib_x2cli::ConnRoomSync(*lib_x2cli::_db.cur_conn);
        ret = true;
    }
    return ret;
}

// Turn one matched stream of a read's open-ack into a queued fetch with its own
// request_id, not yet sent.  OPENMARK supplies the symbolic range, resolved against
// CURRENT_EOF and OPEN_BEG, plus the quiet/bg flags and the -inc regx.  SINGLE says the
// ack answered one message because the read named an address, which settles both ends.
void x2cli::FetchCreate(x2cli::FFetch &openmark, x2::StreamId stream_id, algo::strptr name, i64 current_eof, i64 open_beg, bool single) {
    x2cli::FFetch &fetch = fetch_Alloc();
    fetch.stream_id = stream_id;
    fetch.name = name;
    fetch.request_id = NextRequestId();
    fetch.quiet = openmark.quiet;
    fetch.bg = openmark.bg;
    fetch.regx_inc = openmark.regx_inc;
    i64 beg_seq = 0, end_seq = 0;
    lib_x2prot::Msgrange_Resolve(openmark.range, current_eof, open_beg, beg_seq, end_seq);
    if (single) {
        beg_seq = open_beg;
        end_seq = open_beg + 1;
    }
    fetch.beg_seq = beg_seq;
    fetch.end_seq = end_seq;
    if (!fetch_XrefMaybe(fetch)) {
        fetch_Delete(fetch);
    }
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
        lib_x2cli::Fetch(fetch->request_id, fetch->stream_id, u64(fetch->beg_seq), u64(fetch->end_seq), flags);
        if (fetch->bg) {
            zd_fetch_Remove(*fetch);
            zd_bgfetch_Insert(*fetch);
        }
        fetch = zd_fetch_First();
    }
}

// Count and (unless -q) print one fetched record.  Log payloads print as log lines;
// everything else prints as a formatted record.  Under -inc, a log line prints when it
// contains a match, any other record when its printed text does, and nmatch counts the
// records that hold a match, -q or not.
static void RecvFetchMsg(x2cli::FFetch &fetch, x2::Txnmsg &msg) {
    fetch.nmsg += lib_x2prot::TxnmsgSpan(msg);
    fetch.nbyte += msg.length;
    algo_lib::Regx *inc = ch_N(fetch.regx_inc.expr) > 0 ? &fetch.regx_inc : NULL;
    if (!fetch.quiet || inc) {
        // a log record prints as its lines; any other record prints once, whole
        bool printed = false;
        bool match = false;
        ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
            if (ams::LogMsg *logmsg = ams::LogMsg_Castdown(payload)) {
                tempstr out;
                x2cli::LogMsgFmt(*logmsg, inc, out);
                match = match || ch_N(out) > 0;
                if (!fetch.quiet) {
                    x2cli::PrintLines(out);
                }
            } else if (!printed) {
                algo::MsgFmt fmt;
                fmt.showlen = true;
                tempstr out;
                lib_ams::PrintMsg(fmt, Castbase(msg), out);
                bool hit = !inc || Regx_Match(*inc, out);
                match = match || hit;
                if (!fetch.quiet && hit) {
                    prlog(out);
                }
                printed = true;
            }
        }ind_end;
        fetch.nmatch += match ? 1 : 0;
    }
}

// One answer MSG of a key read, stamped with a query of the library's read
// (lib_x2cli::ReadOpenList): each record prints as a fetched record.  A key's miss
// and an x2.Key closing a full page are the library's.
void x2cli::In_GUQueryRecMsg(x2::GUQueryRecMsg &msg) {
    lib_x2cli::FRead *read = lib_x2cli::ReadOfQuery(msg.request_id);
    x2cli::FFetch *fetch = read ? ind_fetch_Find(read->open_req) : NULL;
    ind_beg(x2::GUQueryRecMsg_rec_curs, rec, msg) if (fetch && fetch->p_read) {
        if (x2::Txnmsg *txnmsg = x2::Txnmsg_Castdown(rec)) {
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

// A request ended for one fetch record: a placeholder's open-ack, a bounded range
// draining (or, foreground, our cancel acked), or the one end of a key read.
void x2cli::FetchComplete(x2cli::FFetch &fetch) {
    FetchEnd(fetch);
}

// Report FETCH unless it is the placeholder, release its key read, drop the record, then
// advance the foreground queue and resume the prompt.  The end of a background read leaves
// both alone, since the prompt went on without it and a command typed since may be out;
// a background range read's placeholder resumes the prompt once its open ends.
void x2cli::FetchEnd(x2cli::FFetch &fetch) {
    // a key read the library failed itself says why; a refusal of the gateway's printed
    // as its error already (lib_x2cli::ReadOpenList)
    if (fetch.p_read && fetch.p_read->state == lib_x2cli_ReadStage_failed && !fetch.p_read->refused) {
        prerr("x2cli.read  "<<Keyval("stream", fetch.name)<<Keyval("comment", fetch.p_read->err));
        algo_lib::_db.exit_code = 1;
    }
    if (fetch.p_read) {
        lib_x2cli::ReadRelease(*fetch.p_read);
        fetch.p_read = NULL;
    }
    if (!fetch.opening) {
        // nmatch appears under -inc alone, since without it every record matches
        tempstr report;
        report << "read.report" << Keyval("stream", fetch.name) << Keyval("nmsg", fetch.nmsg) << Keyval("nbyte", fetch.nbyte);
        if (ch_N(fetch.regx_inc.expr) > 0) {
            report << Keyval("nmatch", fetch.nmatch);
        }
        report << Keyval("bg", fetch.bg);
        prlog(report);
    }
    bool resume = !fetch.bg || fetch.opening;
    fetch_Delete(fetch);
    if (resume) {
        FetchAdvance();
        ReadResumeMaybe();
    }
}

// Abort the read behind FETCH; REASON rides along on the socket path.  A key read is
// released, which aborts its query where it is out.
static void FetchAbort(x2cli::FFetch &fetch, algo::strptr reason) {
    if (fetch.p_read) {
        lib_x2cli::ReadRelease(*fetch.p_read);
        fetch.p_read = NULL;
    } else {
        lib_x2cli::FetchAbort(fetch.request_id, reason);
    }
}

// Ctrl-C during a foreground read: abort the in-flight fetch on the gateway, drop
// the foreground queue, and resume.  Background fetches keep running.
void x2cli::ReadCancel() {
    x2cli::FFetch *inflight = zd_fetch_First();
    if (inflight && inflight->requested && !inflight->opening) {
        FetchAbort(*inflight, "cancel");
    }
    while (x2cli::FFetch *fetch = zd_fetch_First()) {
        if (fetch->p_read) {
            lib_x2cli::ReadRelease(*fetch->p_read);
        }
        fetch_Delete(*fetch);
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
