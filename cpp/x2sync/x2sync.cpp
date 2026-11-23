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
// Target: x2sync (exe) -- X2 - Sync append-only files between a local directory and x2 streams
// Exceptions: yes
// Source: cpp/x2sync/x2sync.cpp
//
// x2sync copies files between a local directory and x2 streams, in the direction its
// two arguments name; the argument written x2:<path> is the stream side.  A file at
// <relpath> under the local root is the stream <path>/<relpath>, whose messages are
// x2.FileBlock blocks with their offsets.  This file holds what both directions share:
// the command line, the connection, each file's request bookkeeping and the inbound
// dispatch, which hands each message to send.cpp or recv.cpp.

#include "include/algo.h"
#include "include/x2sync.h"
#include "include/lib_x2cli.h"
#include "include/gen/x2rest_gen.h"
#include "include/gen/x2rest_gen.inl.h"

// The next request id this client stamps on a request, advancing the counter.
x2::RequestId x2sync::NextRequestId() {
    x2::RequestId ret = _db.next_request_id;
    _db.next_request_id.value++;
    return ret;
}

// The stream FILE is synced with: its relative path under the stream prefix.
tempstr x2sync::GetStreamName(x2sync::FFile &file) {
    return tempstr() << _db.prefix << "/" << file.relpath;
}

// The local path of RELPATH, relative to the local root; empty names the root.
tempstr x2sync::GetLocalPath(algo::strptr relpath) {
    tempstr ret;
    ret << _db.root;
    if (ch_N(relpath) > 0) {
        ret << "/" << relpath;
    }
    return ret;
}

// The relative path of NAME inside the relative directory RELDIR; empty RELDIR is the root.
tempstr x2sync::JoinRel(algo::strptr reldir, algo::strptr name) {
    tempstr ret;
    if (ch_N(reldir) > 0) {
        ret << reldir << "/";
    }
    ret << name;
    return ret;
}

// True once the current connection has authenticated, the first moment a request may
// go out on it.
bool x2sync::ConnReadyQ() {
    return lib_x2cli::_db.cur_conn != NULL && lib_x2cli::_db.cur_conn->connected;
}

// The request id that names no request.  A default x2.RequestId holds value 1, the
// first id handed out, so value 0, never handed out, stands for "none".
x2::RequestId x2sync::NoRequest() {
    return x2::RequestId(ams::ProcId(), 0);
}

// Make REQUEST_ID the request FILE waits on, so the answer finds the file through
// ind_file_req.  The index is keyed by this field, so this is the only place that
// assigns it.  A null REQUEST_ID leaves the file waiting on nothing.
void x2sync::SetRequest(x2sync::FFile &file, x2::RequestId request_id) {
    ind_file_req_Remove(file);
    file.request_id = request_id;
    if (request_id.value != 0) {
        ind_file_req_InsertMaybe(file);
    }
}

// Record STREAM_ID as the stream FILE's open answered with, so records and acks find
// the file through ind_file_stream.  A null STREAM_ID takes the file out of the index.
void x2sync::SetStream(x2sync::FFile &file, x2::StreamId stream_id) {
    ind_file_stream_Remove(file);
    file.stream_id = stream_id;
    if (x2::IdPresentQ(stream_id)) {
        ind_file_stream_InsertMaybe(file);
    }
}

// Put the request BUF holds on the current connection.  The out buffer grows to take it.
void x2sync::WriteRequest(algo::ByteAry &buf) {
    lib_x2cli::out_WriteReserve(*lib_x2cli::_db.cur_conn, buf.ary_elems, buf.ary_n);
}

// Open FILE's stream in MODE under a fresh request.  The call returns at once; the
// response records the stream id and eof, and the end-request that follows moves the
// file on (In_GUEndRequestMsg).
void x2sync::RequestOpen(x2sync::FFile &file, x2::Openmode mode) {
    SetStream(file, x2::StreamId());
    SetRequest(file, NextRequestId());
    file.state = x2sync::FileState(x2sync_FileState_wait_open);
    UGOpenStreamMsg_FmtByteAry(_db.msgbuf, file.request_id, mode, 'A', GetStreamName(file));
    WriteRequest(_db.msgbuf);
}

// Report that FILE cannot be synced, with COMMENT saying why, and stop working on it.
// The row stays in state fail, so a later event for the same path finds the verdict.
// The run exits nonzero.
void x2sync::FailFile(x2sync::FFile &file, algo::strptr comment) {
    prerr("x2sync.fail"
          <<Keyval("relpath",file.relpath)
          <<Keyval("stream",GetStreamName(file))
          <<Keyval("comment",comment));
    file.state = x2sync::FileState(x2sync_FileState_fail);
    SetRequest(file, NoRequest());
    cd_file_send_Remove(file);
    zd_file_close_Remove(file);
    algo_lib::_db.exit_code = 1;
}

