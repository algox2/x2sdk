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
// Source: cpp/lib_x2cli/lib_x2cli.cpp
//
// per-connection state machine (request/openstream/fetch/publish),
// heartbeat handshake, and the inbound message dispatch.
//
// Placement: every stream opened through the library is attached to one gateway
// record, and that gateway's connection carries it.  A gateway record reconciles
// itself toward what is attached to it (cd_gw_reconcile): it closes a stream open on
// it that is attached elsewhere, opens an attached stream that is open nowhere, takes
// back the streams placed on it once it answers, and is dialed while it carries
// anything.  Moving a stream is attaching it to another gateway.  The attachment
// outlives the connection, so a stream waits for an unreachable gateway.
//

#include "include/algo.h"
#include "include/lib_x2cli.h"
#include "include/gen/command_gen.inl.h"
#include <sys/wait.h>
#include "include/lib_ams.h"
#include "include/lib_netio.h"
#include "include/lib_netio.inl.h"
#include "include/lib_x2prot.h"
#include <openssl/x509v3.h>
#include <arpa/inet.h>

// -----------------------------------------------------------------------------
// SSL error decoder; registered with algo_lib::errns for algo_Errns_ssl.
static void ssl_DecodeErr(algo_lib::FErrns &errns, i32 &err) {
    errns.outstr = ERR_error_string(err,NULL);
}

void lib_x2cli::Init() {
    algo_lib::FErrns &errns = *algo_lib::errns_Find(algo_Errns_ssl);
    decode_Set2(errns,errns,ssl_DecodeErr);
    _db.next_lib_request_id.value = u64(1) << 40;
}

void lib_x2cli::ssl_ctx_Cleanup() {
    if (_db.ssl_ctx) {
        SSL_CTX_free(_db.ssl_ctx);
        _db.ssl_ctx = NULL;
    }
}

void lib_x2cli::ssl_Cleanup(lib_x2cli::FConn &conn) {
    if (conn.ssl) {
        SSL_free(conn.ssl);
        conn.ssl = NULL;
        conn.in_ssl = NULL;
        conn.out_ssl = NULL;
    }
}

// -----------------------------------------------------------------------------
// Framing: locate one ams::MsgHeader at the head of conn.in.  A frame past 100 MB ends the
// input with E2BIG; the buffer grows to hold a smaller one, and in_BindMsg ends the input
// on a length below the header.
void lib_x2cli::in_ScanMsg(lib_x2cli::FConn &conn) {
    if (in_N(conn) >= ssizeof(ams::MsgHeader)) {
        ams::MsgHeader *hdr = (ams::MsgHeader*)(conn.in_elems + conn.in_start);
        i64 msglen = i64((*hdr).length);
        i64 maxmsg = 1*100*1000*1000;
        if (msglen > maxmsg) {
            // a buffer grown to twice its size can hold a frame the cap refuses
            conn.in_eof = true;
            conn.in_err = algo::FromErrno(E2BIG);
        } else {
            if (msglen > in_Max(conn)) {
                i32 newmax = i32(i64_Max(msglen, i64(in_Max(conn))*2));
                verblog("lib_x2cli: reallocating input buffer to "<<newmax);
                in_Realloc(conn, newmax);
            }
            in_BindMsg(conn, msglen, ssizeof(ams::MsgHeader));
        }
    }
}

// -----------------------------------------------------------------------------

// Return the next request id of the library's own, for the re-opens, closes and schema
// lookups it sends; they count from a base far above the apps' so the two sets never
// meet on one session.  An id carries the process's proc id, as an app's does
// (NextAppRequestId): a txn stamps a userproc's direct read with the writer of its lane and
// answers under that id (lib_x2prot::UserprocReadreqStamp), so a read under an id of
// another proc id never finds its answer.
x2::RequestId lib_x2cli::NextLibRequestId() {
    x2::RequestId ret(lib_ams::_db.proc_id, lib_x2cli::_db.next_lib_request_id.value);
    lib_x2cli::_db.next_lib_request_id.value++;
    return ret;
}

// Hand the gateway message MSG to the app: first to its requests (ReqIn), then, unless a
// request keeps it (FDb.untold), through h_msg, printed under the x2cli trace category.
// Every message the app hears passes here, so -trace:x2cli lists in order what lib_x2cli
// told its app, beside the login (lib_x2cli.auth_ok) and each lost connection
// (lib_x2cli.disconnected).  A message the library keeps as its own business
// (FDb.withhold) is not printed.  A path to h_msg that bypasses this function leaves the
// trace, and the x2_client.func step trace that reads it, blind to what the app was told.
void lib_x2cli::AppTell(ams::MsgHeader &msg) {
    // a record arrives with the app's own type numbers, on a copy (AppmsgIn)
    ams::MsgHeader &appmsg = lib_x2cli::AppmsgIn(msg);
    lib_x2cli::_db.untold = false;
    lib_x2cli::ReqIn_DispatchVoid(appmsg);
    bool told = !lib_x2cli::_db.untold;
    lib_x2cli::_db.untold = false;
    if (told && algo_lib_logcat_x2cli.enabled) {
        tempstr text;
        ams::MsgHeaderMsgs_PrintMsg(text, appmsg, appmsg.length);
        prcat(x2cli, text);
    }
    if (told) {
        lib_x2cli::h_msg_Call(appmsg);
    }
}

// Send MSG, one framed request of the library's, on CONN: print it under the verbose log
// category, then write it to the connection's outbound buffer.  Every request passes here
// but two: the login (UGAuthMsg), which carries the token and so is never printed, and the
// heartbeat, which would print once a second; an app's publish goes through PubWrite.
void lib_x2cli::SendMsg(lib_x2cli::FConn &conn, algo::memptr msg) {
    if (algo_lib_logcat_verbose.enabled) {
        tempstr text;
        ams::MsgHeaderMsgs_PrintMsg(text, *(ams::MsgHeader*)msg.elems, msg.n_elems);
        prcat(verbose, "out " << text);
    }
    lib_x2cli::out_WriteReserve(conn, msg.elems, msg.n_elems);
    lib_x2cli::ConnRoomSync(conn);
}

// Put CONN on FDb.zd_conn_full while its out-buffer holds the high-water mark or more
// (GetHighWater), and take it off once it holds less.  Every write the library makes to
// an out-buffer and every outflow calls this, so OutRoomQ reads one list.
void lib_x2cli::ConnRoomSync(lib_x2cli::FConn &conn) {
    if (i64(out_N(conn)) >= lib_x2cli::GetHighWater()) {
        lib_x2cli::zd_conn_full_Insert(conn);
    } else {
        lib_x2cli::zd_conn_full_Remove(conn);
    }
}

// The gateway CONN belongs to: the rotation entry that holds it.  NULL for a
// connection no entry claims, which is one already retired.
static lib_x2cli::FGw *ConnGw(lib_x2cli::FConn &conn) {
    return conn.p_gw;
}

// Make REQUEST_ID the id of the app's read on stream OS, the null id when OS carries no
// read.  This is the one place fetch_req changes, so FDb.ind_openstream_fetch holds each
// stream that carries a read, under that read's id.  The app picks the id, so two streams
// may share one.
void lib_x2cli::OpenstreamFetchSet(lib_x2cli::FOpenstream &os, x2::RequestId request_id) {
    ind_openstream_fetch_Remove(os);
    os.fetch_req = request_id;
    if (request_id != x2::RequestId()) {
        (void)ind_openstream_fetch_InsertMaybe(os);
    }
}

// The connection gateway GW is reachable on, or NULL while it has none that has
// finished authenticating, or while the one it has is hung up and waits to be retired.
static lib_x2cli::FConn *GwConn(lib_x2cli::FGw &gw) {
    lib_x2cli::FConn *conn = gw.p_conn;
    return conn && conn->connected && !conn->hangup ? conn : NULL;
}

// Put stream OS on the lists its attachment decides: its placement gateway's zd_away
// while it is attached to another gateway (GwAwayQ), and FDb.zd_unready while it is
// attached and the app may not publish on it: it is open on another gateway too
// (StreamSettledQ), or its gateway has no connection up (PubReadyQ).  Every change to
// p_gw, p_placement, a gateway's open of OS or its gateway's connection calls this.
static void StreamSync(lib_x2cli::FOpenstream &os) {
    bool away = os.p_placement && os.p_gw != os.p_placement;
    bool unready = os.p_gw && !(lib_x2cli::StreamSettledQ(os) && GwConn(*os.p_gw));
    if (away) {
        lib_x2cli::zd_away_Insert(*os.p_placement, os);
    } else if (os.p_placement) {
        lib_x2cli::zd_away_Remove(*os.p_placement, os);
    }
    if (unready) {
        lib_x2cli::zd_unready_Insert(os);
    } else {
        lib_x2cli::zd_unready_Remove(os);
    }
}

// The connection of gateway GW came up or went down: sync each stream attached there
// (StreamSync).  Cost: O(streams of GW), once per change of the connection.
static void GwSync(lib_x2cli::FGw &gw) {
    ind_beg(lib_x2cli::gw_zd_openstream_curs, os, gw) {
        StreamSync(os);
    }ind_end;
}

// Make CONN the connection of gateway GW, or give GW no connection when CONN is NULL.
// This is the one place a gateway's connection changes, so FGw.p_conn and FConn.p_gw
// always name each other, and the streams of both gateways are synced (GwSync).
void lib_x2cli::GwConnSet(lib_x2cli::FGw &gw, lib_x2cli::FConn *conn) {
    if (gw.p_conn) {
        gw.p_conn->p_gw = NULL;
    }
    lib_x2cli::FGw *other = conn ? conn->p_gw : NULL;
    if (other) {
        other->p_conn = NULL;
        GwSync(*other);
    }
    gw.p_conn = conn;
    if (conn) {
        conn->p_gw = &gw;
    }
    GwSync(gw);
}

// Hang up CONN: the client sends nothing more on it, and the eof step retires it.
static void ConnHangup(lib_x2cli::FConn &conn) {
    conn.hangup = true;
    lib_x2cli::CmdHangup(conn);
    lib_x2cli::cd_conn_eof_Insert(conn);
    if (conn.p_gw) {
        GwSync(*conn.p_gw);
    }
}

// Return gateway GW's open of stream OS, or NULL when GW's connection does not hold OS
// open.  A stream is open on one gateway, or two while it moves, so the walk is short.
static lib_x2cli::FGwstream *GwstreamFind(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw) {
    lib_x2cli::FGwstream *ret = NULL;
    ind_beg(lib_x2cli::openstream_zd_gwstream_curs, gwstream, os) {
        if (gwstream.p_gw == &gw) {
            ret = &gwstream;
        }
    }ind_end;
    return ret;
}

// TRUE when OPEN asks for the write role: a lane, append or held open.  The answer to
// such an open grants the session the stream's write role, and the answer to a read
// open the read role.
static bool WriteOpenQ(lib_x2cli::FOpen &open) {
    return open.mode.value != x2_Openmode_read && open.mode.value != x2_Openmode_parent;
}

// Delete NAME once no open names it and no stream carries it, so the name index
// (FDb.ind_openname) holds only the names something still uses.
static void OpennameDropMaybe(lib_x2cli::FOpenname &name) {
    if (lib_x2cli::zd_open_EmptyQ(name) && lib_x2cli::zd_openstream_EmptyQ(name)) {
        lib_x2cli::openname_Delete(name);
    }
}

// Queue gateway GW for a reconcile that walks every stream attached to it and every
// stream open on its connection (FGw.touch_all).  Use it for an event that can change
// what every stream there needs: a login, a lost connection, an attach, a redial.  An
// event about a stream open on GW and attached elsewhere walks GW whole too, because
// a gateway lists only the streams attached to it (GwTouch).
static void GwTouchAll(lib_x2cli::FGw &gw) {
    gw.touch_all = true;
    lib_x2cli::cd_gw_reconcile_Insert(gw);
}

// List stream OS for the next reconcile of the gateway it is attached to
// (FGw.zd_touch), and queue that gateway.  Use it for an event that changes what OS
// alone needs.  An app that opens N streams one at a time pays one stream's reconcile
// per answer, where a walk of the gateway would cost O(N) each and O(N^2) in all.
static void GwTouch(lib_x2cli::FOpenstream &os) {
    lib_x2cli::zd_touch_Insert(*os.p_gw, os);
    lib_x2cli::cd_gw_reconcile_Insert(*os.p_gw);
}

// List every stream on gateway GW's wait list (FGw.zd_touch_wait) for its next
// reconcile (GwTouch), and queue GW.  A stream waits there when only an open of GW not
// yet ended keeps it from a drop or a close.  The end of such an open calls this, and
// the reconcile decides each stream again.
static void GwTouchWait(lib_x2cli::FGw &gw) {
    while (lib_x2cli::FOpenstream *os = lib_x2cli::zd_touch_wait_RemoveFirst(gw)) {
        lib_x2cli::zd_touch_Insert(gw, *os);
    }
    lib_x2cli::cd_gw_reconcile_Insert(gw);
}

// Drop the roles of stream OS when the app's release left it unheld: nothing holds
// it, no close is owed, and no open or re-open that could answer it is out or owed a
// send.  One open on a connection keeps its roles until the reconcile closes it; one
// open nowhere keeps none.  While an open of its gateway is unfinished the drop
// waits, and the stream is listed on the gateway (FGw.zd_unheld) for the end of the
// last such open.
static void UnheldDrop(lib_x2cli::FOpenstream &os) {
    bool unfinished = !lib_x2cli::zd_open_unfinished_EmptyQ(*os.p_gw);
    bool free = lib_x2cli::zd_hold_EmptyQ(os) && !os.close_req && lib_x2cli::zd_reopen_EmptyQ(os);
    if (unfinished && free && !lib_x2cli::gw_zd_unheld_InLlistQ(os)) {
        lib_x2cli::zd_unheld_Insert(*os.p_gw, os);
    }
    if (!unfinished && free && lib_x2cli::zd_gwstream_EmptyQ(os)) {
        os.role_read = false;
        os.role_write = false;
    }
}

// OPEN stops being an unfinished open of its gateway: the gateway finished it, it
// moved to another gateway, or it is deleted.  An unfinished open may still select
// any stream of its gateway, so while one is there UnheldDrop leaves every stream's
// roles alone.  When OPEN was the gateway's last one and SETTLE is set, every stream
// there gets the drop it was owed.  Say open A holds stream s and open B of another
// name is out when the connection drops; the app releases A while B is out again, and
// s keeps its roles because B is unfinished until B ends.
// SETTLE is set where roles settle, at an open's end and at the app's release; a lost
// connection leaves every role as it is until the next login (FinishAuth), so a
// deletion or move there clears SETTLE.  The walk visits only the streams a drop
// waited on (FGw.zd_unheld), and the reconcile then decides the gateway's wait list
// (FGw.zd_touch_wait, GwTouchWait), so cost follows the streams released.
static void UnfinishedLeave(lib_x2cli::FOpen &open, bool settle) {
    lib_x2cli::FGw *gw = open.p_gw;
    if (gw && lib_x2cli::gw_zd_open_unfinished_InLlistQ(open)) {
        lib_x2cli::zd_open_unfinished_Remove(*gw, open);
        while (lib_x2cli::FOpenstream *os = settle && lib_x2cli::zd_open_unfinished_EmptyQ(*gw) ? lib_x2cli::zd_unheld_RemoveFirst(*gw) : NULL) {
            lib_x2cli::_db.trace.n_unheld_settle++;
            UnheldDrop(*os);
            // a stream left on no role may now close or drop
            GwTouch(*os);
        }
        // a stream whose drop waited for no unfinished open may drop now
        if (settle && lib_x2cli::zd_open_unfinished_EmptyQ(*gw)) {
            GwTouchWait(*gw);
        }
    }
}

// Delete OPEN, and the name it opened when nothing else uses that name.  SETTLE says
// whether the roles settle when OPEN was its gateway's last unfinished open
// (UnfinishedLeave).
static void OpenDelete(lib_x2cli::FOpen &open, bool settle) {
    lib_x2cli::FOpenname &name = *open.p_openname;
    UnfinishedLeave(open, settle);
    lib_x2cli::open_Delete(open);
    OpennameDropMaybe(name);
}

// Delete stream OS, and its name when nothing else uses that name.
static void OpenstreamDelete(lib_x2cli::FOpenstream &os) {
    lib_x2cli::FOpenname &name = *os.p_openname;
    lib_x2cli::openstream_Delete(os);
    OpennameDropMaybe(name);
}

// Return the hold OPEN has on stream OS, or NULL when OPEN holds no role on it.  A
// stream is held by a handful of opens at most, so the walk is short.
static lib_x2cli::FHold *HoldFind(lib_x2cli::FOpen &open, lib_x2cli::FOpenstream &os) {
    lib_x2cli::FHold *ret = NULL;
    ind_beg(lib_x2cli::openstream_zd_hold_curs, hold, os) {
        if (hold.p_open == &open) {
            ret = &hold;
        }
    }ind_end;
    return ret;
}

// Record that OPEN holds stream OS in the role OPEN's mode asks for, unless it holds
// it already.  The hold ends with the open (OpenEnd), and a stream that no open holds
// is closed on the gateway.
static void HoldAdd(lib_x2cli::FOpen &open, lib_x2cli::FOpenstream &os) {
    if (!HoldFind(open, os)) {
        lib_x2cli::FHold &hold = lib_x2cli::hold_Alloc();
        hold.p_open = &open;
        hold.p_openstream = &os;
        vrfy(lib_x2cli::hold_XrefMaybe(hold), algo_lib::_db.errtext);
        if (os.p_relocate) {
            lib_x2cli::zd_hold_relocate_Insert(open, hold);
        }
    }
}

// Return the hold that leads the write role of stream OS when WRITE, or its read role
// otherwise: the first open holding OS in that role.  A re-open of the role goes out in
// that open's mode and replica, and its answer reaches the app under that open's
// request id.  NULL when no open holds OS in that role.
static lib_x2cli::FHold *LeadHold(lib_x2cli::FOpenstream &os, bool write) {
    lib_x2cli::FHold *ret = NULL;
    ind_beg(lib_x2cli::openstream_zd_hold_curs, hold, os) {
        if (!ret && WriteOpenQ(*hold.p_open) == write) {
            ret = &hold;
        }
    }ind_end;
    return ret;
}

// TRUE when stream OS is read through a parent open: the open that leads its
// read role asked for parent.  Such a stream is the partition the open's streams
// live on, and only the gateway that answered knows which of them the session
// reads.  So the stream opens again when its open is sent again (ConnRetire),
// stays on the gateway that answered, and is read through that gateway, which
// passes the open's streams alone (SendFetch).
bool lib_x2cli::ParentStreamQ(lib_x2cli::FOpenstream &os) {
    lib_x2cli::FHold *lead = LeadHold(os, false);
    return lead && lead->p_open->mode.value == x2_Openmode_parent;
}

// True when a holder holds stream OS through the write role when WRITE, or
// the read role otherwise: an open of that role, or the app's owed close, which
// holds the stream through every role the client held until it is answered.
static bool NeedQ(lib_x2cli::FOpenstream &os, bool write) {
    bool closeneed = os.close_req && (write ? os.close_write : os.close_read);
    return LeadHold(os, write) != NULL || closeneed;
}

// Record the sync of stream OS that is out on gateway GW as a stray, when one is out,
// since the stream's write role there ended or left.  GW answers it all the same, and
// the answer is spent on the stray, never on a later sync of the stream (In_GUSyncMsg).
// The sync the app owes stays owed and goes out again where the write role opens next
// (StreamResend).
static void SyncStray(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw) {
    if (os.sync_req && os.sync_out) {
        lib_x2cli::FStray &stray = lib_x2cli::stray_Alloc();
        stray.p_openstream = &os;
        stray.p_gw = &gw;
        vrfy(lib_x2cli::stray_XrefMaybe(stray), algo_lib::_db.errtext);
    }
    os.sync_out = false;
}

// Drop the sync the app owes on stream OS, since its write role ended.  One that is
// out on gateway GW is a stray (SyncStray).
static void SyncDrop(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw) {
    SyncStray(os, gw);
    os.sync_req = false;
}

// Complete the app's owed close of OS once it holds the stream through no role and no
// open holds it: a gateway close or a refused re-open took what it held.  The app has
// heard why already.  A close that is out is still answered, and the app hears it.
static void CloseDone(lib_x2cli::FOpenstream &os) {
    if (os.close_req && !os.close_read && !os.close_write && lib_x2cli::zd_hold_EmptyQ(os)) {
        os.close_req = false;
        // the gateway, not the app, removed the last hold, so the library's own close of the
        // stream is quiet
        os.gw_seq = ++lib_x2cli::_db.act_seq;
    }
}

// Record that the connection of gateway GW holds stream OS open, and that its answer,
// naming the stream by HANDLE, granted the read role, and the write role too when
// WRITE.  Return TRUE when GW did not hold OS open before.
// A write answer's handle is the write handle, which a publish, a sync and a close
// name, so it replaces the one recorded; a read answer leaves it alone.  Every answer
// that opens a stream reaches here, so the records say where the stream is open.  A
// close out on GW stays out: when it is answered the session holds no role on the
// stream, and the reconcile opens it again if an open still holds it.  An answer that
// comes after the app's close was answered grants its role again (FGwstream.closed).
static bool StreamOn(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw, x2::StreamId handle, bool write) {
    lib_x2cli::FGwstream *gwstream = GwstreamFind(os, gw);
    bool ret = gwstream == NULL;
    if (!gwstream) {
        gwstream = &lib_x2cli::gwstream_Alloc();
        gwstream->p_openstream = &os;
        gwstream->p_gw = &gw;
        vrfy(lib_x2cli::gwstream_XrefMaybe(*gwstream), algo_lib::_db.errtext);
        StreamSync(os);
    }
    if (ret || write) {
        gwstream->handle = handle;
    }
    // every answer grants the read role, since x2gw grants it with every open, and a lane
    // or append answer the write role too
    gwstream->write = gwstream->write || write;
    gwstream->read = true;
    gwstream->closed = false;
    // an owed close holds every role granted until it is answered
    os.close_write = os.close_write || (os.close_req && write);
    os.close_read = os.close_read || os.close_req;
    os.role_write = os.role_write || write;
    os.write_refused = os.write_refused && !write;
    if (lib_x2cli::FLostwrite *lostwrite = write ? lib_x2cli::ind_lostwrite_Find(os.stream_id) : NULL) {
        lib_x2cli::lostwrite_Delete(*lostwrite);
    }
    os.role_read = true;
    lib_x2cli::WriteSettleWake(os);
    return ret;
}

// Tell the app the end of a read the library ended itself, REQUEST_ID on stream
// STREAM_ID, with RETCODE and TEXT, as it hears the gateway's own end: through the
// schema reader, the checkpoint sequence and AppTell.
static void FetchEndTell(x2::RequestId request_id, x2::StreamId stream_id, i32 retcode, algo::strptr text) {
    algo::ByteAry buf;
    x2::GUEndRequestMsg &end = *lib_x2cli::GUEndRequestMsg_FmtByteAry(buf, request_id, ams::ProcId(), retcode, text);
    lib_x2cli::SchemaReadEnd(stream_id, end);
    if (lib_x2cli::_db.c_ckpt) {
        lib_x2cli::CkptEndRequest(end);
    }
    lib_x2cli::AppTell(Castbase(end));
}

// Abort on gateway GW the read OS has out there, with TEXT: send the abort on GW's
// connection, unless the app's own abort is out already (fetch_aborted), and drop that
// gateway's records and end of the read from now on (FDb.abort) until the abort's answer
// or the loss of the connection.  This is the one place the library aborts a read.
static void AbortSend(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw, algo::strptr text) {
    lib_x2cli::FConn *conn = GwConn(gw);
    if (conn && !os.fetch_aborted) {
        algo::ByteAry buf;
        lib_x2cli::UGEndRequestMsg_FmtByteAry(buf, os.fetch_req, text);
        lib_x2cli::SendMsg(*conn, ary_Getary(buf));
    }
    lib_x2cli::FAbort &abort = lib_x2cli::abort_Alloc();
    abort.request_id = os.fetch_req;
    abort.stream_id = os.stream_id;
    abort.p_gw = &gw;
    vrfy_(lib_x2cli::abort_XrefMaybe(abort));
}

