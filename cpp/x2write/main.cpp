// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Target: x2write (exe) -- X2 - Write client
// Exceptions: yes
// Source: cpp/x2write/main.cpp
//
// Protocol and transport (TCP, TLS, framing, connection lifecycle, heartbeats, auth)
// live in lib_x2cli.  x2write owns the command line, stdin parsing, payload formatting and
// sequenced publishing: each record is a bare x2.Seqmsg on a stream's SeqmsgId cursor, so
// the gateway can reject a duplicate or a gap.

#include "include/algo.h"
#include "include/x2write.h"
#include "include/gen/x2db_gen.h"
#include "include/gen/x2db_gen.inl.h"
#include "include/lib_x2cli.h"
#include "include/lib_avro.h"
#include "include/lib_json.h"

x2::RequestId x2write::NextRequestId() {
    x2::RequestId ret=_db.next_request_id;
    _db.next_request_id.value++;
    return ret;
}

// Tear down every source of further work and end the main loop.  A non-empty ERR is
// printed and exits nonzero.  Outstanding closes stay on the backlog for
// ReportUnconfirmedClose to name, which leaves DoneQ unsatisfiable, so the exit is
// requested outright.
void x2write::ReqExit(algo::strptr err) {
    if (err!="") {
        prerr(err);
        algo_lib::_db.exit_code=1;
    }
    // close every connection, and dial none of them again
    lib_x2cli::Leave();
    // delete all input files
    while (!zd_fdin_EmptyQ()){
        fdin_Delete(*zd_fdin_First());
    }
    // stop progress reporting
    algo_lib::bh_timehook_Remove(_db.th_progress);
    // stop pending reconnect
    algo_lib::bh_timehook_Remove(lib_x2cli::_db.backoff);
    algo_lib::ReqExitMainLoop();
}

// True once input is exhausted and every stream this client opened is closed for writing.
// The gateway acks a close only after all pubs from this connection reached the txn, so an
// empty backlog is the safe point to tear down.  Durability still needs a read-back.
// With -payload:metric there is no stream: the client is done when the gateway has handled
// every metric line (lib_x2cli::MetricSettledQ), so a definition it refuses is heard first.
bool x2write::DoneQ() {
    bool layout = _db.cmdline.payload == command_x2write_payload_layout;
    bool metric = _db.cmdline.payload == command_x2write_payload_metric;
    return _db.eof && zd_stream_close_EmptyQ() && zd_stream_commit_EmptyQ()
        && (!layout || (_db.appmsg_asked && lib_x2cli::AppmsgSettledQ()))
        && (!metric || lib_x2cli::MetricSettledQ());
}

// exit if needed
void x2write::ExitMaybe() {
    bool layout = _db.cmdline.payload == command_x2write_payload_layout;
    if (layout && _db.eof && zd_stream_close_EmptyQ() && zd_stream_commit_EmptyQ() && !_db.appmsg_asked) {
        // every stored layout is committed, so the office can fetch it: ask for each type number
        _db.appmsg_asked = true;
        ind_beg(x2write::_db_layout_curs, row, x2write::_db) if (row.published) {
            lib_x2cli::AppmsgRegister(x2write::GetLayoutText(row));
        }ind_end;
        x2write::AppmsgCb();
    }
    if (DoneQ()) {
        algo_lib::ReqExitMainLoop();
    }
}

// Print once the type number of each layout this run stored, or why the office gave none,
// as its registration settles (lib_x2cli h_appmsg).  With -payload:openacr, start reading
// the input once every layout has settled (StartInput).  A refusal fails the run.
void x2write::AppmsgCb() {
    ind_beg(x2write::_db_layout_curs, row, x2write::_db) if (row.published && !row.reported) {
        lib_x2cli::FAppmsg *appmsg = lib_x2cli::ind_appmsg_Find(row.schema_id);
        if (appmsg && appmsg->type != 0) {
            prlog("x2write.schema" << Keyval("schema", row.schema_id) << Keyval("ctype", row.ctype) << Keyval("type", appmsg->type));
            row.reported = true;
        } else if (appmsg && ch_N(appmsg->error) > 0) {
            prerr("x2write.schema" << Keyval("schema", row.schema_id) << Keyval("ctype", row.ctype) << Keyval("comment", appmsg->error));
            algo_lib::_db.exit_code = 1;
            row.reported = true;
        }
    }ind_end;
    x2write::StartInput();
    x2write::ExitMaybe();
}

// Put STREAM on the backlog that the close answer retires, and close it for writing
// (lib_x2cli::CloseStream).  A stream open nowhere (its gateway is down) still owes the
// close: records it published sit in a connection's out buffer, and exiting on an empty
// backlog would report them published.  The library sends the close when the stream
// reopens, and again after any lost connection, until the gateway answers.
static void SendClose(x2write::FStream &stream) {
    x2write::zd_stream_close_Insert(stream);
    lib_x2cli::CloseStream(stream.next_id.stream_id);
}