// Leave the main loop once a -follow:N run has finished its work.  A following run
// never finishes, so this does nothing for it.
void x2sync::ExitMaybe() {
    if (!_db.cmdline.follow && _db.send) {
        SendExitMaybe();
    } else if (!_db.cmdline.follow) {
        RecvExitMaybe();
    }
}

// -----------------------------------------------------------------------------
// Inbound dispatch

// Output of a stream create.  The reply's status footer (x2rest.Cmdstat) says whether
// it succeeded; a refused one fails the file it was sent for.  Stderr text is printed
// as it arrives, so the refusal carries its reason.
void x2sync::In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg) {
    x2sync::FFile *file = ind_file_req_Find(msg.request_id);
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
    if (file != NULL && refused) {
        FailFile(*file, "stream create refused");
        ExitMaybe();
    }
}

// An open response.  In the receive direction the listing open answers once per stream
// under the prefix; any other response belongs to the one file whose open it answers,
// and records the stream id, the write handle and first seq of an append open, and the eof.
void x2sync::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    x2sync::FFile *file = ind_file_req_Find(msg.request_id);
    if (!_db.send && msg.request_id == _db.discover_id) {
        RecvListStream(msg);
    } else if (file != NULL) {
        SetStream(*file, lib_x2prot::StripEphemeralId(msg.stream_id));
        file->next_id = x2::SeqmsgId(msg.stream_id, algo::SeqType(msg.end_seq));
        file->end_seq = u64(msg.end_seq);
    }
}

// The gateway finished a request, and the file waiting on it moves to its next state.
// A create is followed by the append open.  An open that never answered with a stream
// was refused, and the file fails; otherwise the file's position is resolved, by
// reading the last block back when sending or starting the read when receiving.  The
// end of a last-block read makes a sending file live; the end of a bounded read
// finishes a receiving one.
void x2sync::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
    x2sync::FFile *file = ind_file_req_Find(msg.request_id);
    if (!_db.send && msg.request_id == _db.discover_id) {
        RecvListEnd();
    } else if (file == NULL) {
        // the request of a file that failed while it was out
    } else if (file->state == x2sync_FileState_wait_create) {
        RequestOpen(*file, x2::Openmode(x2_Openmode_append));
    } else if (file->state == x2sync_FileState_wait_open && !x2::IdPresentQ(file->stream_id)) {
        FailFile(*file, "stream open refused");
    } else if (file->state == x2sync_FileState_wait_open && _db.send) {
        SendOpenEnd(*file);
    } else if (file->state == x2sync_FileState_wait_open) {
        RecvFetch(*file);
    } else if (file->state == x2sync_FileState_wait_last) {
        SendLastEnd(*file);
    } else if (file->state == x2sync_FileState_live && !_db.send) {
        RecvFetchEnd(*file);
    }
    ExitMaybe();
}

// A message read from a file's stream.  During a sending file's resume it is the last
// block, whose end is where publishing continues; for a receiving file it is the next
// block to write.  A message that is not an x2.FileBlock means the stream holds
// something other than a synced file.
void x2sync::In_Txnmsg(x2::Txnmsg &msg) {
    x2sync::FFile *file = ind_file_stream_Find(x2::StreamOf(msg.stream_id));
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        x2::FileBlock *block = x2::FileBlock_Castdown(payload);
        if (file == NULL) {
            // a stream this client holds no file for
        } else if (block == NULL) {
            FailFile(*file, "the stream holds a message that is not an x2.FileBlock");
            ExitMaybe();
        } else if (file->state == x2sync_FileState_wait_last) {
            file->off = block->offset + u64(x2::payload_Getary(*block).n_elems);
        } else if (file->state == x2sync_FileState_live && !_db.send) {
            RecvBlock(*file, *block);
        }
    }ind_end;
}

// A publish the gateway refused.  A duplicate seq is a block that already landed, as
// a restart's overlap produces.  Any other refusal leaves the stream behind the file
// with no way to catch up in sequence, so the file fails.
void x2sync::In_GUAckMsg(x2::GUAckMsg &msg) {
    x2sync::FFile *file = ind_file_stream_Find(lib_x2prot::StripEphemeralId(msg.stream_id));
    u16 reason = msg.reason.value;
    if (file != NULL && reason != x2_Reason_Success && reason != x2_Reason_Duplicate_seqno) {
        FailFile(*file, tempstr() << "publish rejected: " << msg.reason);
        ExitMaybe();
    }
}

// A stream this client held was closed.  A userreq close is this client's own close
// completing at the end of a -follow:N send.  Any other reason means the stream was
// taken away (preempted or deleted), and the file fails.
void x2sync::In_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg) {
    x2sync::FFile *file = ind_file_stream_Find(lib_x2prot::StripEphemeralId(msg.stream_id));
    if (file != NULL && msg.reason.value == x2_Closereason_userreq) {
        zd_file_close_Remove(*file);
    } else if (file != NULL && file->state != x2sync_FileState_fail) {
        FailFile(*file, tempstr() << "stream taken away: " << msg.reason);
    }
    ExitMaybe();
}