// End the read the library carries for OS, whose read re-open the gateway refused
// with no read open of OS left, or which the app aborts while it is out nowhere
// (FetchAbortCarry).  A read already out is aborted on the gateway (fetch_out), and
// its records and end from that gateway are dropped (FDb.abort) until the abort's
// answer or the loss of that connection.  The app hears the end with RETCODE and TEXT
// as it hears a gateway's end (FetchEndTell); NOW clear sends it from a step, so the
// app's hook never runs inside the app's call.
static void FetchEnd(lib_x2cli::FOpenstream &os, i32 retcode, algo::strptr text, bool now) {
    lib_x2cli::FConn *conn = os.p_gw ? GwConn(*os.p_gw) : NULL;
    bool out = conn && os.fetch_out;
    if (out) {
        AbortSend(os, *os.p_gw, "the read role was refused");
    }
    x2::RequestId request_id = os.fetch_req;
    lib_x2cli::OpenstreamFetchSet(os, x2::RequestId());
    os.fetch_out = false;
    os.fetch_aborted = false;
    if (now) {
        FetchEndTell(request_id, os.stream_id, retcode, text);
    } else {
        lib_x2cli::FFetchend &fetchend = lib_x2cli::fetchend_Alloc();
        fetchend.request_id = request_id;
        fetchend.stream_id = os.stream_id;
        fetchend.retcode = retcode;
        fetchend.text = text;
        lib_x2cli::cd_fetchend_Insert(fetchend);
    }
}

// Armed step: tell the app the end of the oldest read that the library ends and that
// waits on cd_fetchend, and forget it; one end a pass (FetchEndTell).  The list holds
// the ends of: a read the app aborted in its own call while out nowhere
// (FetchAbortCarry); one whose abort was lost with its connection (FetchEnd); one that
// took its whole range when its connection was lost (ConnRetire); and one out nowhere
// whose stream is dropped (GwDropOrphan).  Each carries its retcode, 1 or 0.
// Inserting the end arms the step, so the app's next pass of the loop hears it after
// any call that caused it has returned.
void lib_x2cli::cd_fetchend_Step() {
    if (lib_x2cli::FFetchend *fetchend = lib_x2cli::cd_fetchend_RemoveFirst()) {
        FetchEndTell(fetchend->request_id, fetchend->stream_id, fetchend->retcode, fetchend->text);
        lib_x2cli::fetchend_Delete(*fetchend);
    }
}

// Abort the read the library carries for stream OS (Fetch), which the app asked to
// end, with TEXT as the abort's text.  A read that is out goes to the gateway the
// stream is attached to, which is where it is out, and only that gateway's end of it
// completes the abort (In_GUEndRequestMsg).  The stream keeps the read until then, so
// a refused read role can still end it, and a move of the stream ends it at once
// (GwAttach).  A read out nowhere has nothing to abort and ends as a refused read ends
// (FetchEnd), so the app always hears one end, from a later step (cd_fetchend).
void lib_x2cli::FetchAbortCarry(lib_x2cli::FOpenstream &os, algo::strptr text) {
    lib_x2cli::FConn *conn = os.p_gw && os.fetch_out ? GwConn(*os.p_gw) : NULL;
    if (conn) {
        algo::ByteAry buf;
        lib_x2cli::UGEndRequestMsg_FmtByteAry(buf, os.fetch_req, text);
        lib_x2cli::SendMsg(*conn, ary_Getary(buf));
        os.fetch_aborted = true;
        os.abort_text = text;
    } else {
        // the app's own call ends the read, so the app hears it from a step
        FetchEnd(os, 1, text, false);
    }
}

// Settle REOPEN, the library's re-open of one role of a stream, once its request is
// over, and delete it.  When the gateway refused it, the refused role goes with the
// opens that held the stream through it; the other role's opens keep the stream.  A
// refused read role that leaves the stream no read open takes the read the library
// carries with it (FetchEnd).  A refused write role takes the owed sync with it,
// unanswered.  The re-open's end settles it, and so does the loss of its connection
// (ConnRetire).
// A reconcile sends no re-open of a role while one is out (ReopenDue), so the settling
// ends that wait, and it queues the reconcile of the gateway the stream is attached
// to.
static void ReopenSettle(lib_x2cli::FReopen &reopen) {
    lib_x2cli::FOpenstream &os = *reopen.p_openstream;
    if (os.p_gw) {
        GwTouch(os);
    }
    bool write = reopen.write;
    bool refused = reopen.refused;
    lib_x2cli::reopen_Delete(reopen);
    while (lib_x2cli::FHold *hold = refused ? LeadHold(os, write) : NULL) {
        lib_x2cli::hold_Delete(*hold);
    }
    if (refused) {
        os.gw_seq = ++lib_x2cli::_db.act_seq;
    }
    bool unread = refused && !write && !LeadHold(os, false);
    if (unread && os.fetch_req != x2::RequestId()) {
        FetchEnd(os, 1, algo::strptr(), true);
    }
    if (unread) {
        lib_x2cli::ReadStreamEnd(os.stream_id, "the read role was refused");
    }
    if (refused && write) {
        SyncDrop(os, *os.p_gw);
        os.close_write = false;
        os.role_write = false;
    } else if (refused) {
        os.close_read = false;
        os.role_read = false;
    }
    if (refused) {
        CloseDone(os);
    }
}

// The re-open of stream OS out for the write role when WRITE, or for the read role
// otherwise; NULL when there is none.
static lib_x2cli::FReopen *ReopenFind(lib_x2cli::FOpenstream &os, bool write) {
    lib_x2cli::FReopen *ret = NULL;
    ind_beg(lib_x2cli::openstream_zd_reopen_curs, reopen, os) {
        if (!ret && reopen.write == write) {
            ret = &reopen;
        }
    }ind_end;
    return ret;
}

// TRUE when a re-open of stream OS for the read role is out to gateway GW.
static bool ReadReopenOutQ(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw) {
    bool ret = false;
    ind_beg(lib_x2cli::openstream_zd_reopen_curs, reopen, os) {
        ret = ret || (!reopen.write && reopen.p_gw == &gw);
    }ind_end;
    return ret;
}

// Forget the open GWSTREAM records: its gateway's connection no longer holds the
// stream.  The stream is listed for the reconcile of the gateway it is attached to
// (GwTouch), which may open it, drop it or send the app's owed close.  The gateway
// the stream left is queued too, to hang up when it carries nothing more.
static void StreamOff(lib_x2cli::FGwstream &gwstream) {
    lib_x2cli::FGw &left = *gwstream.p_gw;
    lib_x2cli::FOpenstream &os = *gwstream.p_openstream;
    GwTouch(os);
    lib_x2cli::cd_gw_reconcile_Insert(left);
    lib_x2cli::gwstream_Delete(gwstream);
    StreamSync(os);
    lib_x2cli::WriteSettleWake(os);
}

// Ask the gateway on CONN to close the stream HANDLE names, the id that gateway
// answered the stream's open with, under a request id of the library's own.  The
// answer, a GUCloseStreamMsg, carries no request id.
static void SendClose(lib_x2cli::FConn &conn, x2::StreamId handle) {
    algo::ByteAry buf;
    lib_x2cli::UGCloseStreamMsg_FmtByteAry(buf, lib_x2cli::NextLibRequestId(), handle);
    lib_x2cli::SendMsg(conn, ary_Getary(buf));
}

// Attach OS to gateway GW, which then carries it, and queue GW and the gateway OS
// leaves for their reconcile.  The stream is open on GW once GW's reconcile has opened
// it, after it is open on no other gateway.
// What the app has out on the gateway the stream leaves is settled here, because a
// connection's retire settles only streams still attached to it:
// - a read out there is aborted there and its answers dropped from here on
//   (FDb.abort); it is owed a send again, and the stream's first answer on GW sends it
//   from the position consumed (StreamReread);
// - a read the app is aborting there ends now (FetchEnd), and that gateway's answers
//   to it are dropped;
// - a read out there that took its whole range ends now with retcode 0, told from a
//   step (FetchEnd);
// - a sync out there becomes that gateway's stray (SyncStray), and the owed sync goes
//   out again on GW (StreamResend);
// - the app's close out there becomes that gateway's close, whose answer is withheld,
//   and the app's close goes out again on GW, so the app hears one answer.
static void GwAttach(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw) {
    lib_x2cli::FGw *from = os.p_gw && os.p_gw != &gw ? os.p_gw : NULL;
    lib_x2cli::FConn *conn = from ? GwConn(*from) : NULL;
    lib_x2cli::FGwstream *there = from ? GwstreamFind(os, *from) : NULL;
    bool delivered = from && os.fetch_out && !os.fetch_aborted && os.fetch_next.value >= os.fetch_end;
    bool abort = conn && os.fetch_out && !os.fetch_aborted && !delivered;
    if (delivered) {
        FetchEnd(os, 0, algo::strptr(), false);
    }
    if (abort) {
        AbortSend(os, *from, algo::strptr("the stream moved to another gateway"));
    }
    if (from && os.fetch_aborted) {
        FetchEnd(os, 1, os.abort_text, true);
    }
    if (from) {
        os.fetch_out = false;
        SyncStray(os, *from);
    }
    if (there && os.close_out) {
        there->closing = true;
        there->quiet = true;
        there->write = false;
        there->read = false;
        os.role_write = false;
        os.role_read = false;
    }
    if (from) {
        os.close_out = false;
    }
    // both gateways walk every stream at their next reconcile, so the stream leaves the
    // old one's lists of streams owed one
    if (os.p_gw) {
        lib_x2cli::zd_openstream_Remove(*os.p_gw, os);
        lib_x2cli::zd_touch_Remove(*os.p_gw, os);
        lib_x2cli::zd_touch_wait_Remove(*os.p_gw, os);
        GwTouchAll(*os.p_gw);
    }
    // a drop that waited on the old gateway's unfinished opens is the new gateway's to
    // settle
    bool unheld = os.p_gw && lib_x2cli::gw_zd_unheld_InLlistQ(os);
    if (unheld) {
        lib_x2cli::zd_unheld_Remove(*os.p_gw, os);
    }
    os.p_gw = &gw;
    lib_x2cli::zd_openstream_Insert(gw, os);
    StreamSync(os);
    GwTouchAll(gw);
    if (unheld) {
        UnheldDrop(os);
    }
}

// Ask the gateway on CONN where the stream HANDLE names ends, once every publish sent
// on CONN before the sync is sequenced.  HANDLE is the id that gateway answered the
// stream's open with.  The answer, a GUSyncMsg, names the stream by its real id.
static void SendSync(lib_x2cli::FConn &conn, x2::StreamId handle) {
    algo::ByteAry buf;
    lib_x2cli::UGSyncMsg_FmtByteAry(buf, handle);
    lib_x2cli::SendMsg(conn, ary_Getary(buf));
}

// Make GW the gateway OS returns to after a handover.
static void GwPlacementSet(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw) {
    if (os.p_placement) {
        lib_x2cli::zd_placement_Remove(*os.p_placement, os);
        lib_x2cli::zd_away_Remove(*os.p_placement, os);
    }
    os.p_placement = &gw;
    lib_x2cli::zd_placement_Insert(gw, os);
    StreamSync(os);
}

// TRUE while any stream OPEN holds still has its first answer withheld because the
// stream is being placed on another gateway (FOpen.zd_hold_relocate).  The app reads
// the open's end-of-request as "every stream is open", so the end waits on this.
static bool RelocatePendingQ(lib_x2cli::FOpen &open) {
    return !lib_x2cli::zd_hold_relocate_EmptyQ(open);
}

// Put each hold of stream OS on its open's zd_hold_relocate while OS is being placed on
// another gateway (p_relocate), and take it off once OS is not.  Every change to
// p_relocate, and a new hold, calls this.
static void RelocateSync(lib_x2cli::FOpenstream &os) {
    ind_beg(lib_x2cli::openstream_zd_hold_curs, hold, os) {
        if (os.p_relocate) {
            lib_x2cli::zd_hold_relocate_Insert(*hold.p_open, hold);
        } else {
            lib_x2cli::zd_hold_relocate_Remove(*hold.p_open, hold);
        }
    }ind_end;
}

// The app has had its first answer for OS, or will not get one.  Once the last stream
// of an open holding OS is past this point, the end-of-request the gateway sent that
// open meanwhile is owed to the app (zd_open_end).
static void WithheldEnd(lib_x2cli::FOpenstream &os) {
    os.p_relocate = NULL;
    RelocateSync(os);
    ind_beg(lib_x2cli::openstream_zd_hold_curs, hold, os) {
        lib_x2cli::FOpen &open = *hold.p_open;
        if (!RelocatePendingQ(open) && open.end_held) {
            open.end_held = false;
            lib_x2cli::zd_open_end_Insert(open);
        }
    }ind_end;
}

// Queue gateway GW for its reconcile once the wait since its connection was lost is
// over; the reconcile dials it if it still carries anything.
static void GwRetryFire(lib_x2cli::FGw &gw) {
    GwTouchAll(gw);
}

// Return how long gateway GW must still wait before its next dial: what is left of
// conn_backoff since its last dial, or zero once that has passed.  The wait counts
// from the dial, not from the end of a connection, because two timers dial gateways
// (the rotation's reconnect and each gateway's redial wait) and a connection that
// ends at once would let them land together.  So every dial of a gateway comes at
// least conn_backoff after the one before.
static algo::SchedTime DialWait(lib_x2cli::FGw &gw) {
    algo::SchedTime due = gw.dial_time + algo::ToSchedTime(lib_x2cli::_db.cmdline.conn_backoff);
    return gw.dial_time.value != 0 && due > algo_lib::_db.clock ? due - algo_lib::_db.clock : algo::SchedTime();
}

// TRUE when gateway OTHER makes a better spare than RET, the best one found so far:
// any gateway is better than none, and a connected one is better than one that is not, so work handed
// over goes to a gateway that can take it now.
static bool SpareBetterQ(lib_x2cli::FGw &other, lib_x2cli::FGw *ret) {
    return !ret || (GwConn(other) && !GwConn(*ret));
}

// Attach every stream FROM carries to TO.  Each stream answers to the app again with
// TO's own write handle and the sequence number the cluster holds, so a producer goes
// on publishing there.  This is the one place a gateway's streams move to another.
static void GwHandOver(lib_x2cli::FGw &from, lib_x2cli::FGw &to) {
    while (lib_x2cli::FOpenstream *os = lib_x2cli::zd_openstream_First(from)) {
        GwAttach(*os, to);
    }
}

// TRUE while a stream whose placement gateway is PLACEMENT is attached to another
// gateway (FGw.zd_away).
static bool GwAwayQ(lib_x2cli::FGw &placement) {
    return !lib_x2cli::zd_away_EmptyQ(placement);
}

// TRUE while gateway GW is wanted: it is the control gateway, which carries the app's
// own requests; a stream is attached to it or still open on it; a stream placed on it
// is away and its login brings the stream back; it holds its node's metric
// subscription; or the app pins it (GwPin).
static bool GwWantQ(lib_x2cli::FGw &gw) {
    return &gw == lib_x2cli::_db.c_main || lib_x2cli::zd_openstream_N(gw) > 0 || lib_x2cli::zd_gwstream_N(gw) > 0 || GwAwayQ(gw) || gw.msub || gw.pinned;
}

// TRUE when CONN is the control gateway's connection: the one the app's own requests
// go out on, whose login the app hears of and whose loss spends the retry budget.
// Every other connection is the library's own, except one to a pinned gateway
// (GwPin), whose login the app hears of too.
static bool ControlConnQ(lib_x2cli::FConn &conn) {
    lib_x2cli::FGw *gw = ConnGw(conn);
    return gw && gw == lib_x2cli::_db.c_main;
}

// TRUE when CONN belongs to a gateway the app pins (GwPin) other than the control
// gateway.  The app hears of every end of such a connection, a failed dial as well as
// a loss after login, because a pinned gateway spends no retry budget and only the
// app can decide that it has waited long enough.
static bool PinnedConnQ(lib_x2cli::FConn &conn) {
    lib_x2cli::FGw *gw = ConnGw(conn);
    return gw && gw->pinned && gw != lib_x2cli::_db.c_main;
}

// TRUE when gateway GW is known to run on node NODEIDX.  A gateway named by its
// address has no node until its connect answer or the gateway table names it.
static bool GwNodeQ(lib_x2cli::FGw &gw, u16 nodeidx) {
    return gw.proc_id.value != 0 && ams::nodeidx_Get(gw.proc_id) == nodeidx;
}

// The gateway to take over from GW when GW will not answer: another entry of the
// rotation, the best by SpareBetterQ, and when NODE, one on GW's node.  NULL when the set
// holds no such gateway, and the work then waits for GW.  The streams of GW go to any
// spare; the metric subscription of GW's node goes to a spare on that node.
static lib_x2cli::FGw *GwSpare(lib_x2cli::FGw &gw, bool node) {
    lib_x2cli::FGw *ret = NULL;
    u16 nodeidx = ams::nodeidx_Get(gw.proc_id);
    ind_beg(lib_x2cli::_db_zd_gw_curs, other, lib_x2cli::_db) {
        bool here = !node || GwNodeQ(other, nodeidx);
        bool better = &other != &gw && here && SpareBetterQ(other, ret);
        if (better) {
            ret = &other;
        }
    }ind_end;
    return ret;
}

// Return the gateway of the set that holds the metric subscription of node NODEIDX,
// or NULL while none does.
static lib_x2cli::FGw *MsubHolder(u16 nodeidx) {
    lib_x2cli::FGw *ret = NULL;
    ind_beg(lib_x2cli::_db_zd_gw_curs, gw, lib_x2cli::_db) {
        if (gw.msub && GwNodeQ(gw, nodeidx)) {
            ret = &gw;
        }
    }ind_end;
    return ret;
}

// Make gateway TO the holder of its node's metric subscription, taking it from FROM
// when FROM is given.  This is the one place a gateway's msub changes.  The caller
// queues the reconcile that acts on the move: TO's dials TO or sends the subscription
// on its session, and FROM's hangs FROM up once nothing else wants it.
static void MsubAssign(lib_x2cli::FGw *from, lib_x2cli::FGw &to) {
    if (from) {
        from->msub = false;
    }
    to.msub = true;
}

// Make gateway GW the holder of its node's metric subscription when the app holds a
// subscription, GW's node is known, and no gateway of that node holds it yet.
// SubscribeMetric queues the rotation from its head, the control gateway, so the node
// the app is connected to gets its subscription on the connection it already has.
static void MsubPlace(lib_x2cli::FGw &gw) {
    bool known = gw.proc_id.value != 0;
    if (lib_x2cli::MsubQ() && known && !gw.msub && !MsubHolder(ams::nodeidx_Get(gw.proc_id))) {
        MsubAssign(NULL, gw);
    }
}

// Send the app's metric subscription on CONN, the connection of a gateway that holds
// its node's subscription.  The rate goes first, so the feed's first paced report
// honors it, then the subscribe under the app's request id.  A session belongs to its
// connection, so each connection is sent the subscription once, and a new connection
// to the same gateway is sent it again.
static void MsubSend(lib_x2cli::FConn &conn) {
    algo::ByteAry buf;
    lib_x2cli::UGSetWatchRateMsg_FmtByteAry(buf, lib_x2cli::_db.msub.rate);
    lib_x2cli::SendMsg(conn, ary_Getary(buf));
    lib_x2cli::UGSubscribeMetricRegxMsg_FmtByteAry(buf, lib_x2cli::_db.msub.request_id, false, false, lib_x2cli::_db.msub.regx);
    lib_x2cli::SendMsg(conn, ary_Getary(buf));
    conn.msub = true;
}

// Send on CONN, the connection of gateway GW, the re-open of the write role of stream
// OS when WRITE, and of its read role otherwise: a literal open of the stream's
// resolved name, under a request id of the library's.  The write role goes out in the
// mode and replica of the first write open holding the stream, and in append mode when
// only the owed close holds it; the read role goes out as a read.  The answer reaches
// the app under the request id of the open that leads that role by then.  The re-open
// stays on GW until it ends or GW's connection is lost.
static void SendReopen(lib_x2cli::FConn &conn, lib_x2cli::FGw &gw, lib_x2cli::FOpenstream &os, bool write) {
    lib_x2cli::FHold *lead = LeadHold(os, write);
    x2::Openmode mode = lead ? lead->p_open->mode : x2::Openmode(write ? x2_Openmode_append : x2_Openmode_read);
    char replica = lead ? lead->p_open->replica : 'A';
    lib_x2cli::FReopen &reopen = lib_x2cli::reopen_Alloc();
    reopen.request_id = lib_x2cli::NextLibRequestId();
    reopen.p_openstream = &os;
    reopen.p_gw = &gw;
    reopen.write = write;
    vrfy(lib_x2cli::reopen_XrefMaybe(reopen), algo_lib::_db.errtext);
    algo::ByteAry buf;
    lib_x2cli::UGOpenStreamMsg_FmtByteAry(buf, reopen.request_id, mode, replica, os.name);
    lib_x2cli::SendMsg(conn, ary_Getary(buf));
}

// Send on CONN, the connection of the control gateway GW, every open owed a send
// (zd_open_send), each under the app's own request id, and make GW the gateway each
// open went to.  The answers and the end then reach the app from GW.
static void OpenSendDrain(lib_x2cli::FConn &conn, lib_x2cli::FGw &gw) {
    while (lib_x2cli::FOpen *open = lib_x2cli::zd_open_send_RemoveFirst()) {
        // the open stays unfinished, on GW now; the gateway it leaves may be left with none
        if (open->p_gw != &gw) {
            UnfinishedLeave(*open, false);
        }
        if (open->p_gw) {
            lib_x2cli::zd_open_Remove(*open->p_gw, *open);
            lib_x2cli::zd_open_unfinished_Remove(*open->p_gw, *open);
        }
        open->p_gw = &gw;
        lib_x2cli::zd_open_Insert(gw, *open);
        lib_x2cli::zd_open_unfinished_Insert(gw, *open);
        algo::ByteAry buf;
        lib_x2cli::UGOpenStreamMsg_FmtByteAry(buf, open->request_id, open->mode, open->replica, open->name);
        lib_x2cli::SendMsg(conn, ary_Getary(buf));
    }
}

// TRUE while OPEN is out on gateway GW's connection and the gateway has not finished
// it, so each stream it matches is answered there again.
static bool OpenInFlightQ(lib_x2cli::FOpen &open, lib_x2cli::FGw &gw) {
    return open.p_gw == &gw && !open.ended && !lib_x2cli::zd_open_send_InLlistQ(open);
}

// TRUE while some open is out on gateway GW's connection and the gateway has not
// finished it.  Such an open may yet select any stream, because a pattern or a link
// names streams only the gateway resolves.  The walk visits the unfinished opens
// (FGw.zd_open_unfinished), a handful, where the gateway's opens grow with every open
// the app holds.
static bool GwOpenPendingQ(lib_x2cli::FGw &gw) {
    bool ret = false;
    ind_beg(lib_x2cli::gw_zd_open_unfinished_curs, open, gw) {
        ret = ret || OpenInFlightQ(open, gw);
    }ind_end;
    return ret;
}

// True when an open of the write role when WRITE, or of the read role otherwise, is
// out on gateway GW and could select stream OS, released or not: its answer may open
// the role, so no re-open of it goes out meanwhile.  Only the opens of the stream's
// name (FOpenname.zd_open) and the few patterns (FDb.zd_open_pattern) are compared.
static bool RoleInFlightQ(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw, bool write) {
    bool ret = false;
    ind_beg(lib_x2cli::openname_zd_open_curs, open, *os.p_openname) {
        ret = ret || (OpenInFlightQ(open, gw) && WriteOpenQ(open) == write);
    }ind_end;
    ind_beg(lib_x2cli::_db_zd_open_pattern_curs, open, lib_x2cli::_db) {
        if (!ret && OpenInFlightQ(open, gw) && WriteOpenQ(open) == write) {
            ret = algo_lib::Regx_Match(open.regx, os.name);
        }
    }ind_end;
    return ret;
}

