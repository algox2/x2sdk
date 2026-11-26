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
// Target: x2cdc (exe) -- X2 - Change data capture: a Postgres log into an x2 stream
// Exceptions: yes
// Source: cpp/x2cdc/x2cdc.cpp
//
// x2cdc copies the committed changes of a Postgres database into one x2 stream in
// commit order, as x2.SsimMsg rows, schema rows and x2.CdcSrcpos rows.  The stream
// is the run's only state: the run reads it back, resumes the source at the newest
// srcpos, and tells the source a transaction is safe once its srcpos is committed.
// The replication slot also records a position, which can run ahead of the stream
// after a crash, so the run starts from what the stream holds.
// This file holds the x2 side; pg.cpp holds the source side.

#include "include/algo.h"
#include "include/x2cdc.h"
#include "include/lib_x2cli.h"
#include "include/gen/x2rest_gen.h"
#include "include/gen/x2rest_gen.inl.h"

// Return the next request id this client stamps on a request, advancing the
// counter.
x2::RequestId x2cdc::NextRequestId() {
    x2::RequestId ret = _db.next_request_id;
    _db.next_request_id.value++;
    return ret;
}

// Put the request BUF holds on the current connection.  The out buffer grows to
// take it, so the request is never dropped.
static void WriteRequest(algo::ByteAry &buf) {
    lib_x2cli::SendMsg(*lib_x2cli::_db.cur_conn, ary_Getary(buf));
}

// Report COMMENT as the reason the run cannot continue, and leave the main loop
// with a non-zero exit.  A restart resumes from the stream.
void x2cdc::Fail(algo::strptr comment) {
    prerr("x2cdc.fail"
          <<Keyval("stream",_db.path)
          <<Keyval("comment",comment));
    algo_lib::_db.exit_code = 1;
    algo_lib::ReqExitMainLoop();
}

// Publish one x2.SsimMsg with verb VERB carrying the tuple text DATA at the
// stream's next position, so the stream holds rows in publish order.
void x2cdc::PublishRow(x2::SsimVerb verb, algo::strptr data) {
    x2::SsimMsg *msg = SsimMsg_FmtByteAry(_db.rowbuf, verb, data);
    lib_x2cli::PublishSeqmsg(*lib_x2cli::_db.cur_conn, _db.msgbuf, lib_x2cli::Postincr(_db.next_id), &x2::Castbase(*msg));
}

// Publish SRCPOS, the end of a source transaction.  A reader applies the rows
// before it once its position is past the previous srcpos row's.
void x2cdc::PublishSrcpos(x2::CdcSrcpos &srcpos) {
    PublishRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << srcpos);
}

// Ask for the stream to be created, with its parent directories.  An existing
// stream is left alone, so one request serves a first run and a restart.
static void RequestCreate() {
    x2cdc::_db.request_id = x2cdc::NextRequestId();
    x2cdc::_db.state = x2cdc::State(x2cdc_State_wait_create);
    tempstr cmd;
    cmd << "path " << strptr_ToSsim(x2cdc::_db.path) << " -create -p";
    x2cdc::UGCmdMsg_FmtByteAry(x2cdc::_db.msgbuf, x2cdc::_db.request_id, ams::ProcId(), cmd);
    WriteRequest(x2cdc::_db.msgbuf);
}

// Open the stream in append mode.  The response records the stream id, write
// handle and eof, and the end-request starts the read-back.
static void RequestOpen() {
    x2cdc::_db.request_id = x2cdc::NextRequestId();
    x2cdc::_db.state = x2cdc::State(x2cdc_State_wait_open);
    x2cdc::UGOpenStreamMsg_FmtByteAry(x2cdc::_db.msgbuf, x2cdc::_db.request_id, x2::Openmode(x2_Openmode_append), 'A', x2cdc::_db.path);
    WriteRequest(x2cdc::_db.msgbuf);
}

// Resume capture once the read-back reaches the open's eof.  Rows past the newest
// srcpos belong to a torn transaction, so publish the srcpos again; a reader drops
// the rows between two srcpos rows that state one position.
static void Resume() {
    if (x2cdc::_db.end_seq > x2cdc::_db.srcpos_end) {
        x2cdc::_db.srcpos.srcpos = x2cdc::_db.cmdline.slot;
        x2cdc::PublishSrcpos(x2cdc::_db.srcpos);
    }
    x2cdc::_db.state = x2cdc::State(x2cdc_State_live);
    x2cdc::PgStart(x2cdc::_db.srcpos.lsn);
}