// Ask where STREAM's records end (lib_x2cli::Sync).  The sync rides behind every publish
// of the session, so the eof that answers it is at or past the last record this client
// wrote, and once the stream is committed to that eof every schema written is readable by
// key.  The stream is unsynced until the answer comes; the library resends the sync when
// the stream reopens.
static void SendSync(x2write::FStream &stream) {
    stream.synced = false;
    lib_x2cli::Sync(stream.next_id.stream_id);
}

// Watch STREAM's eof at the cluster's acklevel on the main connection, so the reports say
// when the stream is committed to the eof its sync answered (In_GUEofMsg).
static void SendCommitWatch(x2write::FStream &stream) {
    if (lib_x2cli::FConn *conn = lib_x2cli::MainConn()) {
        algo::ByteAry buf;
        x2::UGWatchMsg_FmtAlloc(ary_GetAlloc(buf), x2write::NextRequestId(), x2::Watchverb(x2_Watchverb_add), x2::Watchtype(x2_Watchtype_eof), lib_x2cli::_db.cluster_acklevel, stream.name);
        lib_x2cli::out_WriteReserve(*conn, buf.ary_elems, buf.ary_n);
        lib_x2cli::ConnRoomSync(*conn);
    }
}

// Read the schema -avsc names for -payload:avro, and keep its decoder and id.  The id
// comes from the canonical text, as -payload:avsc computes it, so the same file registers
// the same id.
void x2write::LoadAvsc() {
    vrfy(_db.cmdline.avsc != "", "x2write: -payload:avro needs -avsc:<file>");
    cstring canon;
    vrfy(lib_avro::GetCanonText(algo::FileToString(_db.cmdline.avsc, algo::FileFlags(algo_FileFlags__throw)), canon), tempstr() << "x2write: " << _db.cmdline.avsc << " is not JSON");
    _db.avro_id = lib_x2prot::GetSchemaId(x2::Schemakind(x2_Schemakind_avsc), algo::strptr(), canon);
    cstring err;
    _db.c_avro = lib_avro::SchemaLoad(tempstr() << _db.avro_id, canon, err);
    vrfy(_db.c_avro, tempstr() << "x2write: " << _db.cmdline.avsc << ": " << err);
}

// Input is exhausted: ask the gateway to close every opened stream for writing.  Each
// UGCloseStreamMsg is answered with a GUCloseStreamMsg once the stream's pubs have drained
// to the txn.  The stream joins zd_stream_close until then, one record per close, so an
// arriving close retires the stream it names.
void x2write::CloseStreams() {
    ind_beg(x2write::_db_cd_stream_curs, stream, x2write::_db) {
        if (_db.cmdline.payload == command_x2write_payload_avsc || _db.cmdline.payload == command_x2write_payload_layout) {
            zd_stream_commit_Insert(stream);
            SendSync(stream);
        }
        SendClose(stream);
    }ind_end;
    ExitMaybe();
}

// Report every close that x2write sent and the gateway never confirmed, and fail the run.
// Call after MainLoop, when no further close can arrive.  The confirmation is the only
// evidence that the records got past the gateway, so a run ending with one outstanding
// must not report ordinary completion.
void x2write::ReportUnconfirmedClose() {
    ind_beg(x2write::_db_zd_stream_close_curs, stream, x2write::_db) {
        prerr("x2write.close_unconfirmed"
              <<Keyval("name",stream.name)
              <<Keyval("stream_id",lib_x2prot::StripEphemeralId(stream.next_id.stream_id))
              <<Keyval("comment","close never confirmed; the stream's last records may not have reached the txn"));
    }ind_end;
    if (!zd_stream_close_EmptyQ()) {
        algo_lib::_db.exit_code = 1;
    }
}

// True when the payload frames its messages with a newline.
bool x2write::DelimitedQ() {
    return _db.cmdline.payload == command_x2write_payload_text
        || _db.cmdline.payload == command_x2write_payload_keyval
        || _db.cmdline.payload == command_x2write_payload_ssim
        || _db.cmdline.payload == command_x2write_payload_x2msg
        || _db.cmdline.payload == command_x2write_payload_seqmsg
        || _db.cmdline.payload == command_x2write_payload_avsc
        || _db.cmdline.payload == command_x2write_payload_avro
        || _db.cmdline.payload == command_x2write_payload_layout
        || _db.cmdline.payload == command_x2write_payload_openacr
        || _db.cmdline.payload == command_x2write_payload_metric;
}