// At the end of an open or a re-open on gateway GW, a role of stream OS attached
// there that is not open on the connection lapses when no holder holds it and nothing
// out could answer it.
static void RoleSettle(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw) {
    lib_x2cli::FGwstream *here = GwstreamFind(os, gw);
    bool wlive = (here && here->write) || NeedQ(os, true) || RoleInFlightQ(os, gw, true) || ReopenFind(os, true);
    bool rlive = (here && here->read) || NeedQ(os, false) || RoleInFlightQ(os, gw, false) || ReopenFind(os, false);
    os.role_write = os.role_write && wlive;
    os.role_read = os.role_read && rlive;
}

// Say which roles of stream OS gateway GW may re-open now: WDUE for the write role and
// RDUE for the read role.  A role is due when a holder holds the stream through it
// (NeedQ), no answer that grants it came on GW's session, and no re-open of it is out.
// GW may re-open the stream when it is attached there, open on no other gateway, and
// no close of it is out or answered there.  A role whose leading open, or another open
// that could answer it, is out on GW is left to that open's answer.  Both roles may be
// re-opened at once, each under its own id.
static void ReopenDue(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &gw, bool &wdue, bool &rdue) {
    lib_x2cli::FGwstream *here = GwstreamFind(os, gw);
    bool alone = lib_x2cli::zd_gwstream_N(os) == (here ? 1 : 0);
    bool ready = alone && !(here && (here->closing || here->closed));
    lib_x2cli::FHold *wlead = LeadHold(os, true);
    lib_x2cli::FHold *rlead = LeadHold(os, false);
    wdue = ready && NeedQ(os, true) && !(here && here->write) && !ReopenFind(os, true)
        && !(wlead && OpenInFlightQ(*wlead->p_open, gw)) && !RoleInFlightQ(os, gw, true);
    // a parent read opens again when its open is sent again, and a re-open by
    // the stream's name would open the partition itself (ParentStreamQ)
    rdue = ready && NeedQ(os, false) && !(here && here->read) && !ReopenFind(os, false)
        && !(rlead && OpenInFlightQ(*rlead->p_open, gw)) && !RoleInFlightQ(os, gw, false)
        && !lib_x2cli::ParentStreamQ(os);
}

// Return true when GWSTREAM, a gateway's open of a stream, is one whose close the app
// already had answered there and that no open holds there any more, or that belongs
// elsewhere: the gateway holds no role on it, so it leaves the gateway without a close.
static bool GwstreamClosedOrphanQ(lib_x2cli::FGwstream &gwstream) {
    lib_x2cli::FOpenstream &os = *gwstream.p_openstream;
    bool gone = lib_x2cli::zd_hold_EmptyQ(os) || os.p_gw != gwstream.p_gw;
    return gwstream.closed && gone;
}

// Return a stream open on gateway GW that leaves GW without a close
// (GwstreamClosedOrphanQ), or NULL when there is none.
static lib_x2cli::FGwstream *GwClosedOrphan(lib_x2cli::FGw &gw) {
    lib_x2cli::FGwstream *ret = NULL;
    ind_beg(lib_x2cli::gw_zd_gwstream_curs, gwstream, gw) {
        if (!ret && GwstreamClosedOrphanQ(gwstream)) {
            ret = &gwstream;
        }
    }ind_end;
    return ret;
}

// Return true when stream OS is held by nothing and asked for by nothing: no open
// holds it, no close of it is owed, the client holds no role on it, no read of it is
// out, it is open on no gateway, and no re-open of it is out.  A stray sync's answer
// is still spent on the stream's row, so a stray counts as a role.
static bool StreamOrphanQ(lib_x2cli::FOpenstream &os) {
    bool role = os.role_read || os.role_write || !lib_x2cli::zd_stray_EmptyQ(os);
    return !role && !os.fetch_out && lib_x2cli::zd_hold_EmptyQ(os) && !os.close_req && lib_x2cli::zd_gwstream_EmptyQ(os) && lib_x2cli::zd_reopen_EmptyQ(os);
}

// Drop stream OS when it is held and asked for by nothing (StreamOrphanQ) and no
// unfinished open of its gateway could select it, which UNFINISHED says.  A stream that
// only an unfinished open keeps goes on its gateway's wait list (FGw.zd_touch_wait),
// whose streams the end of an open there lists for the reconcile again (GwTouchWait).
// A stream still open somewhere waits for its close to be answered (StreamOff).
// The stream may still carry the app's read.  The gateway keeps a session's fetches
// past a close, so while the read is out on the connection the stream stays.  Once the
// read is out nowhere, after the loss of the connection, no login opens the stream
// again, so the stream is dropped and the read ends with it, with retcode 1
// (FetchEnd).  The app hears the end from a step, because a connection's retire drops
// streams here and runs inside the app's CancelConnect too.
static void StreamDropMaybe(lib_x2cli::FOpenstream &os, bool unfinished) {
    lib_x2cli::FGw &gw = *os.p_gw;
    lib_x2cli::_db.trace.n_reconcile_stream++;
    bool orphan = StreamOrphanQ(os);
    lib_x2cli::zd_touch_wait_Remove(gw, os);
    if (orphan && unfinished) {
        lib_x2cli::zd_touch_wait_Insert(gw, os);
    } else if (orphan) {
        if (os.fetch_req != x2::RequestId()) {
            FetchEnd(os, 1, algo::strptr(), false);
        }
        lib_x2cli::ReadStreamEnd(os.stream_id, "the stream was dropped");
        OpenstreamDelete(os);
    }
}

// Drop every stream attached to gateway GW that nothing holds and nothing asks for
// (StreamDropMaybe).
static void GwDropOrphan(lib_x2cli::FGw &gw) {
    // an open not finished yet, out or owed a send, may select the stream again
    bool unfinished = !lib_x2cli::zd_open_unfinished_EmptyQ(gw);
    ind_beg(lib_x2cli::gw_zd_openstream_delcurs, os, gw) {
        StreamDropMaybe(os, unfinished);
    }ind_end;
}

// Return true when stream OS is held by nothing on the connection that has it open: no
// open holds it, no re-open of it is out, and no close of it is owed or out.
static bool StreamUnheldQ(lib_x2cli::FOpenstream &os) {
    return lib_x2cli::zd_hold_EmptyQ(os) && lib_x2cli::zd_reopen_EmptyQ(os) && !os.close_req && !os.close_out;
}

// Return true when the connected gateway of GWSTREAM, its open of a stream, closes it:
// the stream is attached elsewhere, or it is held by nothing (StreamUnheldQ) and no
// open out on the gateway could select it again, which PENDING says; and no close of
// it is out or answered there.
static bool GwstreamCloseDueQ(lib_x2cli::FGwstream &gwstream, bool pending) {
    lib_x2cli::FOpenstream &os = *gwstream.p_openstream;
    bool away = os.p_gw != gwstream.p_gw;
    bool orphan = StreamUnheldQ(os) && !pending;
    return (away || orphan) && !gwstream.closing && !gwstream.closed;
}

// Close GWSTREAM, its gateway's open of a stream, on CONN, that gateway's connection,
// when the close is due (GwstreamCloseDueQ with PENDING).  A stream attached there that
// only an open out keeps from its close goes on the gateway's wait list
// (FGw.zd_touch_wait) for the end of that open.
static void GwstreamCloseMaybe(lib_x2cli::FConn &conn, lib_x2cli::FGwstream &gwstream, bool pending) {
    lib_x2cli::FOpenstream &os = *gwstream.p_openstream;
    lib_x2cli::FGw &gw = *gwstream.p_gw;
    lib_x2cli::_db.trace.n_reconcile_stream++;
    bool away = os.p_gw != &gw;
    bool idle = !gwstream.closing && !gwstream.closed;
    if (GwstreamCloseDueQ(gwstream, pending)) {
        // what the app had out here when the stream moved was settled at the move (GwAttach):
        // an app close out here is this close
        SendClose(conn, gwstream.handle);
        gwstream.closing = true;
        gwstream.quiet = os.gw_seq > os.app_seq;
        // the close drops both roles here: nothing holds them any more, and an orphan's owed
        // sync goes with them
        gwstream.write = false;
        gwstream.read = false;
        os.role_write = false;
        os.role_read = false;
        if (!away) {
            SyncDrop(os, gw);
        }
    } else if (!away && idle && StreamUnheldQ(os)) {
        lib_x2cli::zd_touch_wait_Insert(gw, os);
    }
}

// Return true when the app's close of stream OS goes out on the next connection of its
// gateway: the stream is open nowhere, held by nothing and on no role, and its close is
// owed and not out (CloseStream).
static bool StreamCloseOwedQ(lib_x2cli::FOpenstream &os) {
    bool nowhere = lib_x2cli::zd_gwstream_EmptyQ(os) && lib_x2cli::zd_hold_EmptyQ(os) && lib_x2cli::zd_reopen_EmptyQ(os)
        && !os.role_read && !os.role_write;
    return nowhere && os.close_req && !os.close_out;
}

// Send on CONN, the connection of gateway GW, what stream OS attached there owes it:
// the app's close of a stream open nowhere (StreamCloseOwedQ), and a re-open of each
// role that is due (ReopenDue).
static void StreamReopenMaybe(lib_x2cli::FConn &conn, lib_x2cli::FGw &gw, lib_x2cli::FOpenstream &os) {
    lib_x2cli::_db.trace.n_reconcile_stream++;
    // the app's close of a stream open nowhere and held by nothing waited for this connection
    // (CloseStream): nothing will open the stream to carry it, so it goes out now
    if (StreamCloseOwedQ(os)) {
        SendClose(conn, os.stream_id);
        os.close_out = true;
        os.gw_seq = ++lib_x2cli::_db.act_seq;
    }
    bool wdue = false;
    bool rdue = false;
    ReopenDue(os, gw, wdue, rdue);
    if (wdue) {
        SendReopen(conn, gw, os, true);
    }
    if (rdue) {
        SendReopen(conn, gw, os, false);
    }
}

// Check, when X2CLI_CHECK is set (FDb.check), that gateway GW, reconciled on connection
// CONN or on none when NULL, left no stream that a walk of every stream would act on.
// A reconcile that walks only the streams owed one (FGw.zd_touch) is right only when
// every event that changes what a stream needs lists that stream.  The check throws
// naming the gateway and the stream.  It walks every stream, so it runs in tests alone.
static void GwReconcileCheck(lib_x2cli::FGw &gw, lib_x2cli::FConn *conn) {
    bool unfinished = !lib_x2cli::zd_open_unfinished_EmptyQ(gw);
    bool pending = GwOpenPendingQ(gw);
    ind_beg(lib_x2cli::gw_zd_openstream_curs, os, gw) {
        bool wdue = false;
        bool rdue = false;
        if (conn) {
            ReopenDue(os, gw, wdue, rdue);
        }
        bool drop = StreamOrphanQ(os) && !unfinished;
        bool owed = conn && StreamCloseOwedQ(os);
        vrfy(!drop && !owed && !wdue && !rdue, tempstr() << "lib_x2cli.reconcile_check"
             << Keyval("gw", gw.proc_id)
             << Keyval("stream", os.name)
             << Keyval("drop", drop)
             << Keyval("close", owed)
             << Keyval("wdue", wdue)
             << Keyval("rdue", rdue)
             << Keyval("comment", "a reconcile of the streams owed one skipped a stream that was due one"));
    }ind_end;
    if (conn) {
        ind_beg(lib_x2cli::gw_zd_gwstream_curs, gwstream, gw) {
            bool close = GwstreamCloseDueQ(gwstream, pending) || GwstreamClosedOrphanQ(gwstream);
            vrfy(!close, tempstr() << "lib_x2cli.reconcile_check"
                 << Keyval("gw", gw.proc_id)
                 << Keyval("stream", gwstream.p_openstream->name)
                 << Keyval("comment", "a reconcile of the streams owed one skipped a close that was due"));
        }ind_end;
        ind_beg(lib_x2cli::gw_zd_placement_curs, os, gw) {
            vrfy(os.p_gw == &gw, tempstr() << "lib_x2cli.reconcile_check"
                 << Keyval("gw", gw.proc_id)
                 << Keyval("stream", os.name)
                 << Keyval("comment", "a reconcile of the streams owed one left a placed stream away"));
        }ind_end;
    }
}

// Bring gateway GW toward what is attached to it.  GW forgets every stream that it closed
// itself and that nothing holds there (StreamOff), then drops every attached stream that
// no open holds and that is open nowhere (GwDropOrphan).
//
// With an authenticated connection, GW sends the opens owed to it as the control gateway,
// takes back every placed stream that a handover attached elsewhere, and closes every
// stream open on it that is attached elsewhere or that no open holds, once no open is out
// on its connection.  The close comes first, because the gateway answers a close only once
// every publish on its connection has reached a sequencer, and an earlier open elsewhere
// would find the cluster's count short.  Then it re-opens every role that a holder holds
// and the stream lacks (ReopenDue).
//
// Without a connection, GW is dialed while it is wanted, no redial wait is armed and the
// client is not leaving.  Any other gateway that carries streams is dialed once its wait
// since the last dial is over (DialWait); a gateway no longer wanted is hung up quietly.
// The app's metric subscription attaches to one gateway per node (MsubPlace).
//
// The walk covers every stream of GW when an event queued it that can change what every
// stream needs (FGw.touch_all, GwTouchAll), else the streams listed in FGw.zd_touch
// (GwTouch).  Under X2CLI_CHECK, GwReconcileCheck verifies the short walk against a full one.
static void GwReconcile(lib_x2cli::FGw &gw) {
    bool all = gw.touch_all;
    gw.touch_all = false;
    // a stream the gateway closed, and that nothing holds there, leaves the gateway first
    // (StreamOff), so the drop below finds it open nowhere in this same pass
    if (all) {
        while (lib_x2cli::FGwstream *done = GwClosedOrphan(gw)) {
            StreamOff(*done);
        }
    } else {
        ind_beg(lib_x2cli::gw_zd_touch_curs, os, gw) {
            lib_x2cli::FGwstream *here = GwstreamFind(os, gw);
            if (here && GwstreamClosedOrphanQ(*here)) {
                StreamOff(*here);
            }
        }ind_end;
    }
    // a walk of every stream decides again which of them wait
    if (all) {
        lib_x2cli::zd_touch_RemoveAll(gw);
        lib_x2cli::zd_touch_wait_RemoveAll(gw);
        GwDropOrphan(gw);
    } else {
        bool unfinished = !lib_x2cli::zd_open_unfinished_EmptyQ(gw);
        ind_beg(lib_x2cli::gw_zd_touch_delcurs, os, gw) {
            StreamDropMaybe(os, unfinished);
        }ind_end;
    }
    MsubPlace(gw);
    lib_x2cli::FConn *conn = GwConn(gw);
    bool main_due = &gw == lib_x2cli::zd_gw_First() && algo_lib::bh_timehook_InBheapQ(lib_x2cli::_db.backoff);
    bool want = GwWantQ(gw);
    bool hang = gw.p_conn && !want;
    lib_x2cli::FConn *live = hang ? NULL : conn;
    if (hang) {
        if (!gw.p_conn->hangup) {
            ConnHangup(*gw.p_conn);
        }
    } else if (conn) {
        if (&gw == lib_x2cli::_db.c_main) {
            OpenSendDrain(*conn, gw);
        }
        if (&gw == lib_x2cli::_db.c_main && !conn->metric) {
            lib_x2cli::MetricRestate(*conn);
        }
        if (all) {
            ind_beg(lib_x2cli::gw_zd_placement_curs, os, gw) {
                if (os.p_gw != &gw) {
                    if (!lib_x2cli::_db.cmdline.quiet) {
                        prerr(lib_x2cli::_db.cmdline.procname<<".gw_return"
                              <<Keyval("name",os.name)
                              <<Keyval("from",os.p_gw->proc_id)
                              <<Keyval("to",gw.proc_id)
                              <<Keyval("comment","the stream's placement gateway answers again"));
                    }
                    GwAttach(os, gw);
                }
            }ind_end;
        }
        bool pending = GwOpenPendingQ(gw);
        if (all) {
            ind_beg(lib_x2cli::gw_zd_gwstream_curs, gwstream, gw) {
                GwstreamCloseMaybe(*conn, gwstream, pending);
            }ind_end;
            ind_beg(lib_x2cli::gw_zd_openstream_curs, os, gw) {
                StreamReopenMaybe(*conn, gw, os);
            }ind_end;
        } else {
            ind_beg(lib_x2cli::gw_zd_touch_curs, os, gw) {
                if (lib_x2cli::FGwstream *here = GwstreamFind(os, gw)) {
                    GwstreamCloseMaybe(*conn, *here, pending);
                }
            }ind_end;
            ind_beg(lib_x2cli::gw_zd_touch_curs, os, gw) {
                StreamReopenMaybe(*conn, gw, os);
            }ind_end;
        }
        if (gw.msub && !conn->msub) {
            MsubSend(*conn);
        }
    } else if (!gw.p_conn && want && !algo_lib::bh_timehook_InBheapQ(gw.retry) && !main_due && !lib_x2cli::_db.leaving) {
        lib_x2cli::GwDialMaybe(gw);
    }
    lib_x2cli::zd_touch_RemoveAll(gw);
    if (!all && !gw.touch_all && lib_x2cli::_db.check) {
        GwReconcileCheck(gw, live);
    }
}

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
void lib_x2cli::cd_gw_reconcile_Step() {
    if (lib_x2cli::FGw *gw = lib_x2cli::cd_gw_reconcile_RemoveFirst()) {
        GwReconcile(*gw);
    }
}

// Call FN on each stream attached to gateway GW that open OPEN could select: the
// streams of its name for a literal open (FOpenname.zd_openstream), and every stream of
// GW for a pattern.
static void OpenSelectWalk(lib_x2cli::FOpen &open, lib_x2cli::FGw &gw, void (*fn)(lib_x2cli::FOpenstream &os, lib_x2cli::FOpen &open)) {
    if (lib_x2cli::zd_open_pattern_InLlistQ(open)) {
        ind_beg(lib_x2cli::gw_zd_openstream_curs, os, gw) {
            if (algo_lib::Regx_Match(open.regx, os.name)) {
                fn(os, open);
            }
        }ind_end;
    } else {
        ind_beg(lib_x2cli::openname_zd_openstream_curs, os, *open.p_openname) {
            if (os.p_gw == &gw) {
                fn(os, open);
            }
        }ind_end;
    }
}

// Settle the roles that the end of OPEN could leave unanswerable (RoleSettle): those of
// the streams attached to its gateway that its answer could name.  A literal open settles
// the streams of its name alone.  A pattern settles every stream of the gateway, and not
// only those its pattern matches, since the answer may name a stream of another name, a
// container's child or a bookmark's target.
static void OpenRoleSettle(lib_x2cli::FOpen &open) {
    lib_x2cli::FGw &gw = *open.p_gw;
    if (lib_x2cli::zd_open_pattern_InLlistQ(open)) {
        ind_beg(lib_x2cli::gw_zd_openstream_curs, os, gw) {
            RoleSettle(os, gw);
        }ind_end;
    } else {
        ind_beg(lib_x2cli::openname_zd_openstream_curs, os, *open.p_openname) {
            if (os.p_gw == &gw) {
                RoleSettle(os, gw);
            }
        }ind_end;
    }
}

// Mark stream OS as acted on when the app released OPEN, which could select it.
static void OpenActMark(lib_x2cli::FOpenstream &os, lib_x2cli::FOpen &open) {
    os.app_seq = open.release_seq;
}

// List stream OS for its gateway's reconcile (GwTouch) at the end of OPEN, which could
// select it: the end may leave its roles unanswerable, its close due or the stream an
// orphan.
static void OpenTouch(lib_x2cli::FOpenstream &os, lib_x2cli::FOpen &open) {
    (void)open;
    GwTouch(os);
}

// End request OPEN: its holds go with it, and a stream no other open holds is closed
// on every gateway it is open on, by that gateway's reconcile.  An open still out on
// its gateway is kept, released, until its end arrives, because the gateway goes on
// answering it; a stream it answers meanwhile is held by nothing and closes the same
// way.
// The gateway keeps one read role and one write role per stream and session, and a
// close drops both.  So a stream stays open while any open holds it, and the close goes
// out only when the last hold ends and no open out on that connection could select the
// stream again.  A stream whose gateway is unreachable is dropped without a close,
// which the gateway's idle sweep settles.  The app ended the open, so the closes of its
// streams are told.
static void OpenEnd(lib_x2cli::FOpen &open) {
    // the app acts on the holds now, and on those of every stream the open answers after
    // its release
    open.release_seq = ++lib_x2cli::_db.act_seq;
    // a stream the open answered counts as acted on even when a gateway close already took
    // the open's hold of it
    if (open.p_gw) {
        OpenSelectWalk(open, *open.p_gw, OpenActMark);
    }
    // a stream the open held may be left unheld (UnheldDrop); deleting the open below may
    // end its gateway's last unfinished open (UnfinishedLeave)
    while (lib_x2cli::FHold *hold = lib_x2cli::zd_hold_First(open)) {
        lib_x2cli::FOpenstream &os = *hold->p_openstream;
        // the release changes what this stream needs alone, so the gateway it is attached to
        // decides it again; a gateway the stream is merely open on closes it whoever holds it
        GwTouch(os);
        // the app removed this hold, so the close of the stream is told
        os.app_seq = open.release_seq;
        lib_x2cli::hold_Delete(*hold);
        UnheldDrop(os);
    }
    lib_x2cli::zd_open_end_Remove(open);
    open.end_held = false;
    if (open.p_gw && OpenInFlightQ(open, *open.p_gw)) {
        open.released = true;
    } else {
        OpenDelete(open, true);
    }
}