// The column COLUMN of a table the stream describes, created on first sight with
// its table.  The key is the table name and column name joined by a slash.
static x2cdc::FCol &GetCol(algo::strptr column) {
    x2cdc::FRel &rel = x2cdc::GetRel(algo::Pathcomp(column, "/RL"));
    x2cdc::FCol *ret = NULL;
    ind_beg(x2cdc::rel_zd_col_curs, col, rel) {
        if (col.column == column) {
            ret = &col;
        }
    }ind_end;
    if (ret == NULL) {
        x2cdc::FCol &col = x2cdc::col_Alloc();
        col.column = column;
        col.name = algo::Pathcomp(column, "/RR");
        col.p_rel = &rel;
        vrfy_(col_XrefMaybe(col));
        ret = &col;
    }
    return *ret;
}

// Take the read-back message at stream position SEQ into the run's picture of the
// stream.  A srcpos row of this run's slot is the newest transaction end.  A schema row below the
// open's eof updates its table; one past it was published from a Relation message
// that already built the table, and replaying it would re-create the columns out
// of order.
static void ReadbackMsg(ams::MsgHeader &payload, u64 seq) {
    x2::SsimMsg *msg = x2::SsimMsg_Castdown(payload);
    algo::strptr data = msg ? algo::strptr(x2::data_Getary(*msg)) : algo::strptr();
    bool del = msg && msg->verb == x2_SsimVerb_del;
    x2::CdcSrcpos srcpos;
    x2::CdcTable table;
    x2::CdcColumn column;
    if (msg == NULL) {
        x2cdc::Fail("the stream holds a message that is not an x2.SsimMsg");
    } else if (StartsWithQ(data, "x2.CdcSrcpos ") && x2::CdcSrcpos_ReadStrptrMaybe(srcpos, data) && srcpos.srcpos == x2cdc::_db.cmdline.slot) {
        x2cdc::_db.srcpos = srcpos;
        x2cdc::_db.srcpos_end = seq + 1;
        x2cdc::PgConfirm();
    } else if (seq >= x2cdc::_db.end_seq) {
        // the run's own schema row, or a data row
    } else if (StartsWithQ(data, "x2.CdcTable ") && x2::CdcTable_ReadStrptrMaybe(table, data)) {
        x2cdc::SetRelid(x2cdc::GetRel(table.table), table.relid);
    } else if (!StartsWithQ(data, "x2.CdcColumn ") || !x2::CdcColumn_ReadStrptrMaybe(column, data)) {
        // a data row
    } else if (del) {
        x2cdc::col_Delete(GetCol(column.column));
    } else {
        x2cdc::FCol &col = GetCol(column.column);
        col.typoid = column.typoid;
        col.key = column.key;
        col.rank = column.rank;
    }
}

// The table named TABLE, created on first sight.
x2cdc::FRel &x2cdc::GetRel(algo::strptr table) {
    x2cdc::FRel *ret = ind_rel_Find(table);
    if (ret == NULL) {
        x2cdc::FRel &rel = rel_Alloc();
        rel.table = table;
        vrfy_(rel_XrefMaybe(rel));
        ret = &rel;
    }
    return *ret;
}

// Record RELID as the source relation oid of REL.  The index is keyed by this
// field, so the row leaves it and rejoins; another table holding the oid loses it.
void x2cdc::SetRelid(x2cdc::FRel &rel, u32 relid) {
    x2cdc::FRel *other = ind_rel_relid_Find(relid);
    if (other != NULL && other != &rel) {
        ind_rel_relid_Remove(*other);
        other->relid = 0;
    }
    ind_rel_relid_Remove(rel);
    rel.relid = relid;
    ind_rel_relid_InsertMaybe(rel);
}

// -----------------------------------------------------------------------------

// Output of the stream create.  The reply's status footer (x2rest.Cmdstat) says
// whether it succeeded, and a refusal ends the run with its stderr text.
void x2cdc::In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg) {
    if (logcat_Getary(msg) == "stderr") {
        prerr(text_Getary(msg));
    }
    bool refused = false;
    algo::strptr text = text_Getary(msg);
    ind_beg(algo::Line_curs, line, text) {
        x2rest::Cmdstat cmdstat;
        if (x2rest::Cmdstat_ReadStrptrMaybe(cmdstat, line) && cmdstat.status >= 400) {
            refused = true;
        }
    }ind_end;
    if (msg.request_id == _db.request_id && refused) {
        Fail("stream create refused");
    }
}

// The append open's response: the stream id, the write handle and first seq of the
// next publish, and the stream's eof.
void x2cdc::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    if (msg.request_id == _db.request_id) {
        _db.stream_id = lib_x2prot::StripEphemeralId(msg.stream_id);
        _db.next_id = x2::SeqmsgId(msg.stream_id, algo::SeqType(msg.end_seq));
        _db.end_seq = u64(msg.end_seq);
    }
}