// Find the message at the read cursor of FDIN's input and report it through in_BindMsg,
// which bounds every length: a bin message is the bytes held, up to max_batch_size; a trafmsg
// message is a frame whose length its ams::MsgHeader names, refused below the header and
// above the buffer, with x2write.badframe saying why; a delimited message is a line with its
// newline, a line that fills the buffer ends it with EMSGSIZE, and a last line with no
// newline ends at end of input.
void x2write::in_ScanMsg(x2write::FFdin& fdin) {
    i32 avail = in_N(fdin);
    switch (_db.cmdline.payload) {
    case command_x2write_payload_bin: {
        if (avail > 0) {
            in_BindMsg(fdin, i64_Min(i64(avail), _db.cmdline.max_batch_size), 1);
        }
    }break;
    case command_x2write_payload_trafmsg: {
        if (avail >= ssizeof(ams::MsgHeader)) {
            ams::MsgHeader *hdr=(ams::MsgHeader*)(fdin.in_elems + fdin.in_start);
            // the length comes from the input and can hold any 32-bit value
            i64 length = i64(hdr->length);
            if (length < ssizeof(ams::MsgHeader) || length > in_Max(fdin)) {
                prerr("x2write.badframe"
                      <<Keyval("length",length)
                      <<Keyval("min",ssizeof(ams::MsgHeader))
                      <<Keyval("max",in_Max(fdin))
                      <<Keyval("comment","trafmsg length outside the range a frame can occupy"));
            }
            if (length > in_Max(fdin)) {
                fdin.in_eof = true;
                fdin.in_err = algo::FromErrno(E2BIG);
            }
            in_BindMsg(fdin, length, ssizeof(ams::MsgHeader));
        }
    }break;
    case command_x2write_payload_text:
    case command_x2write_payload_keyval:
    case command_x2write_payload_ssim:
    case command_x2write_payload_x2msg:
    case command_x2write_payload_seqmsg:
    case command_x2write_payload_avsc:
    case command_x2write_payload_avro:
    case command_x2write_payload_layout:
    case command_x2write_payload_openacr:
    case command_x2write_payload_metric: {
        char *hdr = (char*)(fdin.in_elems + fdin.in_start);
        i32 msglen = fdin.in_msglen;
        bool found = false;
        for (; msglen < avail; msglen += sizeof(char)) {
            if (hdr[msglen] == '\n') {
                ++msglen;
                found = true;
                break;
            }
        }
        // A line that fills the buffer has no end left to find.
        if (!found && msglen >= in_Max(fdin)) {
            fdin.in_eof = true;
            fdin.in_err = algo::FromErrno(EMSGSIZE);
        }
        // A last line with no newline ends at end of input.  The buffer must hold something, or
        // the fbuf never announces eof.  Bytes left from a refused read stay.
        if (!found && fdin.in_eof && fdin.in_err.value == 0 && avail > 0) {
            msglen = avail;
            found = true;
        }
        if (found) {
            in_BindMsg(fdin, msglen, 1);
        } else {
            fdin.in_msglen = msglen;
        }
    }break;
    default:{
        vrfy_("unknown payload format");
    }break;
    }
}

// Apply MSG, one x2write.Metric line, to the session's client metrics: the
// first line of a name defines the metric with the line's type, unit and label
// tuple, each line sets its value, and a line with undef set retires it.  The
// library sends what the lines change once the session is up
// (lib_x2cli::MetricDef).  A line that does not read as an x2write.Metric
// is ignored.
static void PubMetric(strptr msg) {
    x2write::Metric line;
    if (!x2write::Metric_ReadStrptrMaybe(line, msg)) {
        prerr("x2write.ignore"
              <<Keyval("msg",algo::LimitLengthEllipsis(msg,120))
              <<Keyval("comment","not an x2write.Metric"));
    } else {
        lib_x2cli::FMetric &metric = lib_x2cli::MetricDef(line.metric, x2_MetricTypeEnum(line.type.value), x2_UnitEnum(line.unit.value), line.label);
        if (line.undef) {
            lib_x2cli::MetricUndef(metric);
        } else {
            lib_x2cli::MetricSet(metric, line.value);
        }
    }
}