// Delete CONN.  The gateway it served keeps what is attached to it: each stream open on
// the connection is open nowhere now, so nothing publishes on it until a reconcile
// opens it again, and a re-open the connection carried is answered by nobody, because
// its request id belonged to the session that ended.
// A request the app made on this gateway keeps its streams too.  An open of two streams
// that loses its connection between the answers leaves the app holding one stream and
// waiting for the other and for the end, and nothing the app does after the next login
// asks for either.  So every open the gateway had not finished is owed a send, and the
// control gateway sends it again at its login (OpenSendDrain); its answers re-open the
// streams the request already holds, and its end reaches the app.
// A parent open is owed whole even after it ended, because only the gateway that answered
// knows which of the partition's streams the session reads: no reconcile re-opens it by
// name, and no placement moves it.  The retire queues the gateway for its reconcile
// whether the link dropped or the client hung up, and settles the re-opens and the strays
// the connection carried.
static void ConnRetire(lib_x2cli::FConn &conn) {
    lib_x2cli::CmdDisconnect(conn);
    ind_beg(lib_x2cli::conn_zd_pubcredit_curs, pubcredit, conn) {
        lib_x2cli::WriteWakeCredit(pubcredit);
    }ind_end;
    if (lib_x2cli::FGw *gw = ConnGw(conn)) {
        GwConnSet(*gw, NULL);
        // a key query out on the connection is lost with it, and goes out again where its
        // stream is attached, once that gateway is connected
        lib_x2cli::ReadConnLost(conn.conn);
        // the ends of the reads the library aborted on this gateway are lost with its
        // connection; one aborted on another gateway is kept
        while (lib_x2cli::FAbort *abort = lib_x2cli::zd_abort_First(*gw)) {
            lib_x2cli::abort_Delete(*abort);
        }
        while (lib_x2cli::FGwstream *gwstream = lib_x2cli::zd_gwstream_First(*gw)) {
            // a close this connection carried is lost with it, so the stream is free to open where
            // it is attached, and x2write's gap check judges what the drop cost
            StreamOff(*gwstream);
        }
        // the strays' answers are lost with the connection, wherever their streams are attached
        while (lib_x2cli::FStray *stray = lib_x2cli::zd_stray_First(*gw)) {
            lib_x2cli::stray_Delete(*stray);
        }
        // the re-opens the connection carried are answered by nobody now, wherever their
        // streams are attached; a refused one is settled as its end would have settled it
        while (lib_x2cli::FReopen *reopen = lib_x2cli::zd_reopen_First(*gw)) {
            ReopenSettle(*reopen);
        }
        ind_beg(lib_x2cli::gw_zd_openstream_curs, os, *gw) {
            // a read out that took its whole range waits only for the gateway's end, which the
            // connection took with it
            bool delivered = os.fetch_out && !os.fetch_aborted && os.fetch_next.value >= os.fetch_end;
            // a close or a read out on the connection is lost with it, and goes out again with the
            // stream's first answer
            os.close_out = false;
            os.fetch_out = false;
            // an aborted read is lost with its abort, so the loss ends it; the app hears the end from
            // a step, because the retire runs inside the app's CancelConnect too
            if (os.fetch_aborted) {
                FetchEnd(os, 1, os.abort_text, false);
            } else if (delivered) {
                FetchEnd(os, 0, algo::strptr(), false);
            }
            // a sync out is lost with the connection; it stays owed while the write role lasts, and
            // goes out again with the first answer
            os.sync_out = false;
        }ind_end;
        // a stream no open holds is not opened again, and is no reason to dial the gateway
        GwDropOrphan(*gw);
        // an unfinished open is sent again, and a released one is done with.  A
        // parent open that ended is unfinished again: the gateway that answered
        // it held which streams the session reads, and that went with the
        // session (ParentStreamQ).  The app already has its answers and its end,
        // so those of the open sent again are the library's (answered)
        ind_beg(lib_x2cli::gw_zd_open_delcurs, open, *gw) {
            if (open.mode.value == x2_Openmode_parent) {
                open.ended = false;
            }
            if (open.released) {
                OpenDelete(open, false);
            } else if (!open.ended) {
                lib_x2cli::zd_open_send_Insert(open);
            }
        }ind_end;
        if (lib_x2cli::_db.c_main) {
            GwTouchAll(*lib_x2cli::_db.c_main);
        }
        // A gateway that carries streams is wanted again, and a dropped link is dialed again
        // once its wait since the last dial is over (DialWait).  A dial that never completed is
        // counted; once the gateway's budget is spent its streams attach to another gateway.  A
        // gateway holding its node's metric subscription is counted the same way and hands the
        // subscription to another gateway of the node.  Dial a gateway whose placed streams are
        // away at the same pace, since its login takes them back.
        // Arm the redial wait whether or not the gateway is still wanted.  Where both gateways of
        // a node are down, a gateway that gave its work away is unwanted, so a wait armed only
        // for wanted gateways would hand the work back to an immediate dial, with no pause.
        if (!conn.hangup && !lib_x2cli::_db.leaving) {
            lib_x2cli::FGw *spare = NULL;
            lib_x2cli::FGw *msub_spare = NULL;
            if (lib_x2cli::zd_openstream_N(*gw) > 0 || gw->msub) {
                gw->n_retry += conn.connected ? 0 : 1;
            }
            bool spent = gw->n_retry > i32(lib_x2cli::_db.cmdline.conn_max_retry);
            if (spent && lib_x2cli::zd_openstream_N(*gw) > 0) {
                spare = GwSpare(*gw, false);
            }
            if (spent && gw->msub) {
                msub_spare = GwSpare(*gw, true);
            }
            if (spare) {
                if (!lib_x2cli::_db.cmdline.quiet) {
                    prerr(lib_x2cli::_db.cmdline.procname<<".gw_handover"
                          <<Keyval("from",gw->proc_id)<<Keyval("to",spare->proc_id)
                          <<Keyval("n_stream",lib_x2cli::zd_openstream_N(*gw))
                          <<Keyval("comment","the gateway did not answer; its streams move"));
                }
                GwHandOver(*gw, *spare);
            }
            if (msub_spare) {
                if (!lib_x2cli::_db.cmdline.quiet) {
                    prerr(lib_x2cli::_db.cmdline.procname<<".msub_handover"
                          <<Keyval("from",gw->proc_id)<<Keyval("to",msub_spare->proc_id)
                          <<Keyval("comment","the gateway did not answer; its node's metric subscription moves"));
                }
                MsubAssign(gw, *msub_spare);
                GwTouchAll(*msub_spare);
            }
            hook_Set1(gw->retry, *gw, GwRetryFire);
            algo_lib::ThScheduleIn(gw->retry, DialWait(*gw));
        }
        // Whatever ended the connection, the gateway's reconcile judges what it carries now.  A
        // gateway hung up for carrying nothing arms no redial.
        GwTouchAll(*gw);
    }
    if (lib_x2cli::_db.c_conn_pending == &conn) {
        lib_x2cli::_db.c_conn_pending = NULL;
    }
    algo::Smallstr50 lost = conn.conn;
    lib_x2cli::conn_Delete(conn);
    lib_x2cli::WaitDueProc();
    lib_x2cli::WriteWakeRoom();
    lib_x2cli::SchemaConnLost(lost);
}

// -----------------------------------------------------------------------------

// Tell the app that the connection CONN was lost, first its requests
// (ReqDisconnect), then h_disconnect, and print the loss under the x2cli trace
// category.
static void AppDisconnect(lib_x2cli::FConn &conn) {
    prcat(x2cli, "lib_x2cli.disconnected" << Keyval("gw", conn.gw));
    lib_x2cli::ReqDisconnect(conn);
    lib_x2cli::h_disconnect_Call(conn);
}

// TRUE when a gateway dialed by host name SERVERNAME, with no socket file PATH, holds
// ADDR 0.0.0.0 because the name did not resolve.  An empty host names the local host.
static bool UnresolvedQ(algo::strptr path, algo::strptr servername, ietf::Ipport addr) {
    return path == "" && addr.ip.ipv4 == 0 && servername != "" && servername != "0.0.0.0";
}

// The dial of CONN failed with the socket error ERR before it connected: refused,
// unreachable, timed out, or a host name that does not resolve (DialSocket).  The control
// gateway's connection is retried through the rotation, and its error is reported once
// the retry budget is spent.  A pinned gateway's failed dial reaches the app through
// h_disconnect, as its loss after login does (PinnedConnQ), because a pinned gateway is
// redialed at every backoff and an app told nothing would wait for a login that never
// comes.  Any other gateway is dialed again by its reconcile while it is wanted.
static void DialFail(lib_x2cli::FConn &conn, int err) {
    bool control = ControlConnQ(conn);
    // Surface the error only when retries are first exhausted, so a server warm-up leaves
    // the log clean and an interactive client reports once per outage.  Under the error
    // policy app, the app reports the end itself.
    bool report = lib_x2cli::_db.cmdline.error_policy != lib_x2cli_ErrorPolicy_value_app;
    bool unresolved = UnresolvedQ(conn.path, conn.servername, conn.gw);
    if (control && report && lib_x2cli::_db.conn_retry == lib_x2cli::_db.cmdline.conn_max_retry) {
        prerr(lib_x2cli::_db.cmdline.procname<<".connect_error"
              <<Keyval("gw",conn.gw)
              <<Keyval("servername",conn.servername)
              <<Keyval("path",conn.path)
              <<Keyval("err",unresolved ? strptr("the host name does not resolve") : strptr(strerror(err))));
    }
    if (PinnedConnQ(conn)) {
        AppDisconnect(conn);
    }
    ConnRetire(conn);
    if (control) {
        lib_x2cli::ReconnectOrExit();
    }
}

// The connect on CONN did not complete in time (DialFail).
void lib_x2cli::Timeout(lib_x2cli::FConn &conn) {
    DialFail(conn, ETIMEDOUT);
}

// End the client on purpose.  Every connection it holds is closed, and none it loses
// from here on is dialed again, so the main connection's close reaches ReconnectOrExit
// and the process ends with the exit code the caller set, or with 0 for a
// session-bound process whose session has ended.  A client holding no connection ends
// its main loop at once.  An interactive client reconnects, because its user ends it at
// the prompt.
// Leaving is its own fact apart from the retry budget: a gateway that refuses a write
// open with a fatal error would otherwise let the client alternate between two named
// gateways that refuse the same open.
void lib_x2cli::Leave() {
    _db.leaving = true;
    bool any = false;
    ind_beg(_db_zd_conn_curs, conn, _db) {
        cd_conn_eof_Insert(conn);
        any = true;
    }ind_end;
    if (!any) {
        algo_lib::ReqExitMainLoop();
    }
}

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
void lib_x2cli::ReconnectOrExit() {
    // The retry budget is per outage (conn_retry resets once the gateway answers).  A
    // session-bound process ends because its session ended, so teardown never retries.  Only
    // n_connect > 0 says a session was ever opened; at zero the process is still starting and
    // keeps its budget.
    bool session_end = _db.session_bound && _db.n_connect > 0;
    // A checkpoint sequence that reached its gateway and cannot empty its state does not
    // reconnect: a second resume would run over the restored state (CkptResumableQ, CkptLost).
    bool ckpt_lost = _db.c_ckpt && !lib_x2cli::CkptResumableQ() && _db.n_connect > 0 && !_db.leaving;
    // Reaching the next gateway of the set is not a retry.  A pass over the whole rotation is
    // one attempt: the budget counts passes.
    _db.n_gw_tried++;
    bool pass_end = i64(_db.n_gw_tried) >= zd_gw_N();
    // A client that is leaving dials nothing, because the next gateway of the pass would
    // hear the same refusal.  An interactive client keeps reconnecting even then.
    bool retry = !session_end
        && !ckpt_lost
        && (_db.cmdline.interactive
            || (!_db.leaving && (!pass_end || _db.conn_retry < _db.cmdline.conn_max_retry)));
    if (retry) {
        if (pass_end) {
            _db.n_gw_tried = 0;
            _db.conn_retry++;
        }
        // the next dial targets the next installed gateway: the failed head moves to the tail,
        // so a full outage cycles the list until something answers
        if (zd_gw_N() > 1) {
            lib_x2cli::FGw *gw = zd_gw_RemoveFirst();
            zd_gw_Insert(*gw);
        }
        // A refusal from one gateway says nothing about the next, so dial the next as soon as its
        // own wait allows.  Once the pass comes around, the head's wait keeps a client off a
        // cluster that is wholly down.
        lib_x2cli::FGw *head = zd_gw_First();
        algo_lib::ThScheduleIn(_db.backoff, head ? DialWait(*head) : algo::ToSchedTime(_db.cmdline.conn_backoff));
    } else {
        // Retry budget exhausted: the connection is gone for good.  A tool exits with failure
        // because it did not do its work.  A process at the end of its session (a bench uproc
        // spawned -session:self) exits clean, or its failure record would alarm every node.
        // The caller that knows the exit's meaning reports the reason, since a line here would
        // appear in every tool's output and in every comptest golden that loses a connection.
        if (ckpt_lost) {
            lib_x2cli::CkptLost();
        }
        // a client that left, or whose session ended, ended on its own account
        if (!_db.leaving && !session_end && !ckpt_lost) {
            _db.end_reason = x2_Reason_Gateway_unreachable;
        }
        algo_lib::_db.exit_code = session_end ? 0 : 1;
        algo_lib::ReqExitMainLoop();
    }
}

// Append one gateway to the connect rotation and return its entry.  ADDR is the
// resolved ip:port to dial; SERVERNAME is the host it was dialed by, kept so a TLS
// connect under verify:full can check the certificate against it.  PATH, when given, is
// the unix-domain socket file of a gateway on the same host, dialed in place of ADDR.
// PROC_ID names the gateway when the caller knows which one it is, and is zero for an
// address the user gave, until the connect answer names it.  NAMED says the user named
// this gateway in -gw, which makes it part of the set the client may use.
lib_x2cli::FGw &lib_x2cli::InstallGw(ietf::Ipport addr, algo::strptr servername, algo::strptr path DFLTVAL(algo::strptr()), ams::ProcId proc_id DFLTVAL(ams::ProcId()), bool named DFLTVAL(false)) {
    lib_x2cli::FGw &gw = gw_Alloc();
    gw.addr = addr;
    gw.servername = servername;
    gw.path = path;
    gw.proc_id = proc_id;
    gw.named = named;
    vrfy_(gw_XrefMaybe(gw));
    return gw;
}

// TRUE when HOST, the host of a dialed address, names the loopback: empty, 127.0.0.1 or
// localhost.
static bool LoopbackHostQ(algo::strptr host) {
    return host == "" || host == "127.0.0.1" || host == "localhost";
}

// TRUE when PEER, the peer address of a TCP connection whose local address is SELF, lies on
// another host: outside 127.0.0.0/8 and other than SELF.  A connection to this host's own
// interface address has both ends at that address.
bool lib_x2cli::RemotePeerQ(ietf::Ipv4 peer, ietf::Ipv4 self) {
    return (peer.ipv4 >> 24) != 127 && peer != self;
}

// TRUE when TLSCONF, a tlsconf name a tool was given, dials over TLS: it names a row, and
// that row's verify is other than cleartext.  An empty name and the row cleartext dial in
// cleartext, and pick a gateway's plain port.  A name that names no row counts as TLS, so
// BeginConnect refuses it before anything dials.
bool lib_x2cli::TlsQ(algo::strptr tlsconf) {
    lib_x2cli::FTlsconf *row = ch_N(tlsconf) ? lib_x2cli::ind_tlsconf_Find(tlsconf) : NULL;
    return ch_N(tlsconf) > 0 && !(row && row->verify == "cleartext");
}

// TRUE when CONN carries what it sends in cleartext to another host, and no tlsconf was
// named: a TCP connection with no TLS whose peer address is neither in 127.0.0.0/8 nor the
// connection's own local address, from a client given no -tlsconf.  A client that names
// the row cleartext (verify:cleartext) declares the choice, for an env that serves no TLS.  A dial of this host's own interface address (the address of a local instance's
// gateway) has its local and peer address equal, and its bytes stay on this host.  A shm
// pair and a unix-domain socket stay on this host too.  The client dials IPv4 only, so the
// loopback is 127/8, and localhost resolves into it.  A socket whose addresses the kernel
// does not answer counts as remote.  A bearer token goes on no such connection
// (In_GUConnectMsg).
static bool CleartextRemoteQ(lib_x2cli::FConn &conn) {
    bool ret = !conn.ssl && !conn.shm && !ch_N(conn.path) && !ch_N(lib_x2cli::_db.cmdline.tlsconf_name);
    if (ret) {
        struct sockaddr_in peer, self;
        socklen_t npeer = sizeof(peer);
        socklen_t nself = sizeof(self);
        int fd = conn.in_iohook.fildes.value;
        bool known = getpeername(fd, (struct sockaddr*)&peer, &npeer) == 0 && peer.sin_family == AF_INET
            && getsockname(fd, (struct sockaddr*)&self, &nself) == 0 && self.sin_family == AF_INET;
        ret = !known || lib_x2cli::RemotePeerQ(ietf::Ipv4(ntohl(peer.sin_addr.s_addr)), ietf::Ipv4(ntohl(self.sin_addr.s_addr)));
    }
    return ret;
}

// TRUE when HOST:PORT is the address of the one gateway whose port var is PORTVAR, named
// x2<s><n><p>port: PORT is its value, and HOST is the value of one of that gateway's ip vars
// (x2<s><n><p>ip, x2<s><n><p>ip_<plane>), or the loopback when one of them is empty or the
// loopback, or when the gateway has no ip var.
static bool GwVarAddrQ(lib_x2cli::FVar &portvar, algo::strptr host, algo::strptr port) {
    algo::strptr key = ch_FirstN(portvar.var, ch_N(portvar.var) - 4);
    tempstr ipvar = tempstr() << key << "ip";
    tempstr planevar = tempstr() << key << "ip_";
    bool hasip = false;
    bool ret = false;
    ind_beg(lib_x2cli::_db_var_curs, var, lib_x2cli::_db) if (var.var == ipvar || algo::StartsWithQ(var.var, planevar)) {
        hasip = true;
        ret = ret || var.value == host || (LoopbackHostQ(host) && LoopbackHostQ(var.value));
    }ind_end;
    return portvar.value == port && (ret || (!hasip && LoopbackHostQ(host)));
}

// TRUE when TERM, a gateway named by address or socket path, is a gateway of the local
// instance: a socket path one of its x2l<n><p>path vars names, or the host:port of one of its
// gateways (GwVarAddrQ), host and port read from that one gateway's vars.  The loopback names a
// gateway only when that gateway listens there, so a loopback dial at the port of a remote
// gateway reaches some other listener.  Such a dial reaches the instance, so its x2env names
// the cluster.
static bool InstanceGwQ(algo::strptr term) {
    lib_x2cli::LoadLocalPortVar();
    algo::strptr host = algo::Pathcomp(term, ":RL");
    algo::strptr port = algo::Pathcomp(term, ":RR");
    bool ret = false;
    ind_beg(lib_x2cli::_db_var_curs, var, lib_x2cli::_db) if (algo::StartsWithQ(var.var, "x2")) {
        ret = ret || (algo::EndsWithQ(var.var, "path") && var.value == term);
        ret = ret || (algo::EndsWithQ(var.var, "port") && GwVarAddrQ(var, host, port));
    }ind_end;
    return ret;
}

// Note that this client dials TERM, a gateway named by address or socket path: one that is no
// gateway of the local instance (InstanceGwQ) names no cluster (addr_dial), so IntendedEnv takes
// the cluster from -env or $X2ENV only and a stored token goes to no other address.  Every path
// that installs a gateway from an address the user or a tool gives passes here: a -gw term, a
// pinned gateway (GwPin) and the single address a tool hands BeginConnect.  A gateway learned
// from the gateway table (In_GUGatewayMsg) passes no note: the table comes from a gateway this
// client reached and judged, it joins only a rotation -gw left open (the local instance's), and
// each of its connections still ends at a peer announcing another cluster before any token
// goes (cluster_mismatch).
static void GwAddrNote(algo::strptr term) {
    lib_x2cli::_db.addr_dial = lib_x2cli::_db.addr_dial || !InstanceGwQ(term);
}

// Append the gateway SPEC names to the connect rotation, and return its entry: a
// unix-domain socket file when SPEC is a path, else a host:port resolved to an address.
// PROC_ID is the gateway SPEC was derived from when a node index named it, else zero, and
// a SPEC with no PROC_ID is an address the client dials (GwAddrNote); NAMED says the user
// named it.
static lib_x2cli::FGw &InstallGwSpec(algo::strptr spec, ams::ProcId proc_id, bool named) {
    if (proc_id == ams::ProcId()) {
        GwAddrNote(spec);
    }
    bool path = lib_netio::GwPathQ(spec);
    // a name that does not resolve installs 0.0.0.0 with its port, and DialGw looks it up again
    ietf::Ipport addr;
    if (!path) {
        lib_netio::ResolveMaybe(spec, addr);
    }
    algo::strptr servername = path ? algo::strptr() : Pathcomp(spec, ":RL");
    return lib_x2cli::InstallGw(addr, servername, path ? spec : algo::strptr(), proc_id, named);
}

// TRUE when TERM is a node form: a node index, or node-proc, digits around at most one
// dash.
static bool NodeFormQ(algo::strptr term) {
    bool ret = term != "";
    int ndash = 0;
    for (int i = 0; i < term.n_elems; i++) {
        ndash += term[i] == '-';
        ret = ret && (algo_lib::DigitCharQ(term[i]) || term[i] == '-');
    }
    return ret && ndash <= 1 && term[0] != '-' && term[term.n_elems - 1] != '-';
}

// Install the gateway proc PROCIDX of node NODEIDX when the port vars know it, resolved
// on PLANE with TLS, as an entry the user NAMED or not.  Return TRUE when an entry was
// installed.
static bool InstallGwProc(i32 nodeidx, i32 procidx, bool tls, algo::strptr plane, bool named) {
    tempstr addr = lib_x2cli::GuessGw(tempstr() << nodeidx << "-" << procidx, tls, "", plane);
    bool ret = addr != "";
    if (ret) {
        InstallGwSpec(addr, lib_ams::MakeProcId(ams_Proctype_x2gw, nodeidx, procidx), named);
    }
    return ret;
}

// Install every gateway TERM names.  A node index N is every gateway proc on node N the
// port vars know, or the node's control gateway alone when PREFPROC names one the node
// runs; N-P is one gateway proc; anything else is an address or a socket path, installed
// as given (InstallGwSpec), and names no cluster unless it is a gateway of the local instance
// (GwAddrNote).  TLS and PLANE resolve the port vars; NAMED says the user named it.
static void InstallGwTerm(algo::strptr term, bool tls, i32 prefproc, algo::strptr plane, bool named) {
    if (!NodeFormQ(term)) {
        InstallGwSpec(term, ams::ProcId(), named);
    } else if (algo::FindStr(term, "-") >= 0) {
        i32 nodeidx = 0;
        i32 procidx = 0;
        i32_ReadStrptrMaybe(nodeidx, Pathcomp(term, "-LL"));
        i32_ReadStrptrMaybe(procidx, Pathcomp(term, "-LR"));
        InstallGwProc(nodeidx, procidx, tls, plane, named);
    } else {
        i32 nodeidx = 0;
        i32_ReadStrptrMaybe(nodeidx, term);
        bool done = false;
        if (prefproc > 0) {
            done = InstallGwProc(nodeidx, prefproc, tls, plane, named);
        }
        for (i32 procidx = 0; !done && procidx < 16; procidx++) {
            InstallGwProc(nodeidx, procidx, tls, plane, named);
        }
    }
}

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
void lib_x2cli::InstallGwList(algo::strptr spec, bool tls, algo::strptr dflt, algo::strptr plane, bool onesession DFLTVAL(false)) {
    i32 prefproc = 0;
    i32_ReadStrptrMaybe(prefproc, Pathcomp(dflt, "-LR"));
    bool named = false;
    ind_beg(algo::Sep_curs, elem, spec, ',') {
        algo::strptr word = algo::Trimmed(elem);
        x2::Gwselect policy;
        if (word == "") {
        } else if (x2::value_SetStrptrMaybe(policy, word)) {
            _db.cmdline.gwselect = policy;
        } else {
            ind_beg(algo::Sep_curs, term, word, '|') {
                InstallGwTerm(algo::Trimmed(term), tls, prefproc, plane, true);
            }ind_end;
            named = true;
        }
    }ind_end;
    if (!named) {
        tempstr nodes = lib_x2cli::GwNodes(tls);
        ind_beg(algo::Sep_curs, node, nodes, ',') {
            InstallGwTerm(algo::Trimmed(node), tls, prefproc, plane, false);
        }ind_end;
    }
    if (zd_gw_EmptyQ()) {
        InstallGwTerm(Pathcomp(dflt, "-LL"), tls, prefproc, plane, false);
    }
    _db.gwset_open = !named;
    if (onesession && _db.cmdline.gwselect == x2_Gwselect_home) {
        _db.cmdline.gwselect = x2::Gwselect(x2_Gwselect_lb);
    }
    if (_db.cmdline.gwselect != x2_Gwselect_first && zd_gw_N() > 1) {
        srandom(u32(getpid()) ^ u32(algo::CurrUnTime().value));
        int skip = algo::i32_WeakRandom(zd_gw_N());
        for (int i = 0; i < skip; i++) {
            lib_x2cli::FGw *gw = zd_gw_RemoveFirst();
            zd_gw_Insert(*gw);
        }
    }
}

// Return the rotation entry that dials ADDR, or NULL when none does.
static lib_x2cli::FGw *FindGwAddr(ietf::Ipport addr) {
    lib_x2cli::FGw *ret = NULL;
    ind_beg(lib_x2cli::_db_zd_gw_curs, gw, lib_x2cli::_db) {
        if (!ret && gw.addr == addr) {
            ret = &gw;
        }
    }ind_end;
    return ret;
}

// Start the rotation at the entry that dials ADDR, an intf:port, so the main connection
// opens on that gateway.  The cyclic order is kept, so a failover visits every gateway
// once.  A client that was dealt a gateway calls this after InstallGwList, so a pool
// whose members were dealt the gateways in turn lands evenly.  An ADDR the rotation
// does not hold leaves it as it is.
void lib_x2cli::StartGw(algo::strptr addr) {
    ietf::Ipport ipport;
    bool resolved = lib_netio::ResolveMaybe(addr, ipport);
    lib_x2cli::FGw *start = resolved ? FindGwAddr(ipport) : NULL;
    if (start) {
        while (zd_gw_First() != start) {
            lib_x2cli::FGw *gw = zd_gw_RemoveFirst();
            zd_gw_Insert(*gw);
        }
    }
}