// A path row from the receive direction's watch on the path table.
void x2sync::In_GUSsimMsg(x2::GUSsimMsg &msg) {
    if (!_db.send) {
        RecvWatchRow(msg);
    }
}

// -----------------------------------------------------------------------------
// lib_x2cli hooks

// h_msg: route every inbound message through this client's dispatch.  Under -v trace
// each protocol message as it arrives, but not a record, whose payload is file bytes.
static void MsgCb(int & /*ctx*/, ams::MsgHeader &msg) {
    if (algo_lib::_db.cmdline.verbose && !x2::Txnmsg_Castdown(msg)) {
        algo::MsgFmt fmt;
        tempstr out;
        lib_ams::PrintMsg(fmt, msg, out);
        verblog("in "<<out);
    }
    x2sync::In_DispatchVoid(msg);
}

// h_auth_ok: the connection may carry requests, so each direction starts, or restarts
// after a reconnect, every file it holds.
static void AuthOkCb() {
    if (x2sync::_db.send) {
        x2sync::SendStart();
    } else {
        x2sync::RecvStart();
    }
}

// Strip the x2: prefix and any trailing slash from ARG, the x2 side of the command
// line, leaving an absolute stream path.
static tempstr GetPrefix(algo::strptr arg) {
    algo::strptr ret = ch_RestFrom(arg, 3);
    while (ch_N(ret) > 1 && EndsWithQ(ret, "/")) {
        ret = FirstN(ret, ch_N(ret) - 1);
    }
    return tempstr() << ret;
}

// Strip any trailing slash from ARG, the local side of the command line.
static tempstr GetLocal(algo::strptr arg) {
    algo::strptr ret = arg;
    while (ch_N(ret) > 1 && EndsWithQ(ret, "/")) {
        ret = FirstN(ret, ch_N(ret) - 1);
    }
    return tempstr() << ret;
}

void x2sync::Main() {
    command::x2sync &cmd = _db.cmdline;
    bool src_x2 = StartsWithQ(cmd.src, "x2:");
    bool dst_x2 = StartsWithQ(cmd.dst, "x2:");
    vrfy(src_x2 != dst_x2
         ,tempstr()<<"x2sync.badarg"
         <<Keyval("src",cmd.src)
         <<Keyval("dst",cmd.dst)
         <<Keyval("comment","exactly one argument names the x2 side, as x2:<path>"));
    vrfy(cmd.block_kb >= 1
         ,tempstr()<<"x2sync.badarg"
         <<Keyval("block_kb",cmd.block_kb)
         <<Keyval("comment","a block holds at least one KB"));
    _db.send = dst_x2;
    _db.prefix = GetPrefix(dst_x2 ? cmd.dst : cmd.src);
    vrfy(StartsWithQ(_db.prefix, "/") && _db.prefix != "/"
         ,tempstr()<<"x2sync.badarg"
         <<Keyval("prefix",_db.prefix)
         <<Keyval("comment","the x2 side is an absolute path below the root"));

    lib_x2cli::Init();
    lib_x2cli::InstallGwList(cmd.gw, lib_x2cli::TlsQ(cmd.tlsconf), "0-0", "ext");
    lib_x2cli::SetCred(cmd.user, cmd.r, cmd.token);
    // heartbeats keep an idle connection alive: the gateway drops a silent one
    lib_x2cli::_db.cmdline.hb             = true;
    lib_x2cli::_db.cmdline.tlsconf_name   = cmd.tlsconf;
    lib_x2cli::_db.cmdline.conn_timeout   = cmd.conn_timeout;
    lib_x2cli::_db.cmdline.conn_backoff   = cmd.conn_backoff;
    lib_x2cli::_db.cmdline.conn_max_retry = cmd.conn_max_retry;
    lib_x2cli::_db.cmdline.quiet          = cmd.q;
    lib_x2cli::_db.cmdline.procname       = "x2sync";
    // a refused open is one file's failure, reported through its end-request, and must not
    // take down the connection every other file rides
    lib_x2cli::_db.cmdline.error_policy    = lib_x2cli::ErrorPolicy(lib_x2cli_ErrorPolicy_value_report);
    static int h_msg_ctx;
    lib_x2cli::h_msg_Set2(h_msg_ctx, MsgCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);

    tempstr local = GetLocal(dst_x2 ? cmd.src : cmd.dst);
    if (_db.send) {
        SendInit(local);
    } else {
        RecvInit(local);
    }
    lib_x2cli::BeginConnect();
    _db.next_request_id = x2::RequestId(lib_ams::_db.proc_id, 1);
    MainLoop();
    if (_db.send) {
        SendReportUnclosed();
    }
}