void x2write::PubMsg(strptr msg) {
    algo::ByteAry &data = _db.msgbuf;
    ary_RemoveAll(data);
    _db.timestamp_write = algo::CurrUnTime();
    switch (_db.cmdline.payload) {
    case command_x2write_payload_text:
    case command_x2write_payload_bin: {
        RawMsg_FmtAppend(data,algo::strptr_ToMemptr(msg));
    }break;
    case command_x2write_payload_keyval: {
        x2::KeyedFlags flags;
        if_exists_Set(flags,true);
        if_not_exists_Set(flags,true);
        algo::strptr key = Trimmed(Pathcomp(msg, ":LL"));
        algo::strptr val = Trimmed(Pathcomp(msg, ":LR"));
        if (algo::FindChar(msg,':') == -1 || key == "") {
            prerr("x2write.ignore"
                  <<Keyval("msg",algo::LimitLengthEllipsis(msg,120))
                  <<Keyval("comment","keyval line names no key"));
        } else {
            x2::AllocKeyedRecord(ary_GetAllocAppend(data), algo::UnTime(), flags, key, val);
        }
    }break;
    case command_x2write_payload_ssim: {
        // a del carries the row whose key it names, read off the tuple as for an insert, so the
        // flag is the whole difference
        SsimMsg_FmtAppend(data,_db.cmdline.del ? x2_SsimVerb_del : x2_SsimVerb_insert,msg);
    }break;
    case command_x2write_payload_trafmsg: {
        // binary message stream — TrafMsg data
        bool good=false;
        if (msg.n_elems >= ssizeof(ams::MsgHeader)) {
            ams::MsgHeader *hdr=(ams::MsgHeader*)msg.elems;
            if (msg.n_elems == i32(hdr->length)) {
                if (x2::TrafMsg *trafmsg=x2::TrafMsg_Castdown(*hdr)){
                    if (trafmsg->timestamps.x2traf.value != 0) {
                        trafmsg->timestamps.x2write = _db.timestamp_write;
                    }
                    TrafMsg_FmtAppend(data, trafmsg->stream_id, trafmsg->src, trafmsg->seq_x2traf, trafmsg->bytes_total, trafmsg->timestamps, payload_Get(*trafmsg));
                    good=true;
                }
            }
        }
        if (!good) {
            prerr("x2write.ignore"
                  <<Keyval("comment","bad trafmsg, ignored"));
        }
    }break;
    case command_x2write_payload_avsc: {
        // a schema is stored under its id, the hash of its canonical text, so a second write of an
        // id carries the same bytes; print the id, which a producer names in every record
        cstring canon;
        algo::ByteAry schemamsg;
        if (lib_avro::GetCanonText(Trimmed(msg), canon)) {
            x2::SchemaMsg &schema = *SchemaMsg_FmtByteAry(schemamsg, x2::Schemakind(x2_Schemakind_avsc), algo::strptr(), algo::strptr_ToMemptr(canon));
            x2::SchemaId id = lib_x2prot::GetSchemaId(schema);
            KeyedMsg_FmtAppend(data, algo::UnTime(), x2::KeyedFlags(), tempstr() << id, ary_Getary(schemamsg));
            prlog("x2write.schema" << Keyval("schema", id));
        } else {
            prerr("x2write.ignore"
                  <<Keyval("msg",algo::LimitLengthEllipsis(msg,120))
                  <<Keyval("comment","not JSON"));
        }
    }break;
    case command_x2write_payload_avro: {
        // one JSON record, encoded by the schema -avsc names into the body of an AvroMsg naming
        // that schema's id
        lib_json::FParser parser;
        bool parsed = lib_json::JsonParse(parser, Trimmed(msg)) && lib_json::JsonParse(parser, algo::strptr());
        algo::ByteAry body;
        cstring err;
        if (!parsed) {
            err << "not JSON";
        } else if (lib_avro::EncodeJson(*_db.c_avro, parser.root_node, body, err)) {
            AvroMsg_FmtAppend(data, _db.avro_id, ary_Getary(body));
        }
        if (ch_N(err) > 0) {
            prerr("x2write.ignore"
                  <<Keyval("msg",algo::LimitLengthEllipsis(msg,120))
                  <<Keyval("comment",err));
        }
    }break;
    case command_x2write_payload_layout: {
        // the layout of the ctype on the line, stored under its id, which is printed because a
        // producer names it in every record it lays out
        x2write::FLayout *layout = ind_layout_Find(Trimmed(msg));
        tempstr why(layout ? GetLayoutWhy(*layout) : (tempstr() << "-layout has no layout of this ctype"));
        algo::ByteAry schemamsg;
        if (ch_N(why) == 0) {
            x2::SchemaMsg &schema = *SchemaMsg_FmtByteAry(schemamsg, x2::Schemakind(x2_Schemakind_openacr), layout->ctype, algo::strptr_ToMemptr(GetLayoutText(*layout)));
            KeyedMsg_FmtAppend(data, algo::UnTime(), x2::KeyedFlags(), tempstr() << lib_x2prot::GetSchemaId(schema), ary_Getary(schemamsg));
            // the type number is asked for once the layout is committed, and printed then (AppmsgCb)
            layout->published = true;
        } else {
            prerr("x2write.ignore"
                  <<Keyval("msg",algo::LimitLengthEllipsis(msg,120))
                  <<Keyval("comment",why));
        }
    }break;
    case command_x2write_payload_openacr: {
        // One ssim message, encoded by its layout with the app's own type number
        // (lib_x2cli::AppmsgOut); a layout with no number refuses the line
        algo::ByteAry body;
        cstring err;
        x2write::FLayout *layout = EncodeOpenacr(Trimmed(msg), body, err);
        lib_x2cli::FAppmsg *appmsg = layout ? lib_x2cli::ind_appmsg_Find(layout->schema_id) : NULL;
        if (layout && (!appmsg || appmsg->type == 0)) {
            err << layout->ctype << " has no type number on the cluster: " << (appmsg ? strptr(appmsg->error) : strptr("not registered"));
        }
        if (layout && ch_N(err) == 0) {
            ary_Addary(data, ary_Getary(body));
        } else {
            prerr("x2write.ignore"
                  <<Keyval("msg",algo::LimitLengthEllipsis(msg,120))
                  <<Keyval("comment",err));
        }
    }break;
    case command_x2write_payload_metric: {
        PubMetric(msg);
    }break;
    case command_x2write_payload_x2msg:
    case command_x2write_payload_seqmsg: {
        // parse the ascii into a binary x2 message: for x2msg the payload of a cursor-sequenced
        // Seqmsg; for seqmsg a complete x2.Seqmsg that PubWrite sends verbatim
        if (ams::MsgHeaderMsgs_ReadMsgMaybe(msg, data)) {
        } else {
            // the reader builds in place and stops where the text made no sense, leaving a half-read
            // record that must not go out: a key-value record with no key wedges its store's index
            ary_RemoveAll(data);
            prerr("x2write.ignore"
                  <<Keyval("msg",algo::LimitLengthEllipsis(msg,120))
                  <<Keyval("comment","not recognized as a valid x2 message"));
        }
    }break;
    }
    if (data.ary_n > 0) {
        PubWrite(data);
    }
}