// Return the rotation entry that dials SPEC, an ip:port, a host:port or a unix-domain
// socket path, or NULL when none does.
static lib_x2cli::FGw *FindGwSpec(algo::strptr spec) {
    lib_x2cli::FGw *ret = NULL;
    if (lib_netio::GwPathQ(spec)) {
        ind_beg(lib_x2cli::_db_zd_gw_curs, gw, lib_x2cli::_db) {
            if (!ret && gw.path == spec) {
                ret = &gw;
            }
        }ind_end;
    } else {
        ietf::Ipport addr;
        bool resolved = lib_netio::ResolveMaybe(spec, addr);
        ret = resolved ? FindGwAddr(addr) : NULL;
    }
    return ret;
}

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
lib_x2cli::FConn *lib_x2cli::GwPin(algo::strptr spec) {
    lib_x2cli::FGw *gw = FindGwSpec(spec);
    if (!gw) {
        gw = &InstallGwSpec(spec, ams::ProcId(), false);
    }
    gw->pinned = true;
    GwTouchAll(*gw);
    return GwConn(*gw);
}

// Return the rotation entry naming the gateway PROC_ID, or NULL when none does.
static lib_x2cli::FGw *FindGwProc(ams::ProcId proc_id) {
    lib_x2cli::FGw *ret = NULL;
    ind_beg(lib_x2cli::_db_zd_gw_curs, gw, lib_x2cli::_db) {
        if (!ret && gw.proc_id == proc_id) {
            ret = &gw;
        }
    }ind_end;
    return ret;
}

// The gateway this client currently targets: the established conn's address when
// connected, else the rotation head, else the single resolved cmdline.gw.  For prompts
// and connect-status logs.
ietf::Ipport lib_x2cli::CurGw() {
    ietf::Ipport ret = _db.cmdline.gw;
    if (_db.cur_conn && !_db.cur_conn->shm) {
        ret = _db.cur_conn->gw;
    } else if (lib_x2cli::FGw *gw = zd_gw_First()) {
        ret = gw->addr;
    }
    return ret;
}

// The installed rotation as one comma-joined string of resolved addresses, for
// reports; empty when no rotation is installed (shm conn).
tempstr lib_x2cli::GwListStr() {
    tempstr ret;
    algo::ListSep ls(",");
    ind_beg(lib_x2cli::_db_zd_gw_curs, gw, _db) {
        ret << ls << gw.addr;
    }ind_end;
    return ret;
}

// Cancel connection attempts: drop the in-progress conn and disarm the backoff timer.
// An established conn (cur_conn) stays.  The app re-arms with BeginConnect.
void lib_x2cli::CancelConnect() {
    algo_lib::bh_timehook_Remove(_db.backoff);
    if (_db.c_conn_pending) {
        ConnRetire(*_db.c_conn_pending);
    }
}

// Pause or resume the app's input, as PAUSED says (FDb.read_paused), and apply the
// input's hold (ReadHoldApply).
void lib_x2cli::ReadPause(bool paused) {
    _db.read_paused = paused;
    ReadHoldApply();
}

// Hold the input while the app's pause or the checkpoint's out-buffer hold stands, else
// resume it: the gateway connection's reads, and the credit and records of every direct
// read.  The connection's half is a value on the conn, and the fcond rows on it queue the
// conn for the step that carries the decision down to the descriptor.  A held read gets
// no more credit (DirreadTopup), and the records it already holds stop at the next
// record, with their lane on FDb.c_shm_held (DirreadHoldLane).  The release polls those
// lanes again and tops up every read that has spent half.
void lib_x2cli::ReadHoldApply() {
    bool held = _db.read_paused || (_db.c_ckpt && _db.c_ckpt->out_held);
    _db.read_held = held;
    ReadState state(held ? lib_x2cli_ReadState_value_held : lib_x2cli_ReadState_value_read);
    ind_beg(lib_x2cli::_db_zd_conn_curs, conn, _db) {
        readstate_Set(conn, state);
    }ind_end;
    if (held) {
        ind_beg(lib_x2cli::_db_zd_dirread_curs, dirread, _db) {
            if (cd_dirread_send_InLlistQ(dirread) && dirread.op != x2_ReadreqOp_end) {
                cd_dirread_send_Remove(dirread);
                zd_dirread_held_Insert(dirread);
            }
        }ind_end;
    } else {
        while (lib_x2cli::FDirread *dirread = zd_dirread_held_RemoveFirst()) {
            cd_dirread_send_Insert(*dirread);
        }
        ind_beg(lib_x2cli::_db_c_shm_held_curs, lane, _db) {
            if (!lib_ams::zd_park_read_InLlistQ(lane)) {
                lib_ams::cd_poll_read_Insert(lane);
            }
        }ind_end;
        c_shm_held_RemoveAll();
    }
}

// Re-subscribe CONN's descriptor to the directions that WANT_READ names.  in and out
// share one descriptor and one registration, so a change to either direction is
// written as the whole pair.
static void ArmRead(lib_x2cli::FConn &conn, bool want_read) {
    if (ValidQ(conn.in_iohook.fildes)) {
        algo::IOEvtFlags flags;
        read_Set(flags, want_read);
        write_Set(flags, true);
        algo_lib::IohookAdd(conn.in_iohook, flags);
    }
}

// Return TRUE when CONN's TLS handshake has not finished.  A TLS write that waits for the
// handshake leaves the outflow list, and only a read event of the descriptor brings it back.
static bool HandshakeOpenQ(lib_x2cli::FConn &conn) {
    return conn.ssl && !SSL_is_init_finished(conn.ssl);
}

// Carry a hold down to the descriptor: stop it reporting reads, and take the conn off
// the read list so no pass looks at it.  The kernel buffers what arrives, the window
// closes, and the peer stops sending, with no epoll event to wake this process.
// A conn whose TLS handshake is open keeps reading until it ends, and cd_conn_read_Step
// then queues the hold again.
void lib_x2cli::cd_conn_disarm_Step() {
    if (FConn *conn = cd_conn_disarm_RotateFirst()) {
        bool handshake = HandshakeOpenQ(*conn);
        ArmRead(*conn, handshake);
        if (!handshake) {
            cd_conn_read_Remove(*conn);
        }
        cd_conn_disarm_Remove(*conn);
    }
}

// Carry a release down to the descriptor, and read once without waiting to be told.
// The subscription reports on an edge, and a peer held off by a closed window sends
// nothing more, so the bytes already buffered would sit unread with both sides waiting.
void lib_x2cli::cd_conn_arm_Step() {
    if (FConn *conn = cd_conn_arm_RotateFirst()) {
        if (conn->dialed) {
            ArmRead(*conn, true);
            cd_conn_read_Insert(*conn);
        }
        if (conn->c_in_shm && !lib_ams::zd_park_read_InLlistQ(*conn->c_in_shm)) {
            lib_ams::cd_poll_read_Insert(*conn->c_in_shm);
        }
        conn->c_in_shm = NULL;
        cd_conn_arm_Remove(*conn);
    }
}