// The gateway finished a request.  A create is followed by the append open; an
// open that answered no stream ends the run; an answered open starts the
// read-back, and an empty stream resumes at once.
void x2cdc::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
    if (msg.request_id != _db.request_id) {
        // the end of the read-back, which is open-ended and ends only with the run
    } else if (_db.state == x2cdc_State_wait_create) {
        RequestOpen();
    } else if (_db.state == x2cdc_State_wait_open && !x2::IdPresentQ(_db.stream_id)) {
        Fail("stream open refused");
    } else if (_db.state == x2cdc_State_wait_open) {
        _db.state = x2cdc::State(x2cdc_State_wait_resume);
        _db.readback_id = NextRequestId();
        x2::FetchFlags flags;
        x2::acklevel_Set(flags, _db.cmdline.acklevel);
        lib_x2cli::Fetch(_db.readback_id, _db.stream_id, 0, u64(INT64_MAX), flags);
        if (_db.end_seq == 0) {
            Resume();
        }
    }
}

// A record of the read-back.  Take each message at its position; reaching the
// open's eof resumes the source.
void x2cdc::In_Txnmsg(x2::Txnmsg &msg) {
    if (x2::StreamOf(msg.stream_id) == _db.stream_id) {
        u64 seq = msg.stream_seq.value;
        ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
            ReadbackMsg(payload, seq);
            seq++;
        }ind_end;
        _db.read_seq = seq;
        if (_db.state == x2cdc_State_wait_resume && _db.read_seq >= _db.end_seq) {
            Resume();
        }
    }
}

// A publish the gateway refused.  Any refusal but a duplicate leaves the stream
// behind the source, so the run ends.
void x2cdc::In_GUAckMsg(x2::GUAckMsg &msg) {
    u16 reason = msg.reason.value;
    if (reason != x2_Reason_Success && reason != x2_Reason_Duplicate_seqno) {
        Fail(tempstr() << "publish rejected: " << msg.reason);
    }
}

// The stream was taken away (preempted or deleted), so the run can no longer write
// it and ends.
void x2cdc::In_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg) {
    Fail(tempstr() << "stream taken away: " << msg.reason);
}

// -----------------------------------------------------------------------------

// h_msg: route every inbound message through this client's dispatch.  Under -v
// each protocol message is traced; a record is not.
static void MsgCb(int & /*ctx*/, ams::MsgHeader &msg) {
    if (algo_lib::_db.cmdline.verbose && !x2::Txnmsg_Castdown(msg)) {
        algo::MsgFmt fmt;
        tempstr out;
        lib_ams::PrintMsg(fmt, msg, out);
        verblog("in "<<out);
    }
    x2cdc::In_DispatchVoid(msg);
}

// h_auth_ok: the first authentication starts the run.  A later one follows a lost
// connection whose publishes may not have landed, so the run ends and a restart
// resumes from the stream.
static void AuthOkCb() {
    if (x2cdc::_db.state == x2cdc_State_wait_conn) {
        RequestCreate();
    } else {
        x2cdc::Fail("the gateway connection was lost; a restart resumes from the stream");
    }
}

void x2cdc::Main() {
    command::x2cdc &cmd = _db.cmdline;
    vrfy(StartsWithQ(cmd.src, "pg:")
         ,tempstr()<<"x2cdc.badarg"
         <<Keyval("src",cmd.src)
         <<Keyval("comment","the source is pg:<libpq conninfo>"));
    vrfy(StartsWithQ(cmd.dst, "x2:/") && ch_N(cmd.dst) > 4
         ,tempstr()<<"x2cdc.badarg"
         <<Keyval("dst",cmd.dst)
         <<Keyval("comment","the destination is x2:<absolute stream path>"));
    _db.path = ch_RestFrom(cmd.dst, 3);

    lib_x2cli::Init();
    lib_x2cli::InstallGwList(cmd.gw, lib_x2cli::TlsQ(cmd.tlsconf), "0-0", "ext");
    lib_x2cli::SetCred(cmd.user, cmd.r, cmd.token);
    // Heartbeats keep the connection alive while the source is quiet.
    lib_x2cli::_db.cmdline.hb             = true;
    lib_x2cli::_db.cmdline.tlsconf_name   = cmd.tlsconf;
    lib_x2cli::_db.cmdline.conn_timeout   = cmd.conn_timeout;
    lib_x2cli::_db.cmdline.conn_backoff   = cmd.conn_backoff;
    lib_x2cli::_db.cmdline.conn_max_retry = cmd.conn_max_retry;
    lib_x2cli::_db.cmdline.quiet          = cmd.q;
    lib_x2cli::_db.cmdline.procname       = "x2cdc";
    static int h_msg_ctx;
    lib_x2cli::h_msg_Set2(h_msg_ctx, MsgCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);

    lib_x2cli::BeginConnect();
    _db.next_request_id = x2::RequestId(lib_ams::_db.proc_id, 1);
    MainLoop();
    PgStop();
}