// Publish the input messages in hand, in order, while every stream is open on a connected
// gateway and every connection's out buffer has room.  FConn.out drains to the socket
// asynchronously, so pausing here bounds the buffer and lets an input file larger than
// memory stream through; without the gate out_WriteReserve grows FConn.out past 2GB and
// overflows its i32 index.  Every complete message in the input buffer goes in one pass,
// so a burst of small lines reaches the gateway in one write and its produces queue
// together, which lets the gateway pack them into one record.  The step re-fires each
// main-loop pass.
void x2write::cd_fdin_read_Step() {
    bool more = true;
    while (more) {
        FFdin *fdin = lib_x2cli::OutRoomQ() && lib_x2cli::PubReadyQ() ? cd_fdin_read_RotateFirst() : NULL;
        strptr msg = fdin ? in_GetMsg(*fdin) : strptr();
        more = fdin && fdin->in_msgvalid;
        if (more) {
            if (DelimitedQ() && EndsWithQ(msg,"\n")) {
                msg = FirstN(msg,ch_N(msg)-1);
            }
            if (msg.n_elems) {
                PubMsg(msg);
            }
            in_SkipMsg(*fdin);
        }
    }
}

// input eof
void x2write::cd_fdin_eof_Step() {
    if (FFdin *fdin = cd_fdin_read_RotateFirst()) {
        if (fdin->in_err.value != 0) {
            prerr("x2write.input_error"
                  <<Keyval("err",fdin->in_err)
                  <<Keyval("comment","input ended in error; not all of it was published"));
            algo_lib::_db.exit_code = 1;
        }
        fdin_Delete(*fdin);
        _db.eof = true;
        // every metric line is sent: one settle covers them all, since an ask after its
        // answer would start another
        if (_db.cmdline.payload == command_x2write_payload_metric) {
            lib_x2cli::MetricSettleAsk();
        }
        // all records are published; close the streams and exit once the gateway confirms the
        // pubs reached the txn
        CloseStreams();
    }
}

// The stream x2write holds under NAME, or NULL if it holds none.
static x2write::FStream *FindStreamName(algo::strptr name) {
    x2write::FStream *ret = NULL;
    ind_beg(x2write::_db_c_stream_curs, stream, x2write::_db) {
        if (stream.name == name) {
            ret = &stream;
            break;
        }
    }ind_end;
    return ret;
}