// Return the client protocol signature this process presents to the gateway: the
// figure it was compiled with, or the one -test_sig names.  The override is text
// because a test presents a signature that is well formed and wrong.  A spelling that
// is not 40 hex characters is refused outright, so a test of a refusal cannot pass by
// connecting with the real signature.
algo::Signature lib_x2cli::ClientSignature() {
    algo::Signature ret = lib_x2prot::GetClientSignature();
    if (ch_N(lib_x2cli::_db.cmdline.test_sig) > 0) {
        vrfy(algo::Signature_ReadStrptrMaybe(ret,lib_x2cli::_db.cmdline.test_sig)
             ,tempstr()<<"-test_sig takes 40 hex characters: "<<lib_x2cli::_db.cmdline.test_sig);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Send the opening UGConnectMsg on CONN, with no credentials: over TCP the app follows
// with UGAuthMsg, and over shm the gateway asserts auth.  The message asks for the
// idle-drop deadline the app configured, and the gateway names the one it granted in
// its GUConnectMsg answer.  It always asks for pubcredit, which PubWrite counts and
// PubRoomQ answers from.  A null fsid makes no claim on the cluster's identity.
static void SendConnectMsg(lib_x2cli::FConn &conn) {
    algo::ByteAry buf;
    lib_x2cli::UGConnectMsg_FmtByteAry(buf,u8(lib_x2cli::_db.cmdline.hb),lib_x2cli::_db.cmdline.hbtimeout,lib_x2cli::ClientSignature(),lib_x2prot::GetProtover(),lib_x2cli::_db.cmdline.fsid,u8(lib_x2cli::_db.cmdline.pubcredit));
    lib_x2cli::SendMsg(conn, ary_Getary(buf));
}

// Bind the name the client dialed to SSL, so the handshake fails unless the server's
// certificate names that host.  Only verify:full checks a name.  NAME is a DNS name or
// an IP literal: a name goes through SSL_set1_host (partial wildcards rejected) and is
// sent as SNI; an IP literal goes through the address check, because a certificate
// names an IP in its SAN.
static void SetPeerName(SSL *ssl, algo::strptr name, algo::strptr verify) {
    if (verify == "full" && name != "") {
        tempstr zname(name);
        u8 ipbuf[16];
        bool is_ip = inet_pton(AF_INET, Zeroterm(zname), ipbuf) == 1;
        if (!is_ip) {
            is_ip = inet_pton(AF_INET6, Zeroterm(zname), ipbuf) == 1;
        }
        if (is_ip) {
            X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(ssl), Zeroterm(zname));
        } else {
            SSL_set1_host(ssl, Zeroterm(zname));
            SSL_set_hostflags(ssl, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
            SSL_set_tlsext_host_name(ssl, Zeroterm(zname));
        }
    }
}

// Return the name the TLS handshake of CONN checks: the gateway's server name, else the dialed
// IP, so verify:full always binds the peer.  A dial to the any-address reaches this host, so
// it checks the loopback address.
static tempstr PeerName(lib_x2cli::FConn &conn) {
    tempstr ret;
    if (conn.servername != "") {
        ret << conn.servername;
    } else if (conn.gw.ip == ietf::Ipv4()) {
        ret << "127.0.0.1";
    } else {
        ret << conn.gw.ip;
    }
    return ret;
}

// Say that the main connection CONN reaches its gateway, unless the run is quiet.  The
// first connection of a run says nothing.
static void LogConnected(lib_x2cli::FConn &conn) {
    if (lib_x2cli::_db.n_connect > 0 && !lib_x2cli::_db.cmdline.quiet) {
        prerr(lib_x2cli::_db.cmdline.procname<<".connected"<<Keyval("gw",conn.gw)<<Keyval("path",conn.path));
    }
}

// The connect of CONN finished, a write edge on its socket.  A failed connect takes the
// dial-failure path.  A connected one queues its outflow and sends the connect message.
void lib_x2cli::Connect(lib_x2cli::FConn &conn) {
    bh_timehook_Remove(conn.timeout);
    int err = conn.connect_err ? conn.connect_err : lib_netio::GetSocketError(conn.in_iohook.fildes);
    bool control = ControlConnQ(conn);
    if (_db.c_conn_pending == &conn) {
        _db.c_conn_pending = NULL;
    }
    if (err) {
        DialFail(conn, err);
    } else {
        if (control) {
            LogConnected(conn);
        }
        // the in and out buffers are a pair over the connected socket (dmmeta.fbuf pair): one
        // registration serves both, so the pair's callback replaces the connect-time one
        lib_x2cli::in_BeginReadWrite(conn,conn.in_iohook.fildes);
        lib_x2cli::cd_conn_outflow_Insert(conn);
        conn.dialed = true;
        // The pair arms the descriptor for reading, so a hold that stood
        // before the connect completed is carried down to it again.
        if (conn.readstate == lib_x2cli_ReadState_value_held) {
            lib_x2cli::cd_conn_disarm_Insert(conn);
        }
        // TLS whenever a tlsconf is named whose verify is not cleartext (TlsQ).  The trust anchor is the pinned
        // cafile, or the system store when cafile is empty -- a public CA such
        // as Let's Encrypt.  verify:none accepts any certificate; ca and full
        // verify the chain, and full additionally binds the dialed name or IP.
        // verify:ca with the system store is refused: it trusts any name.
        FTlsconf *tlsconf = lib_x2cli::TlsQ(_db.cmdline.tlsconf_name) ? ind_tlsconf_Find(_db.cmdline.tlsconf_name) : NULL;
        if (tlsconf) {
            vrfy(!(tlsconf->verify == "ca" && tlsconf->cafile == ""), tempstr() << "lib_x2cli.tlsconf_refused"
                 << Keyval("tlsconf", tlsconf->tlsconf)
                 << Keyval("comment", "verify:ca with an empty cafile accepts any public CA for any name; set cafile or verify:full"));
            if (!_db.ssl_ctx) {
                vrfy(_db.ssl_ctx = SSL_CTX_new(TLS_client_method()),
                     tempstr() << "SSL_CTX_new(): " << ERR_error_string(ERR_get_error(),NULL));
                if (tlsconf->certfile != "") {
                    vrfy(SSL_CTX_use_certificate_file(_db.ssl_ctx, Zeroterm(tempstr() << tlsconf->certfile), SSL_FILETYPE_PEM) == 1,
                         tempstr() << "SSL_CTX_use_certificate_file(): " << algo::MakeErrcode(algo_Errns_ssl, ERR_get_error()));
                }
                if (tlsconf->keyfile != "") {
                    vrfy(SSL_CTX_use_PrivateKey_file(_db.ssl_ctx, Zeroterm(tempstr() << tlsconf->keyfile), SSL_FILETYPE_PEM) == 1,
                         tempstr() << "SSL_CTX_use_PrivateKey_file(): " << algo::MakeErrcode(algo_Errns_ssl, ERR_get_error()));
                }
                if (tlsconf->cafile != "") {
                    vrfy(SSL_CTX_load_verify_locations(_db.ssl_ctx, Zeroterm(tempstr() << tlsconf->cafile), NULL) == 1,
                         tempstr() << "SSL_CTX_load_verify_locations(): " << algo::MakeErrcode(algo_Errns_ssl, ERR_get_error()));
                } else {
                    vrfy(SSL_CTX_set_default_verify_paths(_db.ssl_ctx) == 1,
                         tempstr() << "SSL_CTX_set_default_verify_paths(): " << algo::MakeErrcode(algo_Errns_ssl, ERR_get_error()));
                }
                SSL_CTX_set_verify(_db.ssl_ctx, tlsconf->verify == "none" ? SSL_VERIFY_NONE : SSL_VERIFY_PEER, NULL);
            }
            conn.ssl = SSL_new(_db.ssl_ctx);
            conn.in_ssl = conn.ssl;
            conn.out_ssl = conn.ssl;
            SSL_set_rfd(conn.ssl,conn.in_iohook.fildes.value);
            SSL_set_wfd(conn.ssl,conn.in_iohook.fildes.value);
            SetPeerName(conn.ssl, PeerName(conn), tlsconf->verify);
            SSL_set_connect_state(conn.ssl);
        }
        _db.cur_conn = &conn;
        SendConnectMsg(conn);
    }
}

// Backoff-timer reconnect (TCP only); shm conns are not re-established.
static void Reconnect() {
    lib_x2cli::BeginConnect();
}

// Open a socket to the gateway CONN names and start a nonblocking connect on it, with
// the connect deadline.  Connect takes over when the connect completes or fails.
static void DialSocket(lib_x2cli::FConn &conn) {
    // A gateway named by a socket file is dialed on a unix-domain socket, which has no TCP
    // options to set.
    bool local = ch_N(conn.path) > 0;
    algo::Fildes out_sock;
    errno_vrfy_(ValidQ(out_sock = local ? lib_netio::CreateUnixSocket() : lib_netio::CreateTcpSocket()));
    algo::SetBlockingMode(out_sock, false);
    if (!local) {
        errno_vrfy_(lib_netio::SetTcpNoDelay(out_sock));
    }
    // No-ack publishing has no return traffic to clock the send loop, so the kernel send
    // buffer must cover the link's bandwidth-delay product (clamped to wmem_max/rmem_max).
    lib_netio::SetSendBufferSize(out_sock, 2<<20);
    lib_netio::SetReceiveBufferSize(out_sock, 2<<20);
    // A unix-domain connect answers at once (ENOENT, ECONNREFUSED) yet the socket still polls
    // writable, so keep the errno on the conn and let the write edge prefer it.
    bool unresolved = UnresolvedQ(conn.path, conn.servername, conn.gw);
    if (local) {
        if (!lib_netio::ConnectUnix(out_sock, conn.path)) {
            conn.connect_err = errno;
        }
    } else if (unresolved) {
        // a host name that does not resolve is never dialed, since 0.0.0.0 reaches the local host
        conn.connect_err = EHOSTUNREACH;
    } else {
        lib_netio::Connect(out_sock,conn.gw);
    }
    // The connect is watched on the pair's descriptor before the pair is armed: Connect
    // hands the descriptor to in_BeginReadWrite once it succeeds.
    conn.in_iohook.fildes = out_sock;
    callback_Set1(conn.in_iohook, conn, lib_x2cli::Connect);
    IOEvtFlags connflags;
    write_Set(connflags, true);
    algo_lib::IohookAdd(conn.in_iohook, connflags);
    // a socket that never connects polls writable on Linux but not on macOS, so the failed lookup
    // reaches Connect through the deadline at once; Connect removes the deadline, so it runs once
    if (unresolved) {
        hook_Set1(conn.timeout,conn,lib_x2cli::Connect);
        algo_lib::ThScheduleIn(conn.timeout,algo::SchedTime());
    } else if (lib_x2cli::_db.cmdline.conn_timeout) {
        hook_Set1(conn.timeout,conn,lib_x2cli::Timeout);
        algo_lib::ThScheduleIn(conn.timeout,algo::ToSchedTime(lib_x2cli::_db.cmdline.conn_timeout));
    }
}

// Dial the gateway GW on CONN: the connect starts now (DialSocket).  A host name that
// did not resolve is looked up again first, so a resolver that recovers serves the dial.
static void DialGw(lib_x2cli::FConn &conn, lib_x2cli::FGw &gw) {
    if (UnresolvedQ(gw.path, gw.servername, gw.addr)) {
        lib_netio::ResolveMaybe(tempstr() << gw.servername << ":" << gw.addr.port, gw.addr);
    }
    gw.dial_time = algo_lib::_db.clock;
    conn.gw = gw.addr;
    conn.servername = gw.servername;
    conn.path = gw.path;
    GwConnSet(gw, &conn);
    DialSocket(conn);
}

// Tell the app that CONN has logged in, first its requests (ReqAuthOk), then
// h_auth_ok, with CONN as the current connection meanwhile, so the requests the
// app makes there go out on CONN.
static void AuthHookCall(lib_x2cli::FConn &conn) {
    lib_x2cli::FConn *saved = lib_x2cli::_db.cur_conn;
    lib_x2cli::_db.cur_conn = &conn;
    prcat(x2cli, "lib_x2cli.auth_ok" << Keyval("gw", conn.gw));
    lib_x2cli::ReqAuthOk();
    lib_x2cli::h_auth_ok_Call(conn);
    lib_x2cli::_db.cur_conn = saved;
}

// The main connection CONN has logged in.  Only its login restores the dial budget and
// the pass, because a placement gateway answering says nothing about the main one.  The
// app hears of the login through h_auth_ok (AuthHookCall).  The layouts the app
// registered are asked for again ahead of the hook, because the ask went with the lost
// connection, so a layout registered inside the hook is asked for once.
static void MainLogin(lib_x2cli::FConn &conn) {
    lib_x2cli::_db.conn_retry = 0;
    lib_x2cli::_db.n_gw_tried = 0;
    lib_x2cli::_db.n_connect++;
    lib_x2cli::AppmsgLogin();
    AuthHookCall(conn);
}

// Make a connection, named conn-<n> so that a record naming the connection it went out
// on never matches a later one, and put it on zd_conn.
static lib_x2cli::FConn &ConnNew() {
    lib_x2cli::FConn &conn = lib_x2cli::conn_Alloc();
    lib_x2cli::_db.conn_seq++;
    conn.conn = tempstr() << "conn-" << lib_x2cli::_db.conn_seq;
    conn.last_input = algo::CurrUnTime();
    lib_x2cli::zd_conn_Insert(conn);
    if (lib_x2cli::_db.read_held) {
        lib_x2cli::readstate_Set(conn, lib_x2cli::ReadState(lib_x2cli_ReadState_value_held));
    }
    return conn;
}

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
void lib_x2cli::BeginConnect(algo::strptr proc DFLTVAL(algo::strptr())) {
    vrfy(ams::Procspec_ReadStrptrMaybe(_db.procspec, proc), tempstr()<<"lib_x2cli: the proc string does not parse"<<Keyval("proc",proc));
    // a named TLS configuration that no x2db.tlsconf row holds would dial in the clear, to
    // a port that expects TLS
    vrfy(ch_N(_db.cmdline.tlsconf_name) == 0 || ind_tlsconf_Find(_db.cmdline.tlsconf_name),
         tempstr()<<"lib_x2cli: no such TLS configuration; x2db.tlsconf, under the data directory, names them"
         <<Keyval("tlsconf",_db.cmdline.tlsconf_name));
    bool bridged = lib_ams::BridgedQ(_db.procspec);
    // a test sets X2CLI_CHECK, or FDb.check itself as atf_x2cli does, to check each scoped
    // reconcile (GwReconcileCheck)
    _db.check = _db.check || getenv(algo_lib::dev_envvar_X2CLI_CHECK) != NULL;
    if (ch_N(_db.procspec.gw) > 0) {
        InstallGwList(_db.procspec.gw, lib_x2cli::TlsQ(_db.cmdline.tlsconf_name), "0-0", "ext");
    }
    // Every connection belongs to a gateway record, so a client whose -gw named nothing gets
    // one record for the gateway it reaches.
    if (zd_gw_EmptyQ()) {
        if (_db.cmdline.gw.port != 0) {
            GwAddrNote(tempstr() << _db.cmdline.gw);
        }
        InstallGw(_db.cmdline.gw, algo::strptr());
    }
    // The rotation head becomes the control gateway.  A gateway record holds one connection,
    // so a head that already holds one serves as the control connection.
    lib_x2cli::FGw &gw = *zd_gw_First();
    _db.c_main = &gw;
    if (bridged) {
        lib_x2cli::FConn &conn = ConnNew();
        vrfy(lib_ams::InitProcspec(_db.procspec, lib_x2cli::ShmConnRead), "lib_x2cli: lib_ams::InitProcspec failed");
        conn.shm = true;
        conn.c_out_shm = lib_ams::_db.c_shm_stdout;
        conn.dialed = true;
        GwConnSet(gw, &conn);
        _db.cur_conn = &conn;
        // a native-api client reads the node's txns on lanes of its own; open them now, so a
        // fetch after auth takes the direct path
        lib_x2cli::DirreadInit();
        SendConnectMsg(conn);
    } else if (gw.p_conn) {
        _db.cur_conn = gw.p_conn;
        LogConnected(*gw.p_conn);
        if (gw.p_conn->connected) {
            MainLogin(*gw.p_conn);
        }
    } else {
        // the target is the rotation head when a gateway list is installed (InstallGwList);
        // unconverted tools pass one resolved address through cmdline.gw
        GwDialMaybe(gw);
        _db.c_conn_pending = gw.p_conn;
        hook_Set0(_db.backoff,Reconnect);
        _db.backoff.delay = algo::ToSchedTime(_db.cmdline.conn_backoff);
        _db.backoff.time = algo_lib::_db.clock + _db.backoff.delay;
    }
}

// Dial gateway GW unless it holds a connection already, established or on its way.  A
// gateway dialed less than conn_backoff ago waits: its redial wait is armed for the rest
// of that time (DialWait), and the reconcile at the end dials it if it is still wanted.
// FGw.p_conn is the only link from a gateway to its session, so a second dial would leave
// the first session carrying streams the record no longer reaches.  A gateway's reconcile
// does not dial the rotation head while the main reconnect is armed.
// The app's connection hooks fire for the control gateway's connection (ControlConnQ)
// and a pinned gateway's (PinnedConnQ).  A failed dial of any other gateway is retried
// by that gateway's reconcile while it is wanted.
void lib_x2cli::GwDialMaybe(lib_x2cli::FGw &gw) {
    algo::SchedTime wait = DialWait(gw);
    if (gw.p_conn) {
        // a connection is there or on its way
    } else if (wait.value > 0) {
        hook_Set1(gw.retry, gw, GwRetryFire);
        algo_lib::ThScheduleIn(gw.retry, wait);
    } else {
        lib_x2cli::FConn &conn = ConnNew();
        DialGw(conn, gw);
    }
}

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
void lib_x2cli::OpenStream(x2::RequestId request_id, x2::Openmode mode, char replica, algo::strptr name) {
    vrfy(_db.c_main, "lib_x2cli: OpenStream before BeginConnect");
    FOpen &open = open_Alloc();
    open.request_id = request_id;
    open.mode = mode;
    open.replica = replica;
    open.name = name;
    open.p_gw = _db.c_main;
    open.p_openname = &ind_openname_GetOrCreate(name);
    vrfy_(open_XrefMaybe(open));
    // a pattern open is compared with streams on every end and reconcile, so its regx is
    // compiled here, once
    if (zd_open_pattern_InLlistQ(open)) {
        algo_lib::Regx_ReadSql(open.regx, open.name, true);
    }
    zd_open_send_Insert(open);
    if (FConn *conn = MainConn()) {
        OpenSendDrain(*conn, *_db.c_main);
    }
}

// Return the app's main connection, the one its own requests go out on and the one the
// gateway it is connected to holds, or NULL while that gateway has no authenticated
// connection.  A client with placement connections sends control traffic, commands and
// self-formatted streams here.  The control gateway is a choice, FDb.c_main, and no flag
// on the connection says so (ControlConnQ).  An ask about one node's metrics is the one
// request that goes elsewhere (MsubConn).
lib_x2cli::FConn *lib_x2cli::MainConn() {
    return _db.c_main ? GwConn(*_db.c_main) : NULL;
}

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
void lib_x2cli::SubscribeMetric(x2::RequestId request_id, algo::strptr regx, u32 rate) {
    _db.msub.request_id = request_id;
    _db.msub.regx = regx;
    _db.msub.rate = rate;
    ind_beg(_db_zd_gw_curs, gw, _db) {
        GwTouchAll(gw);
    }ind_end;
}

// Return the connection that holds the metric subscription of the node PROC_ID runs on,
// once the app's subscription has gone out on it, or NULL otherwise.  An ask about one of
// that node's metrics, such as a sample boost, goes out here, because the gateway judges
// it against the subscription of the session it arrives on.
lib_x2cli::FConn *lib_x2cli::MsubConn(ams::ProcId proc_id) {
    lib_x2cli::FGw *gw = MsubHolder(ams::nodeidx_Get(proc_id));
    lib_x2cli::FConn *conn = gw ? GwConn(*gw) : NULL;
    return conn && conn->msub ? conn : NULL;
}

// End the app's open request REQUEST_ID: the library forgets the request and the
// streams it holds, so no reconnect opens them again for it.  A stream no other open
// holds is closed on the gateway carrying it, once no open out there could select it; a
// stream another open holds stays open with that open's roles.  An unknown request id is
// ignored.  An app that closes a stream mid-run ends the request that opened it.
void lib_x2cli::CloseOpen(x2::RequestId request_id) {
    FOpen *open = ind_open_Find(request_id);
    if (open && !open->released) {
        OpenEnd(*open);
    }
}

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
bool lib_x2cli::Sync(x2::StreamId stream_id) {
    FOpenstream *os = ind_openstream_Find(HandleStream(stream_id));
    bool inuse = os && (os->sync_req || os->close_req);
    bool ret = !inuse && WriteRoleQ(stream_id);
    if (inuse) {
        verblog(_db.cmdline.procname<<".sync_in_use"
                <<Keyval("stream_id",os->stream_id)
                <<Keyval("comment",os->sync_req ? "the stream's last sync is unanswered" : "the app's close of the stream is owed"));
    } else if (!ret) {
        WriteRefused(stream_id);
    }
    FConn *conn = ret ? StreamConn(stream_id) : NULL;
    if (os && ret) {
        os->sync_req = true;
        os->sync_out = conn != NULL;
    }
    if (conn) {
        SendSync(*conn, os ? zd_gwstream_First(*os)->handle : stream_id);
    }
    return ret;
}

// True unless the client holds stream STREAM_ID, its id or its write handle, and no
// write role on it.  A gateway close (revoked, deleted, partclose or preempted), a
// refused write reopen or a lapse took the role, and the gateway refuses every publish
// and sync under it, so the library refuses them first (PubWrite, Sync) and WriteRefused
// reports it.  The library closes a stream that nothing holds, so the role the gateway's
// close took is then found among the lost roles (FLostwrite), which last as long as the
// open that held the role.  A stream with no row, such as one the app opened with its own
// UGOpenStreamMsg, is not refused.
bool lib_x2cli::WriteRoleQ(x2::StreamId stream_id) {
    x2::StreamId stream = HandleStream(stream_id);
    FOpenstream *os = ind_openstream_Find(stream);
    return os ? os->role_write : ind_lostwrite_Find(stream) == NULL;
}

// Record that the gateway's close took the write role of stream OS from the session
// while OPEN, an open of the app's, held it (FLostwrite).  The record outlives the
// stream's row, so a publish on the stream's write handle is refused after the library
// closed the stream, and it ends with OPEN or when an answer grants the role again.
void lib_x2cli::LostwriteInsert(lib_x2cli::FOpenstream &os, lib_x2cli::FOpen &open) {
    if (!ind_lostwrite_Find(os.stream_id)) {
        FLostwrite &lostwrite = lostwrite_Alloc();
        lostwrite.stream_id = os.stream_id;
        lostwrite.p_open = &open;
        vrfy(lostwrite_XrefMaybe(lostwrite), algo_lib::_db.errtext);
    }
}

// Report a refusal or a gateway error as the error policy says.  Exit prints LINE on
// stderr and, when END holds, ends the client with exit code 1, naming ENDREASON, when
// not empty, as why the current connection ended.  Report prints LINE and goes on.  App
// prints nothing, because the app learns of the refusal from the call that returned it.
// An empty LINE prints nothing under any policy.
void lib_x2cli::PolicyReport(algo::strptr line, bool end, algo::strptr endreason) {
    bool exit = _db.cmdline.error_policy == lib_x2cli_ErrorPolicy_value_exit;
    if (ch_N(line) > 0 && _db.cmdline.error_policy != lib_x2cli_ErrorPolicy_value_app) {
        prerr(line);
    }
    if (exit && end && _db.cur_conn && ch_N(endreason) > 0) {
        _db.cur_conn->endreason = endreason;
    }
    if (exit && end) {
        algo_lib::_db.exit_code = 1;
        Leave();
    }
}

// Report as the error policy says (PolicyReport) that a publish or a sync of stream
// STREAM_ID, its id or its write handle, was refused because the client no longer holds
// the stream's write role (WriteRoleQ): the line is <procname>.write_refused, and exit
// ends the client.  The line prints once until an answer grants the role again, so a
// producer that publishes on prints one line, not one per record.
void lib_x2cli::WriteRefused(x2::StreamId stream_id) {
    x2::StreamId stream = HandleStream(stream_id);
    FOpenstream *os = ind_openstream_Find(stream);
    FLostwrite *lostwrite = os ? NULL : ind_lostwrite_Find(stream);
    bool reported = (os && os->write_refused) || (lostwrite && lostwrite->reported);
    tempstr line;
    if (!reported) {
        line << _db.cmdline.procname<<".write_refused"
             <<Keyval("stream_id",stream)
             <<Keyval("comment","the client holds no write role on the stream");
    }
    if (os) {
        os->write_refused = true;
    }
    if (lostwrite) {
        lostwrite->reported = true;
    }
    PolicyReport(line, true, "");
}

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
void lib_x2cli::CloseStream(x2::StreamId stream_id) {
    FOpenstream *os = ind_openstream_Find(HandleStream(stream_id));
    FConn *conn = StreamConn(stream_id);
    // a stream open nowhere with no role and no open held has nothing to reopen, so a close
    // owed until it opens again would never go out.  Send the close at once on the stream's
    // gateway, or when that connection logs in (GwReconcile).
    bool gone = os && zd_gwstream_EmptyQ(*os) && zd_hold_EmptyQ(*os) && !os->role_read && !os->role_write;
    if (gone && !conn) {
        conn = GwConn(*os->p_gw);
    }
    // the app's sync of the stream, made before this close, waits for the write
    // role to open on the stream's gateway, and the close goes out there right
    // behind it (StreamResend)
    if (os && SyncWaitQ(*os)) {
        conn = NULL;
    }
    if (os) {
        // the close holds every role the client holds on the stream: those open on a connection
        // and those its opens will have reopened
        os->close_req = true;
        os->close_write = os->role_write || LeadHold(*os, true) != NULL;
        os->close_read = os->role_read || LeadHold(*os, false) != NULL;
        ind_beg(lib_x2cli::openstream_zd_gwstream_curs, gwstream, *os) {
            os->close_write = os->close_write || gwstream.write;
            os->close_read = os->close_read || gwstream.read;
        }ind_end;
        os->close_out = conn != NULL;
        // the app acted last on the stream's holds, so its close is told
        os->app_seq = ++_db.act_seq;
    }
    // the close that goes out answers the app's acts on the stream so far, so a later close
    // the library sends of the stream a late answer opened again is quiet
    if (conn && os) {
        os->gw_seq = ++_db.act_seq;
    }
    if (conn) {
        SendClose(*conn, os && !gone ? zd_gwstream_First(*os)->handle : stream_id);
    }
}

// Return the connection a key query of stream STREAM_ID may go out on: that of the gateway
// the stream is attached to, when that gateway's connection holds the stream open and no
// read re-open of it is out there (the same test StreamFollow makes before ReadFollow).  NULL otherwise,
// and the stream's next answer there sends the query.  A read needs no settled stream: a
// close still draining on another gateway does not race a query.
lib_x2cli::FConn *lib_x2cli::ReadConn(x2::StreamId stream_id) {
    FOpenstream *os = ind_openstream_Find(HandleStream(stream_id));
    FConn *conn = os && os->p_gw ? GwConn(*os->p_gw) : NULL;
    FGwstream *here = conn ? GwstreamFind(*os, *os->p_gw) : NULL;
    return here && !ReadReopenOutQ(*os, *os->p_gw) ? conn : NULL;
}

// Return the connection to publish stream STREAM_ID on: the one held by the gateway the
// stream is assigned to, or by the gateway the app is connected to for a stream the
// library knows nothing of.  NULL while that gateway has no authenticated connection or
// the stream is not open on it; the stream waits, and the answer to its open ends the
// wait.
lib_x2cli::FConn *lib_x2cli::StreamConn(x2::StreamId stream_id) {
    FOpenstream *os = ind_openstream_Find(HandleStream(stream_id));
    FGw *gw = os ? os->p_gw : _db.c_main;
    FConn *ret = gw ? GwConn(*gw) : NULL;
    if (os && !StreamSettledQ(*os)) {
        ret = NULL;
    }
    return ret;
}

// TRUE when every stream the library placed can be published on: its gateway holds an
// authenticated connection and the stream is open on it.  A producer gates its input on
// this, so a gateway that goes away pauses the run; the streams attached there are
// opened again when it answers (GwReconcile), and the app is told each new handle.
// Cost: O(1); FDb.zd_unready holds the streams that fail the test (StreamSync).
bool lib_x2cli::PubReadyQ() {
    return zd_unready_EmptyQ();
}

// TRUE when there is a connection and every connection holds fewer unflushed outbound
// bytes than the high-water mark (GetHighWater), so a producer on several connections
// pauses while any one is behind.  Cost: O(1); FDb.zd_conn_full holds the ones behind.
bool lib_x2cli::OutRoomQ() {
    return zd_conn_N() > 0 && zd_conn_full_EmptyQ();
}

// End the client for good for REASON, a cause that the gateway gave on the current
// connection: the process ends with exit code 1 once its connections close (Leave).  The
// app reads REASON in end_reason.
static void EndFor(x2::Reason reason) {
    lib_x2cli::_db.end_reason = reason;
    algo_lib::_db.exit_code = 1;
    lib_x2cli::Leave();
}

// -----------------------------------------------------------------------------

void lib_x2cli::In_GUConnectMsg(x2::GUConnectMsg &msg) {
    verblog(msg);
    // The gateway names the runlevel in this connect answer, so a client knows the cluster's
    // status before it runs a command: a cluster below multiuser admits only root.
    _db.cur_conn->runlevel = msg.runlevel;
    // the gateway's idle-drop deadline, by which the client judges the gateway's silence too
    _db.cur_conn->hbtimeout = msg.hbtimeout;
    // the acklevel the cluster promises, which a checkpointing reader reads at unless it
    // asks for another
    _db.cluster_acklevel = msg.acklevel;
    // The gateway judged this client's protocol version before it answered, so its answer is
    // the acceptance; a gateway of a later build still accepts this version.
    // A stored token is looked up under the cluster the operator meant, never under the name the
    // peer announces, and goes only to a peer announcing that cluster (IntendedEnv).
    bool lookup = !ch_N(_db.cmdline.token) && ch_N(_db.cmdline.user) > 0;
    tempstr intended(lookup ? lib_x2cli::IntendedEnv() : tempstr());
    if (!lib_x2prot::LockFsid(_db.cmdline.fsid,msg.fsid)) {
        prerr(_db.cmdline.procname<<".bad_fsid "<<msg);
        EndFor(x2_Reason_Bad_filesystem);
    } else if (ch_N(intended) > 0 && intended != clustername_Getary(msg)) {
        prerr(_db.cmdline.procname << ".cluster_mismatch"
              << Keyval("intended", intended) << Keyval("announced", clustername_Getary(msg))
              << Keyval("comment", "the gateway answers for another cluster, so the stored token stays here"));
        EndFor(x2_Reason_Unauthorized);
    } else {
        if (msg.heartbeat) {
            // The heartbeat step runs only while a connection is on its list,
            // so after an outage its last run lies as far back as the outage
            // began.  The gap is the outage, and the loop was there the whole
            // time, so the first connection back starts the step afresh rather
            // than reporting the gap as a stalled loop (cd_conn_hb_Step).
            if (cd_conn_hb_EmptyQ()) {
                _db.hb_seen = algo::UnTime();
            }
            cd_conn_hb_Insert(*_db.cur_conn);
        }
        // The gateway names itself, so a hint can be compared with where this client already is,
        // and the dialed entry learns which gateway it names.
        _db.cur_conn->gw_id = msg.gw;
        if (lib_x2cli::FGw *gw = FindGwAddr(_db.cur_conn->gw)) {
            gw->proc_id = msg.gw;
        }
        // SASL authentication.  A native client presents a bearer token (OAUTHBEARER, looked up
        // in x2db.token) or nothing.  A named principal's token is looked up under the intended
        // cluster, which the peer's announced name has just matched.
        algo::cstring token(_db.cmdline.token);
        if (lookup && ch_N(intended) == 0) {
            prerr(_db.cmdline.procname << ".no_env" << Keyval("user", _db.cmdline.user)
                  << Keyval("comment", "an address -gw names no cluster, so no stored token is sent; pass -env:<cluster> or set X2ENV"));
        } else if (!ch_N(token)) {
            lib_x2cli::ResolveToken(_db.cmdline.user, intended, token);
        }
        if (ch_N(token) && CleartextRemoteQ(*_db.cur_conn)) {
            prerr(_db.cmdline.procname << ".cleartext_token" << Keyval("gw", _db.cur_conn->gw)
                  << Keyval("user", _db.cmdline.user)
                  << Keyval("comment", "a token goes in cleartext only to this host; dial the gateway's TLS port with -tlsconf, or name -tlsconf:cleartext to send it in cleartext on purpose"));
            EndFor(x2_Reason_Unauthorized);
        } else if (ch_N(token)) {
            tempstr data;
            data << "n,,\x01" << "auth=Bearer " << token << "\x01\x01";
            algo::ByteAry buf;
            x2::UGAuthMsg &auth = *UGAuthMsg_FmtByteAry(buf,x2_AuthStatus_success,"OAUTHBEARER",data);
            // The message is not logged, because its payload is the credential and a -v transcript
            // pasted into a bug report would carry it.  The log names the mechanism and the user.
            verblog("lib_x2cli.auth_send" << Keyval("mechanism", "OAUTHBEARER")
                    << Keyval("user", _db.cmdline.user));
            (void)auth;
            if (!out_WriteAll(*_db.cur_conn,buf.ary_elems,buf.ary_n)) {
                vrfy(0,"lib_x2cli: failed to write UGAuthMsg");
            }
            ConnRoomSync(*_db.cur_conn);
        } else {
            // No explicit credentials: send an empty UGAuthMsg.  The gateway replies with a GUAuthMsg
            // naming the principal we ended up as, so auth completes once via In_GUAuthMsg.
            algo::ByteAry buf;
            x2::UGAuthMsg &auth = *UGAuthMsg_FmtByteAry(buf,x2_AuthStatus_success,"","");
            verblog(auth);
            if (!out_WriteAll(*_db.cur_conn,buf.ary_elems,buf.ary_n)) {
                vrfy(0,"lib_x2cli: failed to write UGAuthMsg");
            }
            ConnRoomSync(*_db.cur_conn);
        }
    }
}

// The gateway has answered the login, so CONN holds a session, and the gateway's
// reconcile takes back its placed streams and opens what is attached to it; the app hears
// of each through its answer.  A main connection is then handed to the app, whose auth
// hook is where it makes its own requests, and so is the connection of a pinned gateway
// (GwPin).
static void FinishAuth(lib_x2cli::FConn &conn) {
    conn.connected = true;
    lib_x2cli::FGw *gw = ConnGw(conn);
    if (gw) {
        GwSync(*gw);
        // login: a role that no holder holds lapses
        ind_beg(lib_x2cli::gw_zd_openstream_curs, os, *gw) {
            os.role_write = os.role_write && NeedQ(os, true);
            os.role_read = os.role_read && NeedQ(os, false);
            // a lapsed write role takes the owed sync with it
            os.sync_req = os.sync_req && os.role_write;
        }ind_end;
        gw->n_retry = 0;
        GwTouchAll(*gw);
    }
    if (ControlConnQ(conn)) {
        MainLogin(conn);
    } else if (PinnedConnQ(conn)) {
        AuthHookCall(conn);
    }
}

// The gateway table: every gateway this client may dial, as the gateway it reached names
// them.  A gateway the rotation already holds, by proc id or by address, stays as it is
// with its proc id filled in, so a hint can name it.  A gateway the rotation does not
// hold joins it when -gw named no gateway (gwset_open), so a hint can reach it and a lost
// connection can fail over to it; a rotation the user named stays what -gw named.
void lib_x2cli::In_GUGatewayMsg(x2::GUGatewayMsg &msg) {
    verblog(msg);
    bool learn = _db.gwset_open;
    ind_beg(x2::GUGatewayMsg_gw_curs, gwaddr, msg) {
        algo::strptr spec = gwaddr.addr;
        // a name that does not resolve matches no entry by address, and DialGw looks it up again
        ietf::Ipport addr;
        bool resolved = lib_netio::ResolveMaybe(spec, addr);
        lib_x2cli::FGw *gw = FindGwProc(gwaddr.proc_id);
        if (!gw && resolved) {
            gw = FindGwAddr(addr);
        }
        if (gw) {
            gw->proc_id = gwaddr.proc_id;
            // a gateway listed again after its node was down is dialed at once, and its login takes
            // its placed streams back (GwReconcile)
            if (GwAwayQ(*gw)) {
                algo_lib::bh_timehook_Remove(gw->retry);
                GwTouchAll(*gw);
            }
        } else if (learn) {
            lib_x2cli::InstallGw(addr, Pathcomp(spec, ":RL"), algo::strptr(), gwaddr.proc_id, false);
        }
    }ind_end;
    // The table can name the node of a gateway that had none, or add gateways the rotation
    // did not reach, so reconcile each gateway and give each node's subscription a holder.
    if (MsubQ()) {
        ind_beg(_db_zd_gw_curs, gw, _db) {
            GwTouchAll(gw);
        }ind_end;
    }
}

void lib_x2cli::In_GUAuthMsg(x2::GUAuthMsg &msg) {
    if (msg.status != x2_AuthStatus_success) {
        // unavailable: the credential is valid, but the cluster admits no such login now (a boot
        // below multiuser).  The connection is lost, and ReconnectOrExit dials again as for any
        // outage.  Its disconnect line names the refusal, so a daemon that waits out a boot logs
        // no more per dial than any lost connection does.  A bridged child on its gateway's shm
        // ring has nothing to dial again (BeginConnect arms no Reconnect for it), so it ends
        // Unauthorized, whatever auth_optional says, since its gateway drained the ring.
        bool shm = _db.cur_conn && _db.cur_conn->shm;
        bool unavailable = msg.status == x2_AuthStatus_unavailable && !shm;
        bool optional = _db.cmdline.auth_optional && !(shm && msg.status == x2_AuthStatus_unavailable);
        if (unavailable) {
            verblog(msg);
        } else if (_db.cmdline.error_policy != lib_x2cli_ErrorPolicy_value_app) {
            // under the error policy app the app reports the end itself, from the main loop's return
            prerr(msg);
        }
        if (unavailable) {
            if (_db.cur_conn) {
                _db.cur_conn->endreason = tempstr() << "login unavailable: " << data_Getary(msg);
                cd_conn_eof_Insert(*_db.cur_conn);
            }
        } else if (optional) {
            // the gateway keeps the conn open on auth failure; treat it as anonymous and let the app
            // continue
            if (_db.cur_conn) {
                FinishAuth(*_db.cur_conn);
            }
        } else {
            // the refusal is why the connection ends, and its disconnect says so
            if (_db.cur_conn) {
                _db.cur_conn->endreason = tempstr() << "login refused: " << msg.status;
            }
            EndFor(x2_Reason_Unauthorized);
        }
    } else {
        verblog(msg);
        // Record the principal the gateway says we authenticated as (anon, the login user, or a
        // bridge's pre-paired target).
        _db.username = username_Getary(msg);
        FinishAuth(*_db.cur_conn);
    }
}

// The read REQUEST_ID the library aborted (FDb.abort) on the gateway of the connection
// being read, or NULL when there is none.  A read aborted on the gateway its stream left
// goes on under the same request id where the stream opens next, so only the answers of
// the gateway that carries the abort are the abort's.  Cost: one hash lookup.
lib_x2cli::FAbort *lib_x2cli::AbortFind(x2::RequestId request_id) {
    lib_x2cli::FGw *from = lib_x2cli::_db.cur_conn ? ConnGw(*lib_x2cli::_db.cur_conn) : NULL;
    return from ? lib_x2cli::ind_abort_Find(*from, request_id) : NULL;
}

// True when a read the library aborted was on one of the axes of record MSG and no read
// it still carries takes the record: such a record is the aborted read's, and the app
// heard that read end.
static bool AbortRecordQ(x2::Txnmsg &msg) {
    x2::StreamId axis[3] = {x2::StreamOf(msg.stream_id), x2::PartOf(msg.stream_id), x2::LaneOf(msg.stream_id)};
    bool aborted = false;
    bool taken = false;
    for (int i = 0; i < 3; i++) {
        lib_x2cli::FOpenstream *os = lib_x2cli::ind_openstream_Find(axis[i]);
        taken = taken || (os && os->fetch_req != x2::RequestId());
        aborted = aborted || lib_x2cli::ind_abort_stream_Find(axis[i]) != NULL;
    }
    return aborted && !taken;
}

// Spend a sync refusal, a GUErrorMsg under the default request id, which names no stream,
// from gateway FROM.  It goes to the oldest stray out on FROM first, and with none to an
// owed sync out on FROM, which the refusal ends so the app may sync again.  The stream
// whose sync it ended is left in FDb.sync_refused, the null id when it ended none, for
// the hook that tells the app.  Return true when a stray took it, a refusal told to
// nobody.
static bool SyncRefusal(lib_x2cli::FGw *from) {
    lib_x2cli::FStray *stray = from ? lib_x2cli::zd_stray_First(*from) : NULL;
    lib_x2cli::FOpenstream *owed = NULL;
    if (from) {
        ind_beg(lib_x2cli::gw_zd_openstream_curs, os, *from) {
            if (!owed && os.sync_req && os.sync_out) {
                owed = &os;
            }
        }ind_end;
    }
    lib_x2cli::_db.sync_refused = x2::StreamId();
    bool ret = stray != NULL;
    if (stray) {
        lib_x2cli::stray_Delete(*stray);
    } else if (owed) {
        owed->sync_req = false;
        owed->sync_out = false;
        lib_x2cli::_db.sync_refused = owed->stream_id;
    }
    return ret;
}

// Mark REOPEN refused, and tell every holder of the role it asked for: each open under
// its own id, and the app's owed close under the default id, each as a GUErrorMsg with
// REASON and TEXT.  The holders are gathered first, because the app's hook may end opens.
// The re-open's end then settles the refusal (ReopenSettle).
static void RefusalTell(lib_x2cli::FReopen &reopen, x2::Reason reason, algo::strptr text) {
    lib_x2cli::FOpenstream &os = *reopen.p_openstream;
    bool closeheld = os.close_req && (reopen.write ? os.close_write : os.close_read);
    reopen.refused = true;
    WithheldEnd(os);
    ind_beg(lib_x2cli::openstream_zd_hold_curs, hold, os) {
        if (WriteOpenQ(*hold.p_open) == reopen.write) {
            lib_x2cli::refuse_req_Alloc() = hold.p_open->request_id;
        }
    }ind_end;
    if (closeheld) {
        lib_x2cli::refuse_req_Alloc() = x2::RequestId();
    }
    ind_beg(lib_x2cli::_db_refuse_req_curs, request_id, lib_x2cli::_db) {
        algo::ByteAry buf;
        lib_x2cli::GUErrorMsg_FmtByteAry(buf, request_id, reason, text);
        lib_x2cli::AppTell(*(ams::MsgHeader*)buf.ary_elems);
    }ind_end;
    lib_x2cli::refuse_req_RemoveAll();
}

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
void lib_x2cli::In_GUErrorMsg(x2::GUErrorMsg &msg) {
    FReopen *reopen = ind_reopen_Find(msg.request_id);
    FOpenstream *os = reopen ? reopen->p_openstream : NULL;
    FOpen *open = reopen ? NULL : ind_open_Find(msg.request_id);
    bool released = open && open->released;
    bool retry = os && msg.reason == x2_Reason_Request_timeout;
    FHold *lead = os ? LeadHold(*os, reopen->write) : NULL;
    FAbort *aborted = os ? NULL : AbortFind(msg.request_id);
    if (aborted) {
        // the error is the aborted read's own end, which the app has heard
        aborted->own = true;
    }
    if (reopen) {
        reopen->heard = true;
    }
    if (lead && !retry) {
        msg.request_id = lead->p_open->request_id;
    }
    if (reopen && !retry) {
        RefusalTell(*reopen, msg.reason, text_Getary(msg));
    }
    // a refusal a stray took is withheld like a re-open's retry: the app owes no sync it
    // answers, so no hook, log, checkpoint or exit policy hears it
    bool stray = msg.request_id == x2::RequestId() && SyncRefusal(_db.cur_conn ? ConnGw(*_db.cur_conn) : NULL);
    // the app hears no aborted read's own end; an error answering a re-open
    // is the library's, under the library's own id: a refused re-open is
    // told to the holders of its role alone, one that no holder holds any
    // more tells no one, and one that timed out tells no one either; and a
    // released open's error is withheld as a stray's is
    _db.withhold = aborted || os || stray || released;
    bool schema = SchemaReqQ(msg.request_id);
    bool metric = MetricReqQ(msg.request_id);
    if (stray) {
        verblog(_db.cmdline.procname<<".sync_stray_refused"
                <<Keyval("reason",msg.reason)
                <<Keyval("comment","the refusal answers a sync whose write role ended or moved"));
    } else if (released) {
        verblog(_db.cmdline.procname<<".released_open_refused"
                <<Keyval("reason",msg.reason)
                <<Keyval("comment","the gateway refused an open the app released"));
    } else if (retry) {
        verblog(_db.cmdline.procname<<".reopen_timeout"
                <<Keyval("name",os->name)
                <<Keyval("comment","the re-open is asked again"));
    } else {
        // the client goes on past an error answering the schema loader
        PolicyReport(tempstr() << _db.cmdline.procname<<".gw_error"
                     <<Keyval("reason",msg.reason)
                     <<Keyval("text",text_Getary(msg)), !schema && !metric, tempstr() << "gateway error: " << msg.reason);
    }
    if (_db.c_ckpt && !retry && !stray && !released && !metric) {
        CkptError(msg);
    }
    if (schema) {
        SchemaError(msg);
    }
}

// Return the rotation entry the hint in MSG sends a stream to under the policy in force,
// or NULL when the stream stays: the policy names no move, the connection is a shm
// bridge, the hint names this very gateway, or the gateway it names is outside the set
// -gw allowed.  Under home the hint's gateway is the native one, and under lb the one the
// answering gateway judges best.
static lib_x2cli::FGw *HintTarget(x2::GUOpenStreamResponseMsg &msg) {
    lib_x2cli::FConn *conn = lib_x2cli::_db.cur_conn;
    x2::Gwselect policy = lib_x2cli::_db.cmdline.gwselect;
    bool follow = (policy == x2_Gwselect_home || policy == x2_Gwselect_lb) && conn && !conn->shm;
    ams::ProcId target = policy == x2_Gwselect_home ? msg.native_gw : msg.best_gw;
    lib_x2cli::FGw *ret = NULL;
    if (follow && target.value != 0 && !(target == conn->gw_id)) {
        ret = FindGwProc(target);
    }
    return ret;
}

// Act once, under lb, on the hint the first answer MSG of the process carries.  When the
// hint names another gateway of the set, that gateway becomes the control gateway and
// heads the rotation, and every stream attached to the gateway that answered is attached
// to it.  The connection that answered is hung up, and the library sends the unfinished
// open again when the new control gateway logs in (OpenSendDrain).  The decision is taken
// on the first answer only, so a client cannot bounce between two gateways whose
// judgments differ.  A checkpointing client's resume is driven by this connection's
// answers, so it never moves.  Under home the control gateway stays and the library
// places each stream it opened on its own (PlaceTarget), so a client whose first open is
// a control stream does not carry all of its streams to one gateway.
static void GwHintApply(x2::GUOpenStreamResponseMsg &msg) {
    lib_x2cli::FConn *conn = lib_x2cli::_db.cur_conn;
    bool lb = lib_x2cli::_db.cmdline.gwselect == x2_Gwselect_lb;
    bool follow = lb && conn && !lib_x2cli::_db.c_ckpt && !lib_x2cli::_db.gwhint_done;
    lib_x2cli::FGw *from = follow ? ConnGw(*conn) : NULL;
    lib_x2cli::FGw *to = from ? HintTarget(msg) : NULL;
    if (follow) {
        lib_x2cli::_db.gwhint_done = true;
    }
    if (to) {
        if (!lib_x2cli::_db.cmdline.quiet) {
            prerr(lib_x2cli::_db.cmdline.procname<<".gw_move"<<Keyval("from",conn->gw_id)<<Keyval("to",to->proc_id)<<Keyval("gw",lib_x2cli::_db.cmdline.gwselect));
        }
        lib_x2cli::zd_gw_Remove(*to);
        lib_x2cli::zd_gw_InsertBefore(*to, lib_x2cli::zd_gw_First());
        lib_x2cli::_db.c_main = to;
        GwHandOver(*from, *to);
        ConnHangup(*conn);
        GwTouchAll(*to);
    }
}

// Return the rotation entry the stream MSG answers, opened through the library, is
// placed on, or NULL when it stays on the connection that answered.  Under home it is the
// hint's native gateway when that is another gateway of the set: for a write a gateway on
// the node that appends the stream's partition, and for a read a gateway on a node that
// already receives it.  Under a set of several gateways with no policy word the streams
// are dealt over the set in turn, so a writer uses them all.  Under random and lb a client
// holds one connection, so nothing is placed; a shm bridge places nothing either.
static lib_x2cli::FGw *PlaceTarget(x2::GUOpenStreamResponseMsg &msg) {
    lib_x2cli::FConn *conn = lib_x2cli::_db.cur_conn;
    x2::Gwselect policy = lib_x2cli::_db.cmdline.gwselect;
    lib_x2cli::FGw *ret = NULL;
    if (!conn || conn->shm) {
    } else if (policy == x2_Gwselect_home) {
        ret = HintTarget(msg);
    } else if (policy == x2_Gwselect_first && lib_x2cli::zd_gw_N() > 1) {
        lib_x2cli::FGw *turn = lib_x2cli::_db.c_spread ? lib_x2cli::_db.c_spread : lib_x2cli::zd_gw_First();
        lib_x2cli::_db.c_spread = turn ? lib_x2cli::zd_gw_Next(*turn) : NULL;
        if (turn && turn != ConnGw(*conn)) {
            ret = turn;
        }
    }
    return ret;
}

// Send on CONN, the connection of gateway ANSWERING, the read the library carries for OS
// (Fetch), from the position the app consumed, when OS was just opened on ANSWERING and
// is attached there.  A finished read, or a stream the app does not read through the
// library, sends nothing.  A read that took its whole range ended when its connection was
// lost (ConnRetire).
// The read waits while the library's re-open of the read role is out to ANSWERING, and
// goes at its end (In_GUEndRequestMsg).  A write answer grants a read role too, but a read
// sent on it races the read re-open: the gateway may refuse the read itself (no r), and
// the app would hear that refusal, or the re-open's refusal and the end with retcode 1
// (FetchEnd), as the wire orders them.  Behind the re-open, a refused read role always
// ends the read with retcode 1.  A read re-open out to another gateway holds nothing: a
// stream that returned to an earlier gateway (GwAttach) leaves the re-open out where it
// was, and the end of that re-open follows a gateway that no longer holds the stream, so a
// read waiting for it would never go out.
static void StreamReread(lib_x2cli::FConn &conn, lib_x2cli::FOpenstream &os, lib_x2cli::FGw *answering) {
    // a read still out on this connection goes on, so it is not sent twice
    bool reread = answering && answering == os.p_gw && os.fetch_req != x2::RequestId() && !os.fetch_out && !os.fetch_aborted && os.fetch_next.value < os.fetch_end
        && !ReadReopenOutQ(os, *answering);
    if (reread) {
        lib_x2cli::SendFetch(conn, os.fetch_req, os.stream_id, os.fetch_next.value, os.fetch_end, os.fetch_flags);
        os.fetch_out = true;
    }
}

// Send on CONN, the connection of gateway ANSWERING, the sync and then the close the app
// still owes stream OS (Sync, CloseStream), under HANDLE, the write handle ANSWERING just
// gave, when OS was just opened on ANSWERING, is attached there and is open nowhere else.
// The sync goes first, because a sync behind the close would find the write role gone.
// The app's answer to the open reaches it after both have gone out.
static void StreamResend(lib_x2cli::FConn &conn, lib_x2cli::FOpenstream &os, lib_x2cli::FGw *answering, x2::StreamId handle) {
    bool settled = answering == os.p_gw && lib_x2cli::StreamSettledQ(os);
    lib_x2cli::FGwstream *here = answering ? GwstreamFind(os, *answering) : NULL;
    // a sync needs the write role open here, and waits for its answer
    if (settled && os.sync_req && !os.sync_out && here && here->write) {
        SendSync(conn, handle);
        os.sync_out = true;
    }
    if (settled && os.close_req && !os.close_out && !lib_x2cli::SyncWaitQ(os)) {
        SendClose(conn, handle);
        os.close_out = true;
        // the close answers the app's acts on the stream so far (CloseStream)
        os.gw_seq = ++lib_x2cli::_db.act_seq;
    }
}

// Record the answer that gateway ANSWERING gave for stream OS, naming the stream by
// HANDLE (StreamOn), and queue ANSWERING for its reconcile, which closes the stream again
// when it belongs elsewhere.  An answer from the gateway the stream is attached to lists
// the stream (GwTouch); one from elsewhere walks ANSWERING whole.  An answer to a write
// open (WRITE) grants the write role and the read role; one to a read open grants the
// read role.  The caller settles the roles the answer grants and then sends what waits for
// the stream (StreamFollow).
static void StreamAnswer(lib_x2cli::FOpenstream &os, lib_x2cli::FGw &answering, x2::StreamId handle, bool write) {
    StreamOn(os, answering, handle, write);
    if (os.p_gw == &answering) {
        GwTouch(os);
    } else {
        GwTouchAll(answering);
    }
}

// Send on CONN, after an answer from gateway ANSWERING has settled the roles of stream OS,
// what waits for the stream to open there: its read, then its owed sync once the write
// role is open, then the app's close (StreamReread, StreamResend), and each key query of
// a read of the stream owed a send (ReadFollow), once no read re-open is out there.  Each
// goes out once per connection, so every answer may call this.
static void StreamFollow(lib_x2cli::FConn &conn, lib_x2cli::FOpenstream &os, lib_x2cli::FGw &answering) {
    lib_x2cli::FGwstream *here = GwstreamFind(os, answering);
    if (here) {
        StreamReread(conn, os, &answering);
        StreamResend(conn, os, &answering, here->handle);
    }
    if (here && os.p_gw == &answering && !ReadReopenOutQ(os, answering)) {
        lib_x2cli::ReadFollow(conn, os);
    }
}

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
void lib_x2cli::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    FConn &conn = *_db.cur_conn;
    FGw *answering = ConnGw(conn);
    if (FReopen *reopen = ind_reopen_Find(msg.request_id)) {
        FOpenstream *os = reopen->p_openstream;
        bool write = reopen->write;
        bool moving = os->p_relocate != NULL;
        reopen->heard = true;
        FHold *lead = LeadHold(*os, write);
        if (!_db.cmdline.quiet) {
            tempstr line;
            line << _db.cmdline.procname << (moving ? ".gw_place" : ".gw_resume") << Keyval("name",os->name);
            // a resume re-opens the stream where it was, so only a move has a from
            if (moving) {
                line << Keyval("from",os->p_relocate->proc_id);
            }
            line << Keyval("to",conn.gw_id) << Keyval("gw",_db.cmdline.gwselect);
            prerr(line);
        }
        // attached elsewhere while the re-open was in flight: this gateway's reconcile closes it.
        // A re-open whose every holder went grants no role; the stream is recorded open so its
        // reconcile can close it.  One that only the owed close holds grants the role, withheld.
        FGwstream *prior = answering ? GwstreamFind(*os, *answering) : NULL;
        bool prior_read = prior && prior->read;
        bool prior_role_read = os->role_read;
        bool prior_close_read = os->close_read;
        if (answering) {
            StreamAnswer(*os, *answering, msg.stream_id, write);
        }
        FGwstream *granted = answering && !NeedQ(*os, write) ? GwstreamFind(*os, *answering) : NULL;
        if (granted && write) {
            granted->write = false;
            os->role_write = false;
        }
        if (granted) {
            granted->read = prior_read;
            os->role_read = prior_role_read;
            os->close_read = prior_close_read;
        }
        if (answering) {
            StreamFollow(conn, *os, *answering);
        }
        if (lead) {
            msg.request_id = lead->p_open->request_id;
        } else {
            _db.withhold = true;
        }
        if (moving) {
            WithheldEnd(*os);
        }
    } else if (FOpen *open = ind_open_Find(msg.request_id)) {
        GwHintApply(msg);
        // the app released the open, and its id is the app's no more
        if (open->released) {
            _db.withhold = true;
        }
        // a second open of a stream the library holds rides the first's placement
        FOpenstream *held = ind_openstream_Find(HandleStream(msg.stream_id));
        bool live = !conn.hangup && answering;
        bool fresh = live && !held;
        // a parent open sent again after it ended (ConnRetire): the app has its
        // answers, and the stream follows the gateway that holds the read now
        if (open->answered) {
            _db.withhold = true;
        }
        if (live && held && open->answered && held->p_gw != answering) {
            GwAttach(*held, *answering);
        }
        if (live && held) {
            // the gateway holds the stream open now, whichever open this answers, and its reconcile
            // closes it when the stream is attached elsewhere
            bool resent = HoldFind(*open, *held) != NULL;
            bool write = WriteOpenQ(*open);
            FGwstream *prior = GwstreamFind(*held, *answering);
            bool prior_read = prior && prior->read;
            bool prior_role_read = held->role_read;
            bool prior_close_read = held->close_read;
            // a released open's answer is the app acting on the stream's holds
            if (open->released) {
                held->app_seq = held->app_seq > open->release_seq ? held->app_seq : open->release_seq;
            }
            FGwstream *before = GwstreamFind(*held, *answering);
            bool had = (before && (write ? before->write : before->read)) || NeedQ(*held, write)
                || (write ? held->role_write : held->role_read);
            if (!open->released) {
                HoldAdd(*open, *held);
            }
            StreamAnswer(*held, *answering, msg.stream_id, write);
            // a released open's answer opens its role here only when the client still holds that role
            FGwstream *after = open->released && !had ? GwstreamFind(*held, *answering) : NULL;
            if (after && write) {
                after->write = false;
                held->close_write = false;
                held->role_write = false;
            }
            if (after) {
                after->read = prior_read;
                held->close_read = prior_close_read;
                held->role_read = prior_role_read;
            }
            StreamFollow(conn, *held, *answering);
            // the app holds the answer of the gateway that carries the stream, and this one names
            // another gateway's write handle
            if (resent && held->p_gw != answering) {
                _db.withhold = true;
            }
        }
        if (fresh) {
            // a parent read stays on the gateway that answered (ParentStreamQ)
            FGw *gw = open->released || open->mode.value == x2_Openmode_parent ? NULL : PlaceTarget(msg);
            FOpenstream &row = openstream_Alloc();
            row.stream_id = HandleStream(msg.stream_id);
            row.p_gw = answering;
            row.p_placement = answering;
            row.name = name_Getary(msg);
            row.p_openname = &ind_openname_GetOrCreate(row.name);
            vrfy(openstream_XrefMaybe(row), algo_lib::_db.errtext);
            if (!open->released) {
                HoldAdd(*open, row);
            }
            StreamOn(row, *answering, msg.stream_id, WriteOpenQ(*open));
            // a released open grants no role to a stream the client held no role on; the gateway
            // holds the stream open all the same
            FGwstream *granted = open->released ? GwstreamFind(row, *answering) : NULL;
            // a stream that only a released open's answer opened was never the app's, so the close
            // the library sends of it is quiet
            if (open->released) {
                row.gw_seq = ++_db.act_seq;
            }
            if (granted) {
                granted->write = false;
                granted->read = false;
                row.close_write = false;
                row.close_read = false;
                row.role_write = false;
                row.role_read = false;
            }
            if (gw) {
                // the target is where the stream belongs from here on, and where a handover returns it,
                // so the answering gateway does not take it back
                row.p_relocate = answering;
                RelocateSync(row);
                GwPlacementSet(row, *gw);
                GwAttach(row, *gw);
                _db.withhold = true;
            }
            // the answer may name a stream other than the open's (a container's child, a bookmark's
            // target), so list the row for its reconcile now
            GwTouch(row);
        }
    } else {
        GwHintApply(msg);
    }
    FStreameof &streameof = ind_streameof_GetOrCreate(HandleStream(msg.stream_id));
    streameof.eof = msg.end_seq;
    if (_db.c_schema_open && msg.request_id == _db.c_schema_open->request_id) {
        SchemaOpenAnswer(msg);
    }
    if (_db.c_ckpt && CkptOwnOpenQ(msg)) {
        CkptOpenResponse(msg);
    }
}

// Return the stream attached to a gateway that carries the read the app made under
// REQUEST_ID (Fetch), or NULL.  Cost: one hash lookup.
lib_x2cli::FOpenstream *lib_x2cli::FetchStreamFind(x2::RequestId request_id) {
    lib_x2cli::FOpenstream *ret = ind_openstream_fetch_Find(request_id);
    return ret && ret->p_gw ? ret : NULL;
}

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
void lib_x2cli::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
    // the answer to the app's settle request of its metrics reaches the app, which asked
    lib_x2cli::MetricEnd(msg);
    // the end of the library's own appmsg command is the library's
    if (lib_x2cli::AppmsgEnd(msg)) {
        _db.withhold = true;
    }
    FAbort *aborted = AbortFind(msg.request_id);
    // the gateway takes a read before its abort: an end with retcode 1 is the abort ending
    // the live read; the read's own end comes first, and the abort's answer second
    bool was_aborted = aborted != NULL;
    bool last = aborted && (msg.retcode == 1 || aborted->own);
    if (aborted) {
        _db.withhold = true;
        aborted->own = true;
    }
    if (last) {
        abort_Delete(*aborted);
    }
    FOpenstream *reader = was_aborted ? NULL : ind_reopen_Find(msg.request_id) || ind_open_Find(msg.request_id) ? NULL : FetchStreamFind(msg.request_id);
    FGw *from = _db.cur_conn ? ConnGw(*_db.cur_conn) : NULL;
    if (reader) {
        // the end of a read is the app's when it comes from the gateway the read is out on, where
        // the app's abort went (FetchAbortCarry); another gateway's end of that id is not
        if (from && from == reader->p_gw && (reader->fetch_aborted || reader->fetch_out || GwstreamFind(*reader, *from))) {
            OpenstreamFetchSet(*reader, x2::RequestId());
            reader->fetch_out = false;
            reader->fetch_aborted = false;
            GwTouch(*reader);
        } else {
            _db.withhold = true;
        }
    } else if (FReopen *reopen = ind_reopen_Find(msg.request_id)) {
        FOpenstream &os = *reopen->p_openstream;
        // a re-open that ends with no answer and no error is a refusal too, or the reconcile would
        // ask again for as long as the gateway answers with nothing
        if (!reopen->heard) {
            RefusalTell(*reopen, x2::Reason(x2_Reason_Bad_stream_name), os.name);
        }
        _db.withhold = true;
        ReopenSettle(*reopen);
        RoleSettle(os, *os.p_gw);
        // the read waits for the read re-open's end (StreamReread); a refused write re-open drops
        // the owed sync, so the close behind it goes out now (StreamResend)
        if (from) {
            StreamFollow(*_db.cur_conn, os, *from);
        }
        // the reconcile sends a re-open again that timed out, and closes or
        // drops a stream no open holds
        GwTouch(os);
    } else if (FOpen *open = ind_open_Find(msg.request_id)) {
        // the end of a parent open sent again after it ended is the library's,
        // as its answers are
        if (open->answered) {
            _db.withhold = true;
        }
        // an end on a connection being hung up never reaches the app, so the
        // open stays unfinished and is sent again
        if (_db.cur_conn && !_db.cur_conn->hangup) {
            open->ended = true;
            open->answered = true;
            UnfinishedLeave(*open, true);
            OpenRoleSettle(*open);
            // the open selects nothing more, so the streams it could select and those that waited for
            // an open to end may close or drop
            OpenSelectWalk(*open, *open->p_gw, OpenTouch);
            // and the streams it holds: a container or a bookmark holds streams of other names, whose
            // re-open waited for this end
            ind_beg(open_zd_hold_curs, hold, *open) {
                GwTouch(*hold.p_openstream);
            }ind_end;
            GwTouchWait(*open->p_gw);
        }
        if (RelocatePendingQ(*open)) {
            open->end_held = true;
            _db.withhold = true;
        }
        if (open == _db.c_schema_open) {
            SchemaOpenEnd();
        }
        // the end of a released open is the library's, as its answer is
        if (open->released) {
            _db.withhold = true;
            OpenDelete(*open, true);
        }
    } else if (SchemaReqQ(msg.request_id)) {
        // the end of the schema loader's snapshot or key query: a key query that ends with its
        // schema still asked found nothing under its key
        _db.withhold = true;
        SchemaAskEnd(msg.request_id, true);
    }
    if (reader && !_db.withhold) {
        SchemaReadEnd(reader->stream_id, msg);
    } else if (!reader && !_db.withhold) {
        SchemaQueryEnd(msg);
    }
    if (_db.c_ckpt) {
        CkptEndRequest(msg);
    }
}

// Armed step: deliver to the app the end-of-request of every open on zd_open_end, after
// its last relocated stream has answered: one GUEndRequestMsg under the app's request id,
// from the main connection.  A request whose streams are placed elsewhere has its end
// arrive before those streams answer, and the app reads that end as "every stream is
// open", so the end is held on the request (FOpen.end_held).  The answer that ends the
// request's last move (FOpenstream.p_relocate cleared on every stream of the request) arms
// the step.
void lib_x2cli::zd_open_end_Step() {
    while (FOpen *open = zd_open_end_RemoveFirst()) {
        algo::ByteAry buf;
        GUEndRequestMsg_FmtByteAry(buf, open->request_id, ams::ProcId(), 0, algo::strptr());
        FConn *saved = _db.cur_conn;
        _db.cur_conn = open->p_gw ? open->p_gw->p_conn : NULL;
        AppTell(*(ams::MsgHeader*)buf.ary_elems);
        _db.cur_conn = saved;
    }
}

// An eof report: the only watch this library holds is the checkpoint session's, on its
// snapshot stream.
void lib_x2cli::In_GUEofMsg(x2::GUEofMsg &msg) {
    if (_db.c_ckpt) {
        CkptEof(msg);
    }
}

// A sync answer MSG, naming the stream by its real id.  It answers the app's sync of that
// stream (Sync), which is owed no longer, and reaches the app through h_msg.  An answer a
// stray took is withheld.  A checkpoint shadow learns from it where each of its streams
// ends before replaying it.
void lib_x2cli::In_GUSyncMsg(x2::GUSyncMsg &msg) {
    // a gateway answers one stream's syncs in order, and a stray out on it went out first, so
    // spend the answer on the stray and keep the sync owed; another gateway's stray is its own
    FOpenstream *os = ind_openstream_Find(HandleStream(msg.stream_id));
    FGw *from = _db.cur_conn ? ConnGw(*_db.cur_conn) : NULL;
    FStray *stray = NULL;
    if (os) {
        ind_beg(openstream_zd_stray_curs, row, *os) {
            if (!stray && row.p_gw == from) {
                stray = &row;
            }
        }ind_end;
    }
    // the app owes no sync the stray's answer answers, so it hears nothing, and a checkpoint
    // learns no eof from it
    if (stray) {
        stray_Delete(*stray);
        _db.withhold = true;
    } else if (os) {
        os->sync_req = false;
        os->sync_out = false;
    }
    if (_db.c_ckpt && !stray) {
        CkptSync(msg);
    }
}