// app handler: stream opened.  Record the write handle and the seqno to publish from.
// stream_id is the handle the open returned: the real id for an append open, or the
// ephemeral id (lane axis filled) for a lane open.  end_seq is the stream eof at open
// time, the first seqno this client publishes, and x2write numbers strictly in sequence
// from there, so the gateway ignores a duplicate and rejects a gap.  A stream already
// held answers again when its gateway went away and lib_x2cli reopened it; the handle is
// the new session's and the seqno is the cluster's count now.
// The two counts can disagree, and that is a hole: records formatted into the dead
// gateway connection's out buffer were numbered here and never reached a sequencer, and
// the input cannot rewind.  Resuming at the cluster's count would make the stream read as
// contiguous with no reject naming the gap, so a cluster that holds less than this client
// sent ends the run.  The test detects a hole and does not prove its absence.  In lane
// mode the eof counts every writer's records, so a second writer covers this client's hole;
// a lane handle's seqno is per-connection, so a lane resume says what it cannot confirm
// and leaves the judgment to whoever reads the stream back.
void x2write::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    algo::strptr name = name_Getary(msg);
    FStream *have = FindStreamName(name);
    FStream &stream = have ? *have : x2write::stream_Alloc();
    if (!have) {
        stream.name = name;
        vrfy(stream_XrefMaybe(stream),algo_lib::_db.errtext);
    } else if (msg.end_seq < stream.next_id.seq.value) {
        ReqExit(tempstr()<<"x2write.gap"
                <<Keyval("name",stream.name)
                <<Keyval("held",msg.end_seq)
                <<Keyval("sent",stream.next_id.seq.value)
                <<Keyval("nrecord",stream.next_id.seq.value - msg.end_seq)
                <<Keyval("comment","records published into the outage reached no sequencer"));
    } else if (_db.cmdline.mode.value == x2_Openmode_lane) {
        prerr("x2write.resume_unverified"
              <<Keyval("name",stream.name)
              <<Keyval("held",msg.end_seq)
              <<Keyval("sent",stream.next_id.seq.value)
              <<Keyval("comment","a lane eof counts every writer, so this resume cannot confirm the stream is whole"));
    }
    stream.next_id = x2::SeqmsgId(msg.stream_id, algo::SeqType(msg.end_seq));

    // next_id carries the ephemeral write handle that x2write publishes on; log the real
    // stream id (lane axis stripped) and the first seqno, so the line is stable
    verblog("x2write.info "
            <<Keyval("name",stream.name)
            <<Keyval("stream_id",lib_x2prot::StripEphemeralId(stream.next_id.stream_id))
            <<Keyval("seq",stream.next_id.seq)
            <<Keyval("comment",have ? "stream reopened" : "stream added")
            );
    // a close or sync still pending here was owed by a session that no longer exists, and the
    // library has already sent both again on this one, ahead of this answer
}

// Open the input, once the streams are open and, with -payload:openacr, once every layout
// has its type number or a refusal.  -payload:metric opens no stream, so its
// input opens at the first login (AuthOkCb).  The input is opened once.
void x2write::StartInput() {
    bool metric = _db.cmdline.payload == command_x2write_payload_metric;
    bool streams = _db.stream_opened && c_stream_N() > 0
        && (_db.cmdline.payload != command_x2write_payload_openacr || lib_x2cli::AppmsgSettledQ());
    bool ready = zd_fdin_EmptyQ() && !_db.eof && (metric || streams);
    if (ready) {
        FFdin &fdin = fdin_Alloc();
        fdin_XrefMaybe(fdin);
        algo::Fildes fd = _db.cmdline.in_file=="-" ? algo::Fildes(0) : OpenRead(_db.cmdline.in_file, algo_FileFlags__throw);
        algo::SetBlockingMode(fd,false);
        in_BeginRead(fdin,fd);
    }
}

void x2write::In_GUEndRequestMsg(x2::GUEndRequestMsg&){
    bool metric = _db.cmdline.payload == command_x2write_payload_metric;
    _db.stream_opened = !metric;
    if (metric) {
        // no stream was asked for: the end is the gateway's answer to the metric settle
        ExitMaybe();
    } else if (c_stream_N()>0) {
        x2write::c_stream_QuickSort();
        ind_beg(x2write::_db_c_stream_curs,stream,x2write::_db){
            cd_stream_Insert(stream);
        }ind_end;
        if (_db.cmdline.payload == command_x2write_payload_openacr && !_db.appmsg_asked) {
            // each message goes out with its layout's number, so every layout gets one before input is read
            _db.appmsg_asked = true;
            ind_beg(x2write::_db_layout_curs, row, x2write::_db) if (ch_N(x2write::GetLayoutWhy(row)) == 0) {
                lib_x2cli::AppmsgRegister(x2write::GetLayoutText(row));
            }ind_end;
        }
        x2write::StartInput();
    } else {
        ReqExit(tempstr()<<"x2write: no streams were opened matching "<<strptr_ToSsim(_db.cmdline.stream));
    }
    if (!metric && _db.cmdline.progress > 0) {
        hook_Set0(_db.th_progress, ProgressReport);
        ThScheduleRecur(_db.th_progress, algo::ToSchedTime(x2write::_db.cmdline.progress));
    }
}

// Gateway ack handler for a sequenced publish.  An accepted write carries no ack, so a
// GUAckMsg means rejection.  Future_seqno, Bad_stream_identifier and
// Unsupported_operation are unrecoverable: the write was dropped and the producer cannot
// stay in sequence.  Duplicate_seqno counts as success, for older peers that still send it.
void x2write::In_GUAckMsg(x2::GUAckMsg &msg) {
    if (_db.cmdline.printacks) {
        prlog(msg);
    }
    u16 reason = msg.reason.value;
    if (reason != x2_Reason_Success && reason != x2_Reason_Duplicate_seqno) {
        ReqExit(tempstr()<<"x2write.reject"
                <<Keyval("stream_id",msg.stream_id)
                <<Keyval("seq",msg.beg_seq)
                <<Keyval("reason",msg.reason)
                <<Keyval("comment","publish rejected; not recoverable"));
    }
    ExitMaybe();
}