// True when a close for REASON takes every role of the session on the stream, its read
// role too: the app's own close (userreq) and a preempt.  A revoke, a delete or a
// partclose takes the write role alone.
bool lib_x2cli::CloseEveryQ(x2::Closereason reason) {
    return reason.value == x2_Closereason_userreq || reason.value == x2_Closereason_preempted;
}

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
void lib_x2cli::In_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg) {
    verblog(msg);
    FGw *gw = _db.cur_conn ? ConnGw(*_db.cur_conn) : NULL;
    bool userreq = msg.reason.value == x2_Closereason_userreq;
    // the answer to a close this gateway was sent finds the open it closed
    FOpenstream *named = ind_openstream_Find(HandleStream(msg.stream_id));
    FGwstream *closing = named && gw && userreq ? GwstreamFind(*named, *gw) : NULL;
    FGwstream *found = closing && closing->closing ? closing : NULL;
    FOpenstream *os = found ? NULL : named;
    FGwstream *here = os && gw ? GwstreamFind(*os, *gw) : NULL;
    bool every = lib_x2cli::CloseEveryQ(msg.reason);
    // the roles the client held when the gateway closed the stream, which decide whether the
    // app hears the close
    _db.closed_write = os && os->role_write;
    _db.closed_read = os && os->role_read;
    // a gateway close of a stream the client holds no role on takes no role; a preempt still
    // drops the stream on the gateway, so it is open there no more and no close of it goes out
    bool roleless = !userreq && !_db.closed_write && !_db.closed_read;
    // the open on this gateway that the close changes
    FGwstream *changed = roleless && msg.reason.value != x2_Closereason_preempted ? NULL : here;
    if (roleless && here && msg.reason.value == x2_Closereason_preempted) {
        here->closed = true;
        here->write = false;
        here->read = false;
    }
    if (roleless) {
        here = NULL;
    }
    // no write open loses the write role, and the read role stands
    if (!every && _db.closed_read && !LeadHold(*os, true)) {
        _db.withhold = true;
    }
    // the close took the write role, so a sync the app still owes ends with it, and one out on
    // the connection is a stray, whose answer comes later
    if (os && userreq) {
        os->close_req = false;
        os->close_out = false;
        os->close_read = false;
        os->close_write = false;
        os->role_read = false;
        os->role_write = false;
        if (gw) {
            SyncDrop(*os, *gw);
        }
    }
    while (FHold *hold = os && userreq ? zd_hold_First(*os) : NULL) {
        hold_Delete(*hold);
    }
    while (FHold *hold = here && !userreq ? (every ? zd_hold_First(*os) : LeadHold(*os, true)) : NULL) {
        if (_db.closed_write && WriteOpenQ(*hold->p_open)) {
            LostwriteInsert(*os, *hold->p_open);
        }
        hold_Delete(*hold);
    }
    // the gateway's close acts on the stream's holds last, so a close that follows it is quiet
    if (here && !userreq) {
        os->gw_seq = ++_db.act_seq;
    }
    // the gateway's close takes the roles it ends from the owed close too, and a close left
    // holding nothing is complete
    if (here && !userreq) {
        os->close_write = false;
        os->close_read = os->close_read && !every;
        os->role_write = false;
        os->role_read = os->role_read && !every;
        CloseDone(*os);
    }
    if (here && here->write && !userreq) {
        SyncDrop(*os, *here->p_gw);
    }
    // the gateway still holds the read role after a revoked, deleted or partclose close,
    // because every open grants it, so the library closes the stream once nothing holds it
    if (here) {
        here->write = false;
        here->read = here->read && !every;
        here->closed = every;
    }
    // the close changes what this stream needs alone, so the gateway it is attached to decides
    // it again; a gateway that closed a stream attached elsewhere walks all its streams
    if ((os && userreq) || changed) {
        GwTouch(*os);
    }
    if (changed && changed->p_gw != os->p_gw) {
        GwTouchAll(*changed->p_gw);
    }
    if (found && (found->quiet || !zd_hold_EmptyQ(*found->p_openstream))) {
        _db.withhold = true;
    }
    // a gateway's own close is reported like a gateway error: on the log, unless the app
    // reports what the gateway does itself
    if (found) {
        StreamOff(*found);
    } else if (!userreq && _db.cmdline.error_policy != lib_x2cli_ErrorPolicy_value_app) {
        prlog(_db.cmdline.procname<<".stream_closed"
              <<Keyval("stream_id",msg.stream_id)
              <<Keyval("reason",msg.reason));
    }
}

void lib_x2cli::In_GUAckMsg(x2::GUAckMsg &msg) {
    if (_db.c_ckpt) {
        CkptAck(msg);
    }
}

// A record MSG: each read the library carries (Fetch) on one of the record's streams (the
// stream, its partition, its lane) has consumed it and every position it covers on that
// stream.  A partition read and a read of one of its children both advance on the one
// record.  A record of a read the library aborted, which no carried read takes, is
// withheld (AbortRecordQ).
void lib_x2cli::In_Txnmsg(x2::Txnmsg &msg) {
    x2::StreamId axis[3] = {x2::StreamOf(msg.stream_id), x2::PartOf(msg.stream_id), x2::LaneOf(msg.stream_id)};
    for (int i = 0; i < 3; i++) {
        FOpenstream *os = ind_openstream_Find(axis[i]);
        bool reading = os && os->fetch_req != x2::RequestId();
        algo::SeqType end = reading ? lib_x2prot::RunEnd(msg, os->stream_id) : algo::SeqType();
        bool covers = reading && lib_x2prot::TxnmsgCoversQ(msg, os->stream_id, os->fetch_next);
        bool past = reading && end.value > os->fetch_next.value && lib_x2cli::ParentStreamQ(*os);
        if (covers || past) {
            os->fetch_next = end;
        }
    }
    // a record of a read the library aborted (FetchEnd) is dropped
    bool dropped = AbortRecordQ(msg);
    if (dropped) {
        _db.withhold = true;
    }
    if (!dropped && _db.cmdline.schema != x2_Schemaload_none) {
        SchemaRecord(msg, Castbase(msg));
    }
    if (!dropped && _db.c_ckpt) {
        CkptRecord(msg);
    }
}

// A gap MSG: positions [beg,end) of the stream a read carries hold no record for this
// reader, because retention freed them on every holder asked or the gateway withholds
// their keys from the reader.  A read whose next position lies inside the gap resumes
// at its end, so a re-read after a reconnect asks for the first position that can still be
// delivered.  A gap of a read the library aborted (FetchEnd) is withheld.
void lib_x2cli::In_GapMsg(x2::GapMsg &msg) {
    FOpenstream *os = ind_openstream_Find(msg.stream_id);
    if (os && os->fetch_req != x2::RequestId() && msg.beg <= os->fetch_next && os->fetch_next < msg.end) {
        os->fetch_next = msg.end;
    }
    if (AbortFind(msg.request_id)) {
        _db.withhold = true;
    }
}

void lib_x2cli::In_HbMsg(x2::HbMsg &) {
    // last_input is already stamped in cd_conn_read_Step
}

// -----------------------------------------------------------------------------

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
void lib_x2cli::cd_conn_read_Step() {
    if (FConn *conn = cd_conn_read_RotateFirst()) {
        bool live = true;
        for (int i = 0; i < 64 && live; i++) {
            algo::aryptr<u8> bytes = in_GetMsg(*conn);
            if (!bytes.elems) {
                live = false;
            } else {
                ams::MsgHeader *msg = (ams::MsgHeader*)bytes.elems;
                _db.cur_conn = conn;
                conn->last_input = algo::CurrUnTime();
                _db.withhold = false;
                lib_x2cli::In_Dispatch(*msg);
                if (!conn->hangup && !_db.withhold) {
                    AppTell(*msg);
                }
                in_SkipMsg(*conn);
                bool exiting = algo_lib::_db.limit <= algo_lib::_db.clock;
                bool held = conn->readstate == lib_x2cli_ReadState_value_held;
                live = !exiting && !held && !cd_conn_eof_InLlistQ(*conn);
            }
        }
        bool held = conn->readstate == lib_x2cli_ReadState_value_held;
        if (held && read_Get(conn->in_iohook.evt_flags) && !HandshakeOpenQ(*conn)) {
            cd_conn_disarm_Insert(*conn);
        }
    }
}

// Step on cd_conn_eof: retire a conn that ended, or that the library hung up.  The conn is
// deleted, and its disconnect line names the socket error, or the gateway answer that made
// the client end it (FConn.endreason).  The control gateway's connection that ended is told
// to the app and reconnects through the retry budget.  A pinned gateway's (GwPin) is told to
// the app too, and its reconcile dials it again.  Any other connection was the library's
// own: its gateway's reconcile dials it again while the gateway is wanted, and a hung-up
// connection ends quietly.  The connections to the other gateways of the set stay.
void lib_x2cli::cd_conn_eof_Step() {
    if (FConn *conn = cd_conn_eof_RotateFirst()) {
        cstring err;
        if (conn->in_err != algo::Errcode()) {
            err << conn->in_err;
        } else if (conn->out_err != algo::Errcode()) {
            err << conn->out_err;
        } else {
            err << conn->endreason;
        }
        bool control = !conn->hangup && ControlConnQ(*conn);
        bool pinned = !conn->hangup && PinnedConnQ(*conn);
        if (!_db.cmdline.quiet && !conn->hangup) {
            prerr(_db.cmdline.procname<<".disconnected"<<Keyval("gw",conn->gw)<<Keyval("err",err));
        }
        if (control) {
            _db.n_disconnect++;
        }
        // the app is told while the conn is still addressable and before cur_conn goes, so it can
        // settle whatever it was owed on it
        if (control || pinned) {
            AppDisconnect(*conn);
        }
        _db.cur_conn = NULL;
        ConnRetire(*conn);
        if (control) {
            ReconnectOrExit();
        }
    }
}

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
void lib_x2cli::ShmConnRead(lib_ams::FShm &shm, ams::MsgHeader &msg) {
    if (FConn *conn = _db.cur_conn) {
        i64 held = i64(in_N(*conn));
        bool room = held == 0 || held + i64(msg.length) <= i64(in_Max(*conn));
        bool paused = conn->readstate == lib_x2cli_ReadState_value_held;
        if (paused) {
            lib_ams::UnreadMsg();
            lib_ams::cd_poll_read_Remove(shm);
            conn->c_in_shm = &shm;
        } else if (room) {
            in_WriteReserve(*conn, (u8*)&msg, msg.length);
            cd_conn_read_Insert(*conn);
        } else {
            lib_ams::UnreadMsg();
        }
    }
}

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
bool lib_x2cli::OutflowShm(lib_x2cli::FConn &conn) {
    lib_ams::FShm *ring = conn.c_out_shm;
    bool live = ring && lib_ams::WritableQ(*ring);
    bool refused = false;
    bool more = true;
    while (more) {
        int avail = out_N(conn);
        ams::MsgHeader *msg = avail >= i32(sizeof(ams::MsgHeader))
            ? (ams::MsgHeader*)(conn.out_elems + conn.out_start) : NULL;
        bool toobig = msg && live && i32(msg->length) > ring->max_msg_size && !lib_ams::BoardOf(*ring);
        if (!msg || avail < i32(msg->length)) {
            more = false;
        } else if (!live || toobig) {
            prerr("lib_x2cli.shm_drop"
                  <<Keyval("length",msg->length)
                  <<Keyval("max_msg_size",ring ? ring->max_msg_size : 0)
                  <<Keyval("comment",live ? "message larger than the ring" : "the ring to the gateway is gone"));
            out_SkipBytes(conn, msg->length);
        } else if (lib_ams::WriteMsg(*ring, *msg)) {
            out_SkipBytes(conn, msg->length);
        } else {
            refused = true;
            more = false;
        }
    }
    return refused;
}

// Send what CONN's out buffer holds toward its gateway, and take CONN off the
// outflow rotation once it holds nothing or its transport refuses the rest.  A
// socket conn writes the socket (out_Outflow).  A shm conn writes its ring
// (OutflowShm), and a refused write moves it to cd_conn_ringfull.  The call
// ends with the h_outflow hook, which lets a no-ack producer refill the
// buffer.  cd_conn_outflow calls it for each conn on its rotation, and
// cd_conn_ringfull for each conn whose ring refused a message.  Return true
// when bytes left the buffer.
bool lib_x2cli::ConnOutflow(lib_x2cli::FConn &conn) {
    i32 queued = out_N(conn);
    if (conn.shm) {
        bool refused = OutflowShm(conn);
        if (refused || out_N(conn) == 0) {
            cd_conn_outflow_Remove(conn);
        }
        if (refused) {
            cd_conn_ringfull_Insert(conn);
        } else {
            cd_conn_ringfull_Remove(conn);
        }
    } else {
        out_Outflow(conn);
    }
    bool moved = out_N(conn) < queued;
    lib_x2cli::ConnRoomSync(conn);
    lib_x2cli::ReqOutflow();
    h_outflow_Call(conn);
    return moved;
}

// Flush the out buffer of every conn on the outflow rotation.
void lib_x2cli::cd_conn_outflow_Step() {
    int n=cd_conn_outflow_N();
    for (int i=0; i<n; i++) {
        if (FConn *conn = cd_conn_outflow_RotateFirst()) {
            (void)ConnOutflow(*conn);
        }
    }
}

// Retry the outflow of every shm conn whose out ring refused a message.  The
// step is a Callback: it pins nothing, and runs on the passes the loop takes
// anyway.  The pass that the gateway's drain starts, through the writer's
// wakeup, is the one where the retry writes.  A refused retry parks the writer
// again.  A retry that moves bytes pins next_loop, since an earlier step of the
// pass may wait for the room it made.
void lib_x2cli::cd_conn_ringfull_Step() {
    for (i32 n = cd_conn_ringfull_N(); n > 0; n--) {
        lib_x2cli::FConn *conn = cd_conn_ringfull_RotateFirst();
        bool moved = conn && ConnOutflow(*conn);
        if (moved) {
            algo_lib::_db.next_loop = algo_lib::_db.clock;
        }
    }
}

// Post-increment a SeqmsgId cursor: return its current value and advance the seqno by one.
// A sequenced publisher hands the returned id to the gateway and keeps ID pointing at the
// next seqno to send.
x2::SeqmsgId lib_x2cli::Postincr(x2::SeqmsgId &id) {
    x2::SeqmsgId ret=id;
    id.seq.value++;
    return ret;
}

// Publish PAYLOAD over CONN as a bare x2.Seqmsg carrying no ack.  ID is the (ephemeral
// write handle, seqno) the record claims, so the gateway can reject an out-of-order or
// duplicate write.  The wire message is assembled in SCRATCH, which the caller reuses
// across publishes.  Shared by the no-ack producers (x2write, x2bench -seqmsg); a write is
// confirmed by reading the stream back at an ack level.  PubWrite counts the publish
// against CONN's pubcredit on the handle's partition.  Return false when the publish is
// refused (PubWrite): the client no longer holds the stream's write role, or PAYLOAD holds a
// message of a registered layout with no number yet.  A refused record is not sent, so a
// caller that advanced its seqno past ID rewinds it before it publishes again.
bool lib_x2cli::PublishSeqmsg(lib_x2cli::FConn &conn, algo::ByteAry &scratch, x2::SeqmsgId id, ams::MsgHeader *payload) {
    ary_RemoveAll(scratch);
    x2::Seqmsg_FmtAlloc(ary_GetAlloc(scratch), id.stream_id, id.seq
                        , lib_ams::_db.proc_id, algo::CurrUnTime(), payload);
    return PubWrite(conn, id.stream_id, ary_Getary(scratch));
}

// Send a heartbeat on every connection that negotiated them, and write each socket
// connection's out buffer toward its gateway, reading nothing and calling no app hook.
// A gateway kills a connection whose client sent nothing for its deadline (10 s by
// default), and the heartbeat step runs only while the main loop turns, so an app that
// waits outside the main loop (a child process it runs to its end) calls this at least
// once a second for the whole wait.  The step's own stall check then reopens its silence
// window, since nothing was read meanwhile (cd_conn_hb_Step).
void lib_x2cli::HeartbeatAll() {
    ind_beg(lib_x2cli::_db_cd_conn_hb_curs, conn, lib_x2cli::_db) {
        x2::HbMsg hb;
        (void)out_WriteAll(conn, (u8*)&hb, ssizeof(x2::HbMsg));
        ConnRoomSync(conn);
        if (!conn.shm) {
            out_Outflow(conn);
        }
    }ind_end;
}

// Run BASH to its end and return its wait status; with OUT, also return its standard output
// in OUT.  Every child a process linking lib_x2cli waits for goes through here (badline
// x2cli_child), because the wait holds the main loop, and the main loop sends the
// heartbeats each gateway judges the process's connections by: the wait sends them itself
// (HeartbeatAll) every 100 ms until the child exits, so a child that outlasts a gateway's
// deadline (10 s by default) costs no connection.  The output goes to a file the call reads
// after the exit, since a read of a pipe would block between heartbeats.  A process with no
// connection pays one poll interval at most.
int lib_x2cli::ChildRun(command::bash_proc &bash, algo::cstring *out DFLTVAL(NULL)) {
    tempstr outfile;
    if (out) {
        algo::CreateDirRecurse("temp/lib_x2cli");
        outfile << "temp/lib_x2cli/child." << getpid() << ".out";
        // the output may hold a secret (a token that x2cli prints): make the file the owner's
        // alone before the child writes it, since the redirect keeps the mode of a file there
        int fd = open(Zeroterm(outfile), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        vrfy(fd >= 0 && fchmod(fd, 0600) == 0, tempstr() << "lib_x2cli.childout" << Keyval("file", outfile) << Keyval("errno", strerror(errno)));
        close(fd);
        bash.proc.fstdout = tempstr() << ">" << outfile;
    }
    bash_Start(bash); // ignore:x2cli_child
    while (bash.proc.pid > 0) {
        int status = 0;
        int rc = waitpid(bash.proc.pid, &status, WNOHANG);
        if (rc == bash.proc.pid) {
            bash.proc.status = status;
            bash.proc.pid = 0;
        } else if (rc < 0 && errno != EINTR) {
            // the child is gone and its status with it; ProcWait below reads nothing more
            bash.proc.status = -1;
            bash.proc.pid = 0;
        } else {
            HeartbeatAll();
            algo::SleepMsec(100);
        }
    }
    algo_lib::ProcWait(bash.proc);
    if (out) {
        *out = algo::FileToString(outfile, algo::FileFlags());
        algo::DeleteFile(outfile);
    }
    return bash.proc.status;
}

// Run the shell command CMD to its end through ChildRun and return its wait status.
int lib_x2cli::ChildRun(strptr cmd) {
    command::bash_proc bash;
    bash.cmd.c = cmd;
    return ChildRun(bash);
}

// Step lathist, InlineRecur once a second once LathistBegin sets FDb.lathist: close the window
// of each latency histogram this client records (lib_ams::LathistSnapshotAll), so its
// metrics publish one reading per window, as a module's main loop closes its own.
// O(histograms), a handful.
void lib_x2cli::lathist_Step() {
    lib_ams::LathistSnapshotAll();
}

// Arm the lathist step, which closes the windows of the latency histograms this client
// records once a second.  A client that creates a histogram (lib_ams::LathistCreate) calls
// it once at setup; one with none leaves the step off.
void lib_x2cli::LathistBegin() {
    lib_x2cli::_db.lathist = true;
    lib_x2cli::lathist_SetDelay(algo::ToSchedTime(1.0));
}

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
void lib_x2cli::cd_conn_hb_Step() {
    lib_x2cli::FConn &conn = *cd_conn_hb_RotateFirst();
    x2::HbMsg hb;
    out_WriteAll(conn, (u8*)&hb, ssizeof(x2::HbMsg));
    ConnRoomSync(conn);
    // A wedged gateway holds a TCP conn open but goes silent; treat it as a disconnect so the
    // rotation moves on and the retry budget decides whether the client survives.
    // Silence counts only for time this client spent watching: a stalled main loop or an app
    // that paused its reading looks like a silent peer, so a gap of seconds between this
    // step's own invocations reopens the window.  A bridged conn judges no silence, since the
    // supervisor judges the gateway's liveness by heartbeat.
    algo::UnTime now = algo::CurrUnTime();
    double away = algo::ToSecs(now - _db.hb_seen);
    if (_db.hb_seen != algo::UnTime() && away > 2) {
        prlog_cat(algo_lib_logcat_slowness, "lib_x2cli.loop_stall"
                  << Keyval("procname", _db.cmdline.procname)
                  << Keyval("secs", away)
                  << Keyval("comment", "the main loop ran no heartbeat step for this long: a step or hook blocked"));
    }
    bool watching = away <= 2 && conn.readstate != lib_x2cli_ReadState_value_held;
    if (!watching) {
        _db.hb_resume = now;
    }
    _db.hb_seen = now;
    double deadline = conn.hbtimeout;
    if (!conn.shm && algo::ToSecs(now - conn.last_input) > deadline && algo::ToSecs(now - _db.hb_resume) > deadline) {
        amscat(x2hb, "gateway silent for " << deadline << " seconds; disconnecting");
        cd_conn_eof_Insert(conn);
    }
}