// The stream x2write holds on STREAM_ID, or NULL.  A close names the logical stream while a
// lane open hands back an ephemeral write handle, so strip the handle to the logical id
// before comparing.
static x2write::FStream *FindStream(x2::StreamId stream_id) {
    x2write::FStream *ret = NULL;
    ind_beg(x2write::_db_c_stream_curs, stream, x2write::_db) {
        if (lib_x2prot::StripEphemeralId(stream.next_id.stream_id) == stream_id) {
            ret = &stream;
            break;
        }
    }ind_end;
    return ret;
}

// A stream this client held was closed.  Only userreq is x2write's own close completing,
// and only it retires the stream it names.  Any other reason (preempted, revoked, deleted,
// partclose) means the gateway took the write role, which lib_x2cli reported as
// stream_closed; lib_x2cli then refuses every later publish, so x2write ends with exit
// code 1 because the unsent and in-flight records did not land.
void x2write::In_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg) {
    bool userreq = msg.reason.value == x2_Closereason_userreq;
    x2write::FStream *stream = FindStream(msg.stream_id);
    if (stream && userreq) {
        zd_stream_close_Remove(*stream);
    }
    if (stream && !userreq) {
        algo_lib::_db.exit_code = 1;
        ReqExit("");
    } else {
        ExitMaybe();
    }
}

// A sync answer MSG: STREAM's records end at the eof it states.  A stream that ends at 0
// has nothing to wait for (every input line was ignored) and is committed at once.
// Otherwise an eof watch reports how far the stream is committed, and the stream is done
// when that reaches the eof.
void x2write::In_GUSyncMsg(x2::GUSyncMsg &msg) {
    FStream *stream = FindStream(msg.stream_id);
    if (stream && zd_stream_commit_InLlistQ(*stream)) {
        stream->commit_eof = msg.eof;
        stream->synced = true;
        if (msg.eof == 0) {
            zd_stream_commit_Remove(*stream);
        } else {
            SendCommitWatch(*stream);
        }
    }
    ExitMaybe();
}

// An eof report MSG of a stream waiting for its commit: the stream is committed once the
// eof held at the cluster's acklevel reaches the eof the sync answered.  The first report
// can predate the last write, which the comparison against the synced eof rules out.
void x2write::In_GUEofMsg(x2::GUEofMsg &msg) {
    FStream *stream = FindStream(msg.stream_id);
    if (stream && zd_stream_commit_InLlistQ(*stream) && stream->synced && msg.eof_level.value >= stream->commit_eof) {
        verblog("x2write.committed"
                <<Keyval("name",stream->name)
                <<Keyval("eof",stream->commit_eof)
                <<Keyval("eof_level",msg.eof_level));
        zd_stream_commit_Remove(*stream);
    }
    ExitMaybe();
}

// -----------------------------------------------------------------------------

// h_msg: forward to the amc-generated x2write.In dispatch.
static void MsgCb(int& /*ctx*/, ams::MsgHeader &msg) {
    x2write::In_DispatchVoid(msg);
}

// h_auth_ok: open the streams on the first authentication only, and on a later one ask
// again for the eof watch of every stream waiting for its commit.  The library holds the
// open and a returning gateway re-opens its streams, so a second ask would bring a second
// end-of-request after the input ended; with no input file open that reads as "the opens
// are done" and would publish the whole input again at fresh seqnos.  An eof watch is a
// request of the session, by stream name, and went with that session, so the login is the
// moment to ask again.
// -payload:metric opens no stream: its lines go to the session's client metrics, so the
// input starts at the first login.
static void AuthOkCb() {
    bool metric = x2write::_db.cmdline.payload == command_x2write_payload_metric;
    if (metric) {
        x2write::StartInput();
    } else if (!metric && !lib_x2cli::OpenHeldQ()) {
        x2write::SendOpenStream();
    }
    ind_beg(x2write::_db_zd_stream_commit_curs, stream, x2write::_db) {
        if (stream.synced) {
            SendCommitWatch(stream);
        }
    }ind_end;
}

// Open the streams -stream names through the library, which places each on the gateway
// that the policy in -gw names and answers each open here on the connection that carries it.
void x2write::SendOpenStream() {
    lib_x2cli::OpenStream(NextRequestId(), _db.cmdline.mode, _db.cmdline.replica, _db.cmdline.stream);
}

void x2write::ProgressReport() {
    _db.report.time = algo::CurrUnTime();
    u64 dmsg   = _db.report.tot_msgs - _db.last_report.tot_msgs;
    u64 ddelay = algo::ToSecs(_db.report.tot_delay - _db.last_report.tot_delay);
    u64 dbps   = _db.report.tot_bytes - _db.last_report.tot_bytes;
    double dt  = algo::ToSecs(_db.report.time - _db.last_report.time);

    if (dt>0) {
        _db.report.msg_sec    = dmsg/dt;
        _db.report.delay_usec = ddelay*1e6/dmsg;
        _db.report.mb_sec  = dbps/1e6/dt;
        _db.report.elapsed    = algo::ToSecs(_db.report.time - _db.start_time);
        prlog(_db.report);
    }
    _db.last_report      = _db.report;
}

// Main routine
void x2write::Main() {
    vrfy(_db.cmdline.max_batch_size >= 1
         ,tempstr()<<"x2write.badarg"
         <<Keyval("max_batch_size",_db.cmdline.max_batch_size)
         <<Keyval("comment","must be at least 1 byte"));
    lib_x2cli::Init();
    lib_x2prot::LockFsid(lib_x2cli::_db.cmdline.fsid,_db.cmdline.fsid);
    if (_db.cmdline.payload == command_x2write_payload_avro) {
        LoadAvsc();
    }
    if (_db.cmdline.payload == command_x2write_payload_layout || _db.cmdline.payload == command_x2write_payload_openacr) {
        LoadLayout();
    }
    bool shm = ch_N(_db.cmdline.proc) > 0;
    if (!shm) {
        // Reach the gateway on the ext network.  -gw may list several gateways and a lost
        // connection rotates to the next.  Policy lb (default) keeps one connection unless its
        // gateway is loaded; home connects to the gateway on the node that appends the stream.
        lib_x2cli::InstallGwList(_db.cmdline.gw, lib_x2cli::TlsQ(_db.cmdline.tlsconf), "0-0", "ext");
    }
    if (_db.cmdline.stream == "") {
        if (_db.cmdline.payload == command_x2write_payload_text
            || _db.cmdline.payload == command_x2write_payload_bin
            || _db.cmdline.payload == command_x2write_payload_trafmsg
            || _db.cmdline.payload == command_x2write_payload_keyval
            ) {
            _db.cmdline.stream = "/public/anon";
        } else if (_db.cmdline.payload == command_x2write_payload_x2msg) {
            _db.cmdline.stream = "/sys/cmd";
        } else if (_db.cmdline.payload == command_x2write_payload_avsc || _db.cmdline.payload == command_x2write_payload_layout) {
            _db.cmdline.stream = "/sys/schema";
        }
    }

    _db.next_request_id = x2::RequestId(lib_ams::MakeProcId(ams_Proctype_x2write,_db.cmdline.worker_id,_db.cmdline.id),1);
    _db.report.id = tempstr() << _db.next_request_id.proc_id;
    _db.report.stream = tempstr() << _db.cmdline.stream;
    _db.report.gw = lib_x2cli::GwListStr();

    lib_x2cli::SetCred(_db.cmdline.user, _db.cmdline.r, _db.cmdline.token);
    // Configure lib_x2cli + wire hooks
    lib_x2cli::_db.cmdline.hb             = _db.cmdline.hb;
    lib_x2cli::_db.cmdline.hbtimeout      = _db.cmdline.hbtimeout;
    lib_x2cli::_db.cmdline.tlsconf_name   = _db.cmdline.tlsconf;
    lib_x2cli::_db.cmdline.env            = _db.cmdline.env;
    lib_x2cli::_db.cmdline.test_sig       = _db.cmdline.test_sig;
    lib_x2cli::_db.cmdline.conn_timeout   = _db.cmdline.conn_timeout;
    lib_x2cli::_db.cmdline.conn_backoff   = _db.cmdline.conn_backoff;
    lib_x2cli::_db.cmdline.conn_max_retry = _db.cmdline.conn_max_retry;
    lib_x2cli::_db.cmdline.quiet          = _db.cmdline.q;
    lib_x2cli::_db.cmdline.procname       = "x2write";
    // a file streams through in large bursts, so each connection may hold 64 MB before
    // the input waits (OutRoomQ)
    lib_x2cli::_db.high_water             = 64 << 20;
    static int h_msg_ctx;
    lib_x2cli::h_msg_Set2(h_msg_ctx, MsgCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::h_appmsg_Set0(x2write::AppmsgCb);

    lib_x2cli::BeginConnect(_db.cmdline.proc);
    _db.start_time = algo::CurrUnTime();
    _db.last_report.time = _db.start_time;
    MainLoop();
    ReportUnconfirmedClose();

    if (_db.cmdline.report || _db.cmdline.progress > 0) {
        algo::Refurbish(_db.last_report);
        _db.last_report.time = _db.start_time;
        ProgressReport();
    }
}
